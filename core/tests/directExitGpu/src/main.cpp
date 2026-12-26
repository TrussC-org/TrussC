// #2087: exercise direct exit with live GPU owners and the real native backend.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "exit.glsl.h"
#ifndef TC_DIRECT_EXIT_GPU_MAIN_COMPARISON
#include "tc/app/internal/tcAtexitState.h"
#include "../native-activations.h"
#endif
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
int frames = 0;
bool ended = false;
bool cleaned = false;
bool gpuDestroyed = false;

struct GpuObjects {
    tc::Fbo fbo;
    tc::Image image;
    tc::Shader shader;
    ~GpuObjects() { gpuDestroyed = true; }
};

struct DirectExitApp : tc::App {
    std::unique_ptr<GpuObjects> gpu;
    void setup() override {
        gpu = std::make_unique<GpuObjects>();
        auto& [fbo, image, shader] = *gpu;
        fbo.allocate(16, 16);
        image.allocate(4, 4);
        if (!fbo.isAllocated() || !image.getTexture().isAllocated() ||
            !shader.load(exit_gpu_shader_desc)) std::_Exit(2);
    }
    void update() override {
        if (++frames == 3) ::exit(7);
    }
    void exit() override { ended = true; }
    void cleanup() override {
        // ::exit does not unwind the update stack's retained App reference.
        // Release the GPU owner here so its destructors still run in atexit.
        gpu.reset();
        cleaned = true;
    }
};

void verifyEnding() {
    bool ok = frames == 3 && ended && cleaned && gpuDestroyed;
#ifndef TC_DIRECT_EXIT_GPU_MAIN_COMPARISON
    const auto& state = tc::internal::atexitState();
    std::printf("native activations: total=%u after atexit entry=%u\n",
                nativeContextActivations, nativeContextActivationsWhileEnding);
    ok = ok && state.ending && nativeContextActivations > 0 &&
         nativeContextActivationsWhileEnding == 0;
#endif
    std::printf("%s: three updates, App exit/cleanup and GPU owner destruction\n", ok ? "PASS" : "FAIL");
    std::fflush(stdout);
    if (!ok) std::_Exit(1);
}
}

TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc < 2 || std::strcmp(argv[1], "--gpu-check") != 0) {
        std::puts("SKIP: directExitGpu needs --gpu-check with a display");
        return 0;
    }
    // Registered before Runtime's handler, so this runs after App ending.
    if (std::atexit(verifyEnding) != 0) return 2;
    tc::WindowSettings settings;
    settings.setSize(640, 360);
    settings.setHighDpi(false);
    // runapp-verdict: process-exit -- the third update calls ::exit(7).
    return tc::runApp<DirectExitApp>(settings);
}
