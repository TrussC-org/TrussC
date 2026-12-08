// #1741: custom Shader coverage accumulates in the target alpha channel.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "alpha.glsl.h"
#include <array>
#include <cstdio>
#include <cstring>
#if defined(TC_SHADER_ALPHA_EGL) && defined(SOKOL_GLCORE)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif

using namespace tc;
namespace {
int failures = 0;
bool completed = false;
void check(const char* label, bool passed) {
    std::printf("%s: %s\n", passed ? "PASS" : "FAIL", label);
    if (!passed) ++failures;
}
struct InspectShader : Shader {
    sg_pipeline_desc description() { return createPipelineDesc(); }
};
void descriptorChecks() {
    const auto blend = InspectShader{}.description().colors[0].blend;
    check("Shader uses straight RGB and accumulated alpha", blend.enabled &&
        blend.src_factor_rgb == SG_BLENDFACTOR_SRC_ALPHA &&
        blend.dst_factor_rgb == SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA &&
        blend.src_factor_alpha == SG_BLENDFACTOR_ONE &&
        blend.dst_factor_alpha == SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA);
}
void pixelChecks() {
    Shader shader;
    if (!shader.load(alpha_shader_desc)) { check("custom Shader loads", false); return; }
    Fbo fbo;
    fbo.allocate(32, 16);
    fbo.begin();
    clear();
    // Clip-space quads overlap in the center, with singly covered edges.
    for (float left : {-1.0f, -0.5f}) {
        const float right = left + 1.5f;
        ShaderVertex quad[] = {
            {left,-1,0,0,0,1,0,0,0.5f}, {right,-1,0,0,0,1,0,0,0.5f},
            {right,1,0,0,0,1,0,0,0.5f}, {left,1,0,0,0,1,0,0,0.5f}};
        shader.submitVertices(quad, 4, PrimitiveType::Quads);
    }
    fbo.end();
    std::array<unsigned char, 32 * 16 * 4> pixels{};
    const bool read = fbo.readPixels(pixels.data());
    check("Fbo RGBA readback", read);
    if (!read) return;
    for (int x : {2, 16, 29}) {
        const int alpha = pixels[(8 * 32 + x) * 4 + 3];
        const int wanted = x == 16 ? 191 : 128;
        std::printf("alpha x=%d actual=%d expected=%d ±1\n", x, alpha, wanted);
        check(x == 16 ? "overlap alpha accumulates" : "single quad alpha", std::abs(alpha - wanted) <= 1);
    }
    completed = true;
}
class AlphaApp : public App {
    void draw() override { pixelChecks(); exitApp(); }
};
#if defined(TC_SHADER_ALPHA_EGL) && defined(SOKOL_GLCORE)
int runSurfaceless() {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    bool initialized = false;
    auto cleanup = [&] {
        if (context != EGL_NO_CONTEXT) {
            eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglDestroyContext(display, context);
        }
        if (initialized) eglTerminate(display);
        eglReleaseThread();
    };
    auto unavailable = [&](const char* reason) {
        cleanup();
        std::printf("SKIP: surfaceless EGL unavailable: %s\n", reason);
        return failures ? 1 : 77;
    };
    auto getPlatform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
    if (!getPlatform) return unavailable("platform display extension missing");
    display = getPlatform(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (display == EGL_NO_DISPLAY) return unavailable("no display");
    EGLint major, minor;
    if (!eglInitialize(display, &major, &minor)) return unavailable("display initialization failed");
    initialized = true;
    if (!eglBindAPI(EGL_OPENGL_API)) return unavailable("OpenGL API binding failed");
    const EGLint attributes[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE};
    EGLConfig config; EGLint count;
    if (!eglChooseConfig(display, attributes, &config, 1, &count) || count != 1)
        return unavailable("no usable config");
    const EGLint contextAttributes[] = {EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 3,
        EGL_CONTEXT_OPENGL_PROFILE_MASK, EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE};
    context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes);
    if (context == EGL_NO_CONTEXT) return unavailable("context creation failed");
    if (!eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context))
        return unavailable("make-current failed");
    sg_desc desc = {};
    desc.environment.defaults.color_format = SG_PIXELFORMAT_RGBA8;
    desc.environment.defaults.depth_format = SG_PIXELFORMAT_DEPTH_STENCIL;
    desc.environment.defaults.sample_count = 1;
    sg_setup(&desc);
    sgl_desc_t gl = {}; sgl_setup(&gl);
    {
        // Fbo commands use a real recording context, but never a swapchain.
        internal::WindowContext owner;
        auto* previous = internal::currentWindowCtx();
        internal::currentWindowCtx() = &owner;
        pixelChecks();
        sg_commit();
        internal::currentWindowCtx() = previous;
    }
    sgl_shutdown();
    sg_shutdown();
    cleanup();
    check("pixel suite completed", completed);
    return failures ? 1 : 0;
}
#endif
} // namespace
TC_CORE_TEST_MAIN(int argc, char** argv) {
    descriptorChecks();
    if (argc > 1 && std::strcmp(argv[1], "--gpu-check") == 0) {
#if defined(SOKOL_WGPU)
        std::puts("SKIP: WebGPU Fbo synchronous readback is unsupported");
        return failures ? 1 : 0;
#else
        WindowSettings settings; settings.setSize(32, 16); settings.sampleCount = 1;
        return tcCoreTest::runDisplayTest<AlphaApp>(settings, failures,
            [] { check("pixel suite completed", completed); });
#endif
    }
#if defined(TC_SHADER_ALPHA_EGL) && defined(SOKOL_GLCORE)
    return runSurfaceless();
#else
    std::puts("SKIP: surfaceless EGL unavailable; run --gpu-check with a display");
    return failures ? 1 : 0;
#endif
}
