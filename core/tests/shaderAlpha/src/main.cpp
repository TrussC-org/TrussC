// #1741 / #1755: custom Shader blending and target alpha accumulation.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "alpha.glsl.h"
#include <array>
#include <cstdio>
#include <cstdlib>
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
#include "fboAlphaChecks.h"
void pixelChecks() {
    fboAlphaChecks();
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
struct LegacyBlendShader : Shader {
    sg_pipeline_desc createPipelineDesc() override {
        auto desc = Shader::createPipelineDesc();
        desc.colors[0].blend.enabled = false;
        return desc;
    }
};
void warningChecks() {
    int warnings = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.level == LogLevel::Warning && event.message.find("blend in createPipelineDesc()") != std::string::npos &&
            event.message.find("ignored since v0.9.1 (#1757)") != std::string::npos &&
            event.message.find("shader.setBlendMode(BlendMode::Disabled);") != std::string::npos) ++warnings;
    });
    LegacyBlendShader legacy;
    check("legacy shader first load", legacy.load(alpha_shader_desc));
    check("legacy shader second load", legacy.load(alpha_shader_desc));
    check("blend override warns every load", warnings == 2);
    Fbo target;
    target.allocate(16,16);
    target.begin();
    setBlendMode(BlendMode::Add);
    ShaderVertex quad[] = {{-1,-1,0,0,0,1,0,0,0.25f}, {1,-1,0,0,0,1,0,0,0.25f},
        {1,1,0,0,0,1,0,0,0.25f}, {-1,1,0,0,0,1,0,0,0.25f}};
    legacy.submitVertices(quad,4,PrimitiveType::Quads);
    const auto desc = sg_query_pipeline_desc(internal::currentTarget().deferredShaderDraws.back().pipeline);
    check("subclass blend ignored at draw", desc.colors[0].blend.enabled &&
        desc.colors[0].blend.dst_factor_rgb == SG_BLENDFACTOR_ONE);
    target.end();
    check("draw does not repeat load warning", warnings == 2);
    resetBlendMode();
}
BlendDesc customBlend() {
    BlendDesc desc;
    desc.rgb = {BlendFactor::One, BlendFactor::One, BlendOp::Maximum};
    desc.alpha = {BlendFactor::One, BlendFactor::One, BlendOp::Add};
    return desc;
}
Color expectedBlend(int scenario) {
    if (scenario == 5) return Color(1.0f, 0.8f, 0.4f, 0.5f);
    if (scenario == 0 || scenario == 6) return Color(0.35f, 0.175f, 0.0875f, 0.4375f);
    if (scenario == 2) return Color(0.8f, 0.4f, 0.2f, 0.5f);
    return Color(0.4f, 0.2f, 0.1f, 0.5f);
}
void blendScene(Shader& shader, bool generated, int scenario) {
    clear();
    setCustomBlendDesc(customBlend());
    setBlendMode(scenario == 0 || scenario >= 3 ? BlendMode::Alpha :
        scenario == 1 ? BlendMode::Add : BlendMode::Custom);
    shader.clearBlendMode();
    if (scenario == 4) shader.setBlendMode(BlendMode::Add);
    if (scenario == 5) shader.setBlendDesc(BlendDesc::premultipliedAdd());
    if (scenario == 6) { shader.setBlendMode(BlendMode::Add); shader.clearBlendMode(); }
    shader.begin();
    for (int i = 0; i < 2; ++i) {
        if (scenario == 3 && i == 1) setBlendMode(BlendMode::Add);
        if (generated) shader.drawVertices(3);
        else {
            ShaderVertex quad[] = {
                {-1,-1,0,0,0,0.8f,0.4f,0.2f,0.25f}, {1,-1,0,0,0,0.8f,0.4f,0.2f,0.25f},
                {1,1,0,0,0,0.8f,0.4f,0.2f,0.25f}, {-1,1,0,0,0,0.8f,0.4f,0.2f,0.25f}};
            shader.submitVertices(quad, 4, PrimitiveType::Quads);
        }
    }
    shader.end();
    if (scenario >= 4) {
        check("own blend preserves global mode and custom slot", getBlendMode() == BlendMode::Alpha &&
            getCustomBlendDesc() == customBlend() &&
            internal::currentTarget().customBlendId == internal::blendDescId(customBlend()));
        shader.clearBlendMode(); // Recorded draws retain their own selection.
    }
    // Both the selected mode and the custom descriptor must already be captured.
    setCustomBlendDesc(BlendDesc{});
    setBlendMode(BlendMode::Disabled);
}
void expectBlend(const Pixels& pixels, int scenario, bool alpha) {
    const auto actual = pixels.getColor(pixels.getWidth()/2, pixels.getHeight()/2);
    const auto expected = expectedBlend(scenario);
    std::printf("blend scenario=%d actual=%g,%g,%g,%g expected=%g,%g,%g,%g\n", scenario,
        actual.r, actual.g, actual.b, actual.a, expected.r, expected.g, expected.b, expected.a);
    auto matches = [](float a, float b) { return std::abs(a-b) <= 2.f/255; };
    check("shader blend RGB", matches(actual.r,expected.r) && matches(actual.g,expected.g) && matches(actual.b,expected.b));
    if (alpha) check("shader blend alpha", matches(actual.a,expected.a));
}
void blendFboChecks() {
    warningChecks();
    for (bool generated : {false, true}) {
        Shader shader;
        check("blend shader loads", shader.load(generated ? overlay_shader_desc : alpha_shader_desc));
        Fbo fbo;
        fbo.allocate(32, 16);
        for (int scenario = 0; scenario < 7; ++scenario) {
            std::printf("Fbo generated=%d scenario=%d\n", generated, scenario);
            fbo.begin();
            blendScene(shader, generated, scenario);
            fbo.end();
            Pixels pixels;
            pixels.allocate(32,16,4);
            check("blend Fbo readback", fbo.readPixels(pixels.getData()));
            expectBlend(pixels, scenario, true);
        }
        // Shapes and custom shaders accumulate identical Add alpha on a clear canvas.
        fbo.begin();
        clear();
        setBlendMode(BlendMode::Add);
        setColor(0.8f,0.4f,0.2f,0.25f);
        drawRect(0,0,32,16);
        drawRect(0,0,32,16);
        fbo.end();
        Pixels pixels;
        pixels.allocate(32,16,4);
        check("shape Add readback", fbo.readPixels(pixels.getData()));
        expectBlend(pixels, 1, true);
    }
    resetBlendMode();
}
#include "ownBlendChecks.h"
class AlphaApp : public App {
    Shader mesh_, generated_;
    EventListener capture_;
    int scene_ = 0;
    void setup() override {
        check("window mesh loads", mesh_.load(alpha_shader_desc));
        check("window generated loads", generated_.load(overlay_shader_desc));
        capture_ = events().afterFrame.listen([this] {
            std::printf("window generated=%d scenario=%d\n", scene_ >= 7, scene_%7);
            Pixels pixels;
            check("window blend readback", grabScreen(pixels));
            if (pixels.isAllocated()) expectBlend(pixels, scene_%7, false);
            if (++scene_ == 14) { completed = true; exitApp(); }
        });
    }
    void draw() override {
        if (scene_ == 0) { pixelChecks(); blendFboChecks(); ownBlendChecks(); completed = false; }
        blendScene(scene_ < 7 ? mesh_ : generated_, scene_ >= 7, scene_%7);
    }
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
        internal::RenderContext render;
        internal::WindowContext owner;
        owner.render = &render;
        auto* previous = internal::currentWindowCtx();
        internal::currentWindowCtx() = &owner;
        pixelChecks();
        blendFboChecks();
        ownBlendChecks();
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
