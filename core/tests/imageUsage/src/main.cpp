// #1810: loaded Images are editable by default, with explicit Immutable opt-in.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <array>
#include <chrono>
#include <iterator>
#include <cstdio>
#include <cstring>
#include <fstream>
#if defined(TC_IMAGE_USAGE_EGL) && defined(SOKOL_GLCORE)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif
using namespace tc;
namespace {
int failures = 0;
fs::path source;
std::vector<unsigned char> encoded;
void check(const char* label, bool passed) {
    std::printf("%s: %s\n", passed ? "PASS" : "FAIL", label);
    if (!passed) ++failures;
}
void cpuChecks() {
    int usageWarnings = 0;
    auto usageListener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.level == LogLevel::Warning && event.message ==
            "[Image] Image::setUsage() accepts only TextureUsage::Immutable, TextureUsage::Dynamic or TextureUsage::Stream; keeping current usage") ++usageWarnings;
    });
    int expectedUsageWarnings = 0;
    for (auto accepted : {TextureUsage::Immutable, TextureUsage::Dynamic, TextureUsage::Stream}) {
        Image selection;
        selection.setUsage(accepted);
        check("accepted usage does not warn", usageWarnings == expectedUsageWarnings);
        for (auto rejected : {TextureUsage::RenderTarget, TextureUsage::Storage}) {
            for (int repeat = 0; repeat < 2; ++repeat) {
                selection.setUsage(rejected);
                check("invalid usage warns on every call and names accepted values", usageWarnings == ++expectedUsageWarnings);
            }
        }
        selection.allocate(4, 4);
        check("invalid usage on empty Image preserves selected usage for allocation", selection.getTexture().getUsage() == accepted);
        selection.setColor(0, 0, Color(1, 0, 0, 1));
        const auto color = selection.getColor(0, 0);
        for (auto rejected : {TextureUsage::RenderTarget, TextureUsage::Storage}) {
            selection.setUsage(rejected);
            check("invalid usage on allocated Image preserves usage and pixels", selection.getTexture().getUsage() == accepted && selection.getColor(0, 0) == color);
            check("allocated invalid usage warns with accepted values", usageWarnings == ++expectedUsageWarnings);
        }
    }
    int warnings = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.level == LogLevel::Warning && event.message.find(
            "Image::update() on an Immutable image does nothing; call setUsage(TextureUsage::Dynamic)") != std::string::npos) ++warnings;
    });
    Image image;
    image.setUsage(TextureUsage::Immutable);
    image.allocate(4, 4);
    check("empty setUsage survives allocate", image.getTexture().getUsage() == TextureUsage::Immutable);
    image.update();
    image.update();
    image.clear();
    check("empty setUsage survives load", image.load(source).ok() && image.getTexture().getUsage() == TextureUsage::Immutable);
    image.update();
    image.setUsage(TextureUsage::Dynamic);
    image.setUsage(TextureUsage::Immutable);
    image.update();
    check("warning remains once per Image across reload and usage changes", warnings == 1);
    Image another;
    another.setUsage(TextureUsage::Immutable);
    another.update();
    check("distinct Images each warn", warnings == 2);
    Image loaded;
    check("CPU-only load defaults to Dynamic", loaded.load(source).ok() && loaded.getTexture().getUsage() == TextureUsage::Dynamic);
    Image moved(std::move(loaded));
    check("move retains selected usage", moved.getTexture().getUsage() == TextureUsage::Dynamic);
}
std::array<unsigned char, 64> drawImage(Image& image) {
    Fbo target;
    target.allocate(4, 4);
    target.begin(0, 0, 0, 0);
    setColor(1.0f);
    image.draw(0, 0);
    target.end();
    std::array<unsigned char, 64> bytes{};
    check("loaded Image draw readback succeeds", target.readPixels(bytes.data()));
    return bytes;
}
std::array<unsigned char, 4> drawMinified(Image& image) {
    Fbo target;
    target.allocate(1, 1);
    target.begin(0, 0, 0, 0);
    setColor(1.0f);
    image.draw(0, 0, 1, 1);
    target.end();
    std::array<unsigned char, 4> bytes{};
    check("minified Image readback succeeds", target.readPixels(bytes.data()));
    return bytes;
}
void expectCpu(Image& image) {
    if (!image.isAllocated()) { check("Image has CPU pixels for comparison", false); return; }
    const auto actual = drawImage(image);
    check("draw matches current CPU pixels", std::memcmp(actual.data(), image.getPixelsData(), actual.size()) == 0);
}
void gpuChecks() {
    for (bool mipmaps : {false, true}) {
        for (bool memory : {false, true}) {
            Image dynamic, immutable;
            immutable.setUsage(TextureUsage::Immutable);
            auto load = [&](Image& image) {
                return memory ? image.loadFromMemory(encoded.data(), int(encoded.size()), mipmaps) : image.load(source, mipmaps);
            };
            check("Dynamic load succeeds", load(dynamic).ok());
            check("explicit Immutable load succeeds", load(immutable).ok());
            check("loaded textures record selected usage", dynamic.getTexture().getUsage() == TextureUsage::Dynamic &&
                immutable.getTexture().getUsage() == TextureUsage::Immutable);
            check("load builds requested mip chain", dynamic.getTexture().getNumMipLevels() == (mipmaps ? 3 : 1));
            const auto original = drawImage(immutable);
            check("Dynamic and Immutable loads draw identical pixels", drawImage(dynamic) == original);
            expectCpu(dynamic);
            if (mipmaps) check("loaded mip chains draw identical pixels", drawMinified(dynamic) == drawMinified(immutable));
            const auto handle = dynamic.getTexture().getImage().id;
            for (auto rejected : {TextureUsage::RenderTarget, TextureUsage::Storage}) {
                dynamic.setUsage(rejected);
                check("invalid usage preserves allocated GPU texture", dynamic.getTexture().getImage().id == handle &&
                    dynamic.getTexture().getUsage() == TextureUsage::Dynamic);
            }
            dynamic.setColor(0, 0, Color(0, 0, 1, 1));
            dynamic.update();
            expectCpu(dynamic);
            check("edit changes drawn pixels without rebuilding texture", drawImage(dynamic) != original && dynamic.getTexture().getImage().id == handle);
            if (mipmaps) {
                for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x)
                    dynamic.setColor(x, y, Color(0, 0, 1, 1));
                dynamic.update();
                check("update regenerates lower mip levels", drawMinified(dynamic) == std::array<unsigned char, 4>{0, 0, 255, 255});
            }
            immutable.setColor(0, 0, Color(0, 0, 1, 1));
            immutable.update();
            immutable.update();
            check("Immutable update preserves GPU contents", drawImage(immutable) == original);
            immutable.setUsage(TextureUsage::Dynamic);
            expectCpu(immutable);
            immutable.setUsage(TextureUsage::Immutable);
            expectCpu(immutable);
            check("usage round trip preserves mipmaps", immutable.getTexture().getNumMipLevels() == (mipmaps ? 3 : 1));
            for (auto usage : {TextureUsage::Dynamic, TextureUsage::Immutable}) {
                immutable.setUsage(usage);
                immutable.mirrorH();
                immutable.resize(8, 8);
                immutable.halve();
                immutable.crop(0, 0, 4, 4);
                expectCpu(immutable);
                check("transforms preserve usage and mipmaps", immutable.getTexture().getUsage() == usage &&
                    immutable.getTexture().getNumMipLevels() == (mipmaps ? 3 : 1));
            }
            // Simulate end-of-frame retirement in this windowless harness.
            sg_commit();
            internal::drainPendingGpuDestroys();
        }
        Image async;
        int events = 0;
        auto listener = async.onLoad.listen([&](LoadResult& result) { ++events; check("async load succeeds", result.ok()); });
        async.loadAsync(source, mipmaps);
        internal::waitForResourceLoadsForTests();
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        check("async completion is Dynamic", events == 1 && !async.isLoading() && async.getTexture().getUsage() == TextureUsage::Dynamic);
        async.setColor(0, 0, Color(0, 1, 0, 1));
        async.update();
        expectCpu(async);

        // Loading inside draw() must suspend/resume the active pass and retain
        // drawing recorded before the initial Dynamic upload.
        Fbo target;
        target.allocate(8, 4);
        target.begin(0, 0, 0, 0);
        setColor(0, 0, 1, 1);
        drawRect(0, 0, 8, 4);
        Image inPass;
        check("in-pass Dynamic load succeeds", inPass.load(source, mipmaps).ok());
        setColor(1.0f);
        inPass.draw(4, 0);
        target.end();
        std::array<unsigned char, 128> bytes{};
        check("in-pass load readback succeeds", target.readPixels(bytes.data()));
        bool matches = inPass.isAllocated();
        for (int y = 0; y < 4 && matches; ++y) for (int x = 0; x < 8; ++x) {
            const unsigned char blue[] = {0, 0, 255, 255};
            const auto* expected = x < 4 ? blue : inPass.getPixelsData() + (y * 4 + x - 4) * 4;
            matches = matches && std::memcmp(bytes.data() + (y * 8 + x) * 4, expected, 4) == 0;
        }
        check("in-pass load preserves earlier drawing and displays loaded pixels", matches);
    }
}
#if defined(TC_IMAGE_USAGE_EGL) && defined(SOKOL_GLCORE)
int runSurfaceless() {
    EGLDisplay display = EGL_NO_DISPLAY;
    EGLContext context = EGL_NO_CONTEXT;
    bool initialized = false;
    // Other combined fixtures wrap the linked eglMakeCurrent (--wrap); resolve
    // this fixture's entry directly from the EGL implementation.
    const auto makeCurrent = reinterpret_cast<PFNEGLMAKECURRENTPROC>(eglGetProcAddress("eglMakeCurrent"));
    auto cleanup = [&] {
        if (context != EGL_NO_CONTEXT && makeCurrent) {
            makeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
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
    if (!makeCurrent) return unavailable("eglMakeCurrent not found");
    if (!makeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context))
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
        gpuChecks();
        sg_commit();
        internal::drainPendingGpuDestroys();
        internal::currentWindowCtx() = previous;
    }
    sgl_shutdown();
    sg_shutdown();
    cleanup();

    return failures ? 1 : 0;
}
#endif
} // namespace
TC_CORE_TEST_MAIN() {
    getMainThreadId();
    internal::appRunToken() = std::make_shared<std::atomic<bool>>(true);
    source = fs::temp_directory_path() / ("tc_imageUsage_" + std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()) + ".png");
    Pixels fixture;
    fixture.allocate(4, 4, 4);
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x)
        fixture.setColor(x, y, Color(x < 2 ? 1.f : 0.f, y < 2 ? 1.f : 0.f, 0, 1));
    check("fixture saved", fixture.save(source).ok());
    std::ifstream file(source, std::ios::binary);
    encoded.assign(std::istreambuf_iterator<char>(file), {});
    file.close();
    cpuChecks();
    int result = failures ? 1 : 0;
#if defined(TC_IMAGE_USAGE_EGL) && defined(SOKOL_GLCORE)
    result = runSurfaceless();
#else
    std::puts("SKIP: GPU checks require surfaceless EGL on Linux");
#endif
    fs::remove(source);
    return result;
}
