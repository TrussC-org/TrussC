#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <tcxHapPlayer.h>
#if defined(__linux__) && !defined(__ANDROID__)
#include "../../../platform/linux/tcVideoNV12Shader.h"
#endif
#include <array>
#include <cstdio>
#if defined(TC_TEXTURE_NODE_EGL) && defined(SOKOL_GLCORE)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif

namespace tcx::hap {
// Existing private test friend; synthetic encoded pixels exercise the real override.
struct HapBudgetTestAccess {
    static void prepare(Player& player, trussc::Texture&& encoded) {
        player.width_ = encoded.getWidth(); player.height_ = encoded.getHeight();
        player.texture_ = std::move(encoded);
        player.initialized_ = true;
        player.hapFormat_ = Format::YCoCgDXT5;
    }
};
}
using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool passed) {
    std::printf("%s: %s\n", passed ? "PASS" : "FAIL", label);
    if (!passed) ++failures;
}
bool approxEq(Vec2 a, Vec2 b) {
    return std::abs(a.x - b.x) < 0.001f && std::abs(a.y - b.y) < 0.001f;
}
template<class T> void lifetimeChecks(const char* label) {
    std::weak_ptr<void> expired;
    std::unique_ptr<TextureNode> node;
    {
        T source;
        expired = source.lifetimeToken();
        node = std::make_unique<TextureNode>(source);
        check(label, !expired.expired());
        T moved(std::move(source));
        check("move construction invalidates source observers", expired.expired());
        expired = moved.lifetimeToken();
        source = std::move(moved);
        check("move assignment invalidates source observers", expired.expired());
        expired = source.lifetimeToken();
    }
    check("destruction invalidates observers", expired.expired());
    int warnings = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.message.find("borrowed source was destroyed or moved") != std::string::npos) ++warnings;
    });
    Vec2 output(9, 9);
    node->draw();
    node->draw();
    check("expired source rejects mapping without changing output",
          !node->localToTexture(Vec2(1, 1), output) && approxEq(output, Vec2(9, 9)));
    node.reset(); // must not touch the dead source
    check("expired source warns only once including destruction", warnings == 1);
}
void sourceWarningChecks() {
    auto image = std::make_unique<Image>();
    TextureNode node(*image);
    node.setRect(0, 0, 8, 8);
    int warnings = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.message.find("borrowed source was destroyed or moved") != std::string::npos) ++warnings;
    });
    image.reset();
    node.draw();
    node.draw();
    check("initial expired source warns once", warnings == 1);
    auto fbo = std::make_unique<Fbo>();
    node.setSource(*fbo);
    node.draw(); // live but unallocated is safe and does not warn
    check("switch away from expired Image to live Fbo", warnings == 1);
    fbo.reset();
    node.draw();
    node.draw();
    check("replacement Fbo expiration warns once again", warnings == 2);
    auto texture = std::make_unique<Texture>();
    node.setSource(*texture);
    node.draw();
    check("switch away from expired Fbo to live Texture", warnings == 2);
    texture.reset();
    node.draw();
    node.draw();
    check("replacement Texture expiration warns once again", warnings == 3);
    Image nextImage;
    node.setSource(nextImage);
    node.draw();
    check("switch away from expired Texture to live Image", warnings == 3);
}
struct SwitchingSource : HasTexture {
    Texture* current = nullptr;
    mutable int calls = 0;
    Texture& getTexture() override { ++calls; return *current; }
    const Texture& getTexture() const override { ++calls; return *current; }
};
struct TreeRoot : RectNode {
    void renderChildren() { drawChildren(); }
};
void drawTree(Node& node) {
    auto root = std::make_shared<TreeRoot>();
    root->addChild(std::shared_ptr<Node>(&node, [](Node*) {}));
    root->renderChildren();
}
using Bytes = std::array<unsigned char, 8 * 8 * 4>;
Bytes render(Fbo& target, const std::function<void()>& draw) {
    target.begin();
    clear(0, 0, 0, 0);
    setColor(1, 1, 1, 1);
    draw();
    target.end();
    Bytes pixels{};
    check("readback", target.readPixels(pixels.data()));
    return pixels;
}
void pixelChecks() {
    Pixels pixels;
    pixels.allocate(8, 4, 4);
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 8; ++x) {
        auto* p = pixels.getData() + (y * 8 + x) * 4;
        p[0] = static_cast<unsigned char>(20 + x * 25);
        p[1] = static_cast<unsigned char>(30 + y * 50);
        p[2] = 70;
        p[3] = 255;
    }
    Image image;
    image.allocate(8, 4);
    image.getPixels().setFromPixels(pixels.getData(), 8, 4, 4);
    image.setDirty();
    image.update();
    Texture& texture = image.getTexture();
    texture.setFilter(TextureFilter::Nearest);
    Fbo target;
    target.allocate(8, 8);
    TextureNode node(image);
    node.setRect(0, 0, 8, 8);
    check("default Stretch", node.getFitMode() == FitMode::Stretch);
    // Explicit expected source/destination mappings, independent of node code.
    const Rect sources[] = {Rect(0,0,8,4), Rect(0,0,8,4), Rect(2,0,4,4), Rect(0,0,8,4)};
    const Rect destinations[] = {Rect(0,0,8,4), Rect(0,2,8,4), Rect(0,0,8,8), Rect(0,0,8,8)};
    const FitMode modes[] = {FitMode::None, FitMode::Fit, FitMode::Fill, FitMode::Stretch};
    for (int crop = 0; crop < 2; ++crop) for (int mode = 0; mode < 4; ++mode) {
        Rect source = sources[mode], destination = destinations[mode];
        node.resetSubsection();
        if (crop) {
            node.setSubsection(Rect(2,1,4,2));
            source = Rect(2,1,4,2);
            if (mode == 0) destination = Rect(0,0,4,2);
            if (mode == 2) source = Rect(3,1,2,2);
        }
        node.setFitMode(modes[mode]);
        const auto actual = render(target, [&] { drawTree(node); });
        bool correct = true;
        for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) {
            Vec2 mapped;
            const bool inside = x >= destination.x && x < destination.x + destination.width &&
                                y >= destination.y && y < destination.y + destination.height;
            const Vec2 expected(source.x + (x + 0.5f - destination.x) * source.width / destination.width,
                                source.y + (y + 0.5f - destination.y) * source.height / destination.height);
            correct &= node.localToTexture(Vec2(x + 0.5f, y + 0.5f), mapped) == inside;
            if (inside) correct &= approxEq(mapped, expected);
            for (int c = 0; c < 4; ++c) {
                const int value = inside ? pixels.getData()[(int(expected.y) * 8 + int(expected.x)) * 4 + c] : 0;
                correct &= actual[(y * 8 + x) * 4 + c] == value;
            }
        }
        std::printf("crop=%d mode=%d\n", crop, mode);
        check("all pixels and inverse mapping match expected", correct);
    }
    node.resetSubsection();
    node.setFitMode(FitMode::None);
    node.setSize(4, 2);
    const auto clipped = render(target, [&] { drawTree(node); });
    bool clippedCorrectly = true;
    for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) for (int c = 0; c < 4; ++c) {
        const int expected = x < 4 && y < 2 ? pixels.getData()[(y * 8 + x) * 4 + c] : 0;
        clippedCorrectly &= clipped[(y * 8 + x) * 4 + c] == expected;
    }
    check("None clips native source to smaller node", clippedCorrectly);
    node.setFitMode(FitMode::Stretch);
    node.setSize(0, 8);
    Vec2 output;
    check("zero node extent rejected", !node.localToTexture(Vec2(0,0), output));
    node.setSize(8, 8);
    node.setSubsection(Rect(-1,0,2,2));
    check("out-of-bounds subsection rejected", !node.localToTexture(Vec2(0,0), output));
    node.setFitMode(FitMode::Fit);
    node.setSubsection(Rect(0,0,1e-40f,1e-40f));
    output = Vec2(9,9);
    check("tiny subsection rejects unrepresentable fit and preserves output",
          !node.localToTexture(Vec2(4,4), output) && approxEq(output, Vec2(9,9)));
    const auto tiny = render(target, [&] { node.draw(); });
    check("tiny subsection draws nothing", tiny == Bytes{});
    node.setFitMode(FitMode::Stretch);
    node.resetSubsection();
    // A tree without TextureNode is byte-identical before/after rendering it.
    struct Scene : RectNode {
        void draw() override { setColor(0.2f,0.4f,0.8f,1); drawRect(1,2,4,3); }
    } scene;
    const auto before = render(target, [&] { drawTree(scene); });
    render(target, [&] { drawTree(node); });
    const auto after = render(target, [&] { drawTree(scene); });
    check("existing scene byte-identical", before == after);
    const auto direct = render(target, [&] { texture.draw(0,0,8,8); });
    const auto plain = render(target, [&] { TextureNode monitor(texture); monitor.setSize(8,8); drawTree(monitor); });
    check("plain Texture byte-identical to direct draw", direct == plain);
    Texture replacement;
    Pixels blue;
    blue.allocate(2,2,4);
    for (int i = 0; i < 4; ++i) {
        blue.getData()[i*4] = 0;
        blue.getData()[i*4+1] = 0;
        blue.getData()[i*4+2] = 255;
        blue.getData()[i*4+3] = 255;
    }
    replacement.allocate(blue);
    SwitchingSource switching;
    switching.current = &texture;
    TextureNode dynamic(switching);
    dynamic.setSize(8,8);
    render(target, [&] { dynamic.draw(); });
    check("getTexture resolved and source hook used", switching.calls == 2);
    switching.current = &replacement;
    const auto switched = render(target, [&] { dynamic.draw(); });
    check("getTexture refreshed next draw", switching.calls == 4);
    check("new texture content is drawn", switched[0] == 0 && switched[1] == 0 && switched[2] == 255);
    node.setSource(replacement);
    const auto setterTexture = render(target, [&] { drawTree(node); });
    check("setSource Texture replaces Image pixels", setterTexture == switched);
    node.setSource(image);
    const auto setterImage = render(target, [&] { drawTree(node); });
    check("setSource Image replaces Texture pixels", setterImage == direct);
    std::weak_ptr<void> persistentToken = image.lifetimeToken();
    image.allocate(8,4);
    check("reallocation preserves source observers", !persistentToken.expired());
    // Fbo uses GL-native storage and versioning. Two monitors recorded before
    // and after a rewrite must preserve their respective source versions.
    Fbo source;
    source.allocate(8,8);
    source.getTexture().setFilter(TextureFilter::Nearest);
    source.begin(); clear(1,0,0,1); setColor(0,1,0,1); drawRect(0,0,8,4); source.end();
    TextureNode monitor(source);
    monitor.setSize(8,8);
    const auto fboDirect = render(target, [&] { source.draw(0,0,8,8); });
    const auto fboNode = render(target, [&] { drawTree(monitor); });
    check("Fbo orientation matches direct draw", fboDirect == fboNode);
    node.setSource(source);
    const auto setterFbo = render(target, [&] { drawTree(node); });
    check("setSource Fbo replaces Image with correct orientation", setterFbo == fboDirect);
    node.setSource(replacement);
    const auto setterAfterFbo = render(target, [&] { drawTree(node); });
    check("setSource Texture clears previous Fbo behavior", setterAfterFbo == switched);
    node.setFitMode(FitMode::Fit);
    node.setSubsection(Rect(0,0,1,1));
    node.setSource(source);
    Vec2 point;
    check("setSource preserves rect fit and subsection",
          node.getWidth() == 8 && node.getHeight() == 8 && node.getFitMode() == FitMode::Fit &&
          node.localToTexture(Vec2(4,4), point) && approxEq(point, Vec2(0.5f,0.5f)));
    monitor.setSubsection(Rect(0,0,8,4));
    const auto fboCrop = render(target, [&] { drawTree(monitor); });
    bool green = true;
    for (size_t i = 0; i < fboCrop.size(); i += 4) {
        green &= fboCrop[i] == 0 && fboCrop[i+1] == 255 && fboCrop[i+2] == 0 && fboCrop[i+3] == 255;
    }
    check("Fbo subsection uses top-left texture coordinates", green);
    monitor.resetSubsection();
    const auto versions = render(target, [&] {
        monitor.setSize(4,8);
        monitor.draw();
        source.begin(); clear(0,0,1,1); source.end();
        pushMatrix(); translate(4,0); monitor.draw(); popMatrix();
    });
    check("Fbo version before rewrite stays green", versions[(1*8+1)*4+1] == 255);
    check("Fbo version after rewrite becomes blue", versions[(1*8+5)*4+2] == 255);
}
void finishFrame() {
    sg_commit();
    ++internal::currentWindowContext().resourceTickCount;
    internal::drainPendingGpuDestroys();
}
// Compare crop/fit against rendering the source normally at native size,
// then sampling that converted image. This oracle never uses the node hook.
void convertedSourceChecks(const HasTexture& player, const std::function<void()>& direct = {}) {
    Fbo native, target;
    native.allocate(8,8); target.allocate(8,8);
    render(native, [&] { if (direct) direct(); else player.draw(0,0,8,4); });
    Image converted;
    converted.allocate(8,8);
    native.readPixels(converted.getPixels().getData());
    check("player converted draw produces opaque pixels",
          converted.getPixels().getData()[(1*8+1)*4+3] == 255);
    converted.setDirty(); converted.update();
    converted.getTexture().setFilter(TextureFilter::Nearest);
    TextureNode node(player);
    node.setSize(8,8);
    const FitMode modes[] = {FitMode::None, FitMode::Fit, FitMode::Fill, FitMode::Stretch};
    for (bool crop : {false, true}) for (auto mode : modes) {
        node.resetSubsection();
        Rect source(0,0,8,4), dest(0,0,8,8);
        if (crop) { node.setSubsection(Rect(2,1,4,2)); source = Rect(2,1,4,2); }
        if (mode == FitMode::None) dest = Rect(0,0,source.width,source.height);
        if (mode == FitMode::Fit) dest = Rect(0,2,8,4);
        if (mode == FitMode::Fill) source = crop ? Rect(3,1,2,2) : Rect(2,0,4,4);
        node.setFitMode(mode);
        const auto expected = render(target, [&] {
            converted.getTexture().drawSubsection(dest.x,dest.y,dest.width,dest.height,
                                                  source.x,source.y,source.width,source.height);
        });
        const auto actual = render(target, [&] { node.draw(); });
        check("converted source crop/fit matches player draw", actual == expected);
        Vec2 point(9,9);
        check("converted source mapping uses display dimensions",
              node.localToTexture(Vec2(dest.x+0.5f,dest.y+0.5f),point) &&
              approxEq(point, Vec2(source.x+0.5f*source.width/dest.width,
                                   source.y+0.5f*source.height/dest.height)));
        finishFrame();
    }
}
void videoPixelChecks() {
#if defined(__linux__) && !defined(__ANDROID__)
    struct NV12Probe : VideoPlayer {
        void draw(float, float, float, float) const override { convertedSourceChecks(*this, [&] { VideoPlayer::draw(0,0,8,4); }); }
    } player;
    internal::VideoPlayerPlatformAccess::setDimensions(player,8,4);
    for (int degrees : {0,90,180,270}) for (bool mirrored : {false,true}) {
        const internal::VideoRotation rotation{degrees,mirrored};
        const int width = rotation.swapsSize() ? 4 : 8;
        const int height = rotation.swapsSize() ? 8 : 4;
        Texture y, uv;
        unsigned char ys[32], uvs[16];
        for (int i=0; i<32; ++i) ys[i] = 30 + i*6;
        for (int i=0; i<16; i+=2) { uvs[i] = 100; uvs[i+1] = 160; }
        y.allocate(width,height,TextureFormat::R8,TextureUsage::Dynamic); y.loadData(ys,width,height,1);
        uv.allocate(width/2,height/2,TextureFormat::RG8,TextureUsage::Dynamic); uv.loadData(uvs,width/2,height/2,2);
        y.setFilter(TextureFilter::Nearest); uv.setFilter(TextureFilter::Nearest);
        internal::NV12VideoShader shader(rotation); shader.loadShader();
        std::printf("NV12 rotation=%d mirrored=%d\n",degrees,mirrored);
        // Dispatch the oracle through the seam while synthetic NV12 state is live.
        internal::VideoPlayerPlatformAccess::drawNV12ForTests(player,&shader,std::move(y),std::move(uv),0,0,8,4);
        finishFrame();
    }
#endif
    VideoPlayer rgbaPlayer;
    internal::VideoPlayerPlatformAccess::setDimensions(rgbaPlayer,8,4);
    unsigned char ordinary[128];
    for (int i=0; i<32; ++i) {
        ordinary[i*4]=30+i*6; ordinary[i*4+1]=80; ordinary[i*4+2]=150; ordinary[i*4+3]=255;
    }
    rgbaPlayer.getTexture().allocate(8,4,TextureFormat::RGBA8,TextureUsage::Dynamic);
    rgbaPlayer.getTexture().loadData(ordinary,8,4,4);
    rgbaPlayer.getTexture().setFilter(TextureFilter::Nearest);
    convertedSourceChecks(rgbaPlayer);
    tcx::hap::Player hap;
    Texture encoded;
    unsigned char rgba[128];
    for (int i=0; i<32; ++i) {
        rgba[i*4]=100; rgba[i*4+1]=160; rgba[i*4+2]=0; rgba[i*4+3]=30+i*6;
    }
    encoded.allocate(8,4,TextureFormat::RGBA8,TextureUsage::Dynamic); encoded.loadData(rgba,8,4,4);
    encoded.setFilter(TextureFilter::Nearest);
    tcx::hap::HapBudgetTestAccess::prepare(hap,std::move(encoded));
    convertedSourceChecks(hap);
}
#if defined(TC_TEXTURE_NODE_EGL) && defined(SOKOL_GLCORE)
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
        pixelChecks();
        finishFrame();
        videoPixelChecks();
        finishFrame();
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
    sourceWarningChecks();
    lifetimeChecks<Texture>("Texture lifetime");
    lifetimeChecks<Image>("Image lifetime");
    lifetimeChecks<Fbo>("Fbo / ScreenRecorder lifetime token");
    lifetimeChecks<VideoPlayer>("VideoPlayer lifetime");
    lifetimeChecks<VideoGrabber>("VideoGrabber lifetime");
#if defined(TC_TEXTURE_NODE_EGL) && defined(SOKOL_GLCORE)
    return runSurfaceless();
#else
    std::puts("SKIP: surfaceless EGL unavailable");
    return failures ? 1 : 77;
#endif
}
