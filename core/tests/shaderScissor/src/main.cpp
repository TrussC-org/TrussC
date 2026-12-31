// #1917: shader draws capture the scissor at submission, before layer replay.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "scissor.glsl.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace tc;
namespace {
constexpr int width = 64, height = 48, sceneCount = 6;
int failures = 0;
bool completed = false;
const char* scenes[] = {"before-scope", "inside-scope", "pop-nested-scissor",
                        "pop-to-inactive", "pop-shader", "pop-nested-shader"};
void check(const char* label, bool ok) {
    std::printf("shaderScissor: %s: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
class ScissorApp : public App {
    Shader mesh_, generated_, nested_;
    Fbo fbo_;
    EventListener capture_;
    int frame_ = 0;
    bool generated() const { return frame_ >= sceneCount; }
    int scene() const { return frame_ % sceneCount; }
    Shader& shader() { return generated() ? generated_ : mesh_; }
    void shaderDraw() {
        if (generated()) shader().drawVertices(3);
        else {
            setColor(1, 0, 0, 1);
            // This shader accepts clip-space positions directly.
            drawRect(-1, -1, 2, 2);
        }
    }
    void render() {
        resetScissor();
        clear(0, 0, 0, 1);
        if (!internal::currentTarget().isFbo && scene() == 0) {
            // A raw submission without a screen Shader scope records layer -1.
            // Replay must skip it and still consume the later scoped draws.
            const ShaderVertex vertices[] = {{-1,-1,0,0,0,1,1,1,1},
                {1,-1,0,0,0,1,1,1,1}, {0,1,0,0,0,1,1,1,1}};
            mesh_.submitVertices(vertices, 3, PrimitiveType::Triangles);
            check("unscoped screen submission has negative layer",
                  internal::currentTarget().deferredShaderDraws.back().layerId == -1);
        }
        // Ordinary draws on both sides of the shader scope must survive.
        setColor(0, 1, 0, 1);
        drawRect(0, 0, 4, height);
        if (scene() == 0) pushScissor(12, 8, 28, 20);
        pushShader(shader());
        if (scene() != 0) pushScissor(12, 8, 28, 20);
        if (scene() == 2 || scene() == 3) {
            if (scene() == 2) pushScissor(18, 12, 6, 6);
            shaderDraw();
            popScissor();
        }
        if (scene() == 5) {
            pushShader(nested_);
            nested_.drawVertices(3);
            popShader();
            check("popShader restores enclosing shader", internal::getCurrentShader() == &shader());
        }
        shaderDraw();
        popShader();
        check("popShader restores ordinary drawing", internal::getCurrentShader() == nullptr);
        if (scene() == 4) {
            // Shader pop preserves the active scissor for ordinary drawing.
            setColor(0, 1, 0, 1);
            drawRect(0, 0, width, height);
        }
        if (scene() != 3) popScissor();
        check("popScissor restores inactive state", !internal::currentTarget().currentScissor.active);
        setColor(0, 0, 1, 1);
        drawRect(60, 0, 4, height);
    }
    void verify(const Pixels& pixels, const char* target) {
        int wrong = 0;
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const bool covered = scene() == 3 || (x >= 12 && x < 40 && y >= 8 && y < 28);
                const int red = covered && scene() != 4 ? 255 : 0;
                const int green = (covered && scene() == 4) || (!covered && x < 4) ? 255 : 0;
                const int blue = x >= 60 ? 255 : 0;
                const auto* p = pixels.getData() + (y * width + x) * 4;
                if (p[0] != (blue ? 0 : red) || p[1] != (blue ? 0 : green) || p[2] != blue) ++wrong;
            }
        }
        std::printf("%s %s %s: mismatched pixels=%d/%d\n", target,
            generated() ? "generated" : "vertices", scenes[scene()], wrong, width * height);
        check("pixels inside and outside scissor", wrong == 0);
        // Optional evidence uses the same image that supplies the verdict.
        if (const char* directory = std::getenv("TC_SCISSOR_EVIDENCE")) {
            auto path = std::filesystem::path(directory) / (std::string(target) + "-" +
                (generated() ? "generated-" : "vertices-") + scenes[scene()] + ".png");
            check("evidence PNG saved", pixels.save(path).ok());
        }
    }
    void setup() override {
        check("mesh shader loads", mesh_.load(scissor_mesh_shader_desc));
        check("generated shader loads", generated_.load(scissor_generated_shader_desc));
        check("nested shader loads", nested_.load(scissor_generated_shader_desc));
        fbo_.allocate(width, height);
        capture_ = events().afterFrame.listen([this] {
            Pixels pixels;
            const bool read = grabScreen(pixels);
            check("window readback", read && pixels.getWidth() == width && pixels.getHeight() == height);
            if (read && pixels.getWidth() == width && pixels.getHeight() == height) verify(pixels, "window");
            if (++frame_ == sceneCount * 2) { completed = true; exitApp(); }
        });
    }
    void draw() override {
        fbo_.begin();
        render();
        fbo_.end();
        Pixels pixels;
        pixels.allocate(width, height, 4);
        if (fbo_.readPixels(pixels.getData())) verify(pixels, "fbo");
        else check("Fbo readback", false);
        render();
    }
};
} // namespace
TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc <= 1 || std::strcmp(argv[1], "--gpu-check") != 0) {
        std::puts("SKIP: shaderScissor needs --gpu-check and a display");
        return 0;
    }
#if defined(SOKOL_WGPU)
    std::puts("SKIP: WebGPU synchronous Fbo readback is unsupported");
    return 0;
#else
    WindowSettings settings;
    settings.setSize(width, height);
    settings.setHighDpi(false);
    settings.sampleCount = 1;
    return tcCoreTest::runDisplayTest<ScissorApp>(settings, failures, [] {
        check("all scenes completed", completed);
    });
#endif
}
