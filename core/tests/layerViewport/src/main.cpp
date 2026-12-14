#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <array>
#if defined(TC_LAYER_VIEWPORT_EGL) && defined(SOKOL_GLCORE)
#include <EGL/egl.h>
#include <EGL/eglext.h>
#endif
using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool passed) {
    std::printf("%s: %s\n", passed ? "PASS" : "FAIL", label);
    if (!passed) ++failures;
}
struct Paint : Node {
    Color color = Color(1, 0, 0);
    int draws = 0;
    void draw() override {
        ++draws;
        setColor(color);
        drawRect(0, 0, 16, 16);

    }
};
struct HitPaint : RectNode {
    void draw() override { setColor(1, 0, 0); drawRect(0, 0, getWidth(), getHeight()); }
};
struct TreeDriver : Node {
    using Node::drawChildren;
};
void drawNode(const Node::Ptr& node) {
    auto driver = std::make_shared<TreeDriver>();
    driver->addChild(node);
    driver->drawChildren();
}
using Buffer = std::array<unsigned char, 32 * 32 * 4>;
Buffer read(Fbo& fbo) {
    Buffer pixels{};
    check("RGBA readback", fbo.readPixels(pixels.data()));
    return pixels;
}
void expect(const Buffer& pixels, int x, int y, Color color, const char* label) {
    const size_t offset = (y * 32 + x) * 4;
    bool matches = true;
    for (int channel = 0; channel < 4; ++channel) {
        const float wanted[] = {color.r, color.g, color.b, color.a};
        matches &= std::abs(int(pixels[offset + channel]) - int(std::round(wanted[channel] * 255))) <= 1;
    }
    if (!matches) std::printf("pixel %d,%d = %d,%d,%d,%d\n", x, y,
        pixels[offset], pixels[offset+1], pixels[offset+2], pixels[offset+3]);
    check(label, matches);
}
// Exercise actual dispatch after drawing, including the offscreen camera stamp
// on LayerNode children. A pickable canvas stands in for the window image.
void pickingChecks(Window& fixture) {
    auto& window = internal::WindowRequestAccess::context(fixture);
    Fbo screen;
    screen.allocate(100, 100);
    for (int scenario = 0; scenario < 3; ++scenario) {
        const bool viewport = scenario != 0;
        auto root = std::make_shared<TreeDriver>();
        auto parent = std::make_shared<Node>();
        parent->setPos(10, 0);
        std::shared_ptr<RectNode> boundary = viewport
            ? std::static_pointer_cast<RectNode>(std::make_shared<ViewportNode>())
            : std::static_pointer_cast<RectNode>(std::make_shared<LayerNode>());
        boundary->setRect(20, 0, 60, 60);
        // The viewport discards these transforms; the layer composes with them.
        if (scenario == 2) { parent->setScale(2); boundary->setPos(10, 0); boundary->setScale(3); boundary->setRot(0.5f); }
        auto child = std::make_shared<HitPaint>();
        child->setRect(5, 5, 10, 10);
        child->enableEvents();
        root->addChild(parent);
        parent->addChild(boundary);
        boundary->addChild(child);
        int presses = 0;
        Vec2 local;
        auto listener = child->mousePressed.listen([&](MouseEventArgs& e) { ++presses; local = e.pos; });
        screen.begin(0, 0, 0, 0);
        auto camera = std::make_shared<CameraContext>(*internal::currentTarget().camera.currentCameraContext);
        camera->pickable = true;
        internal::currentTarget().camera.currentCameraContext = camera;
        root->drawChildren();
        screen.end();
        std::array<unsigned char, 100 * 100 * 4> pixels{};
        check("picking image readback", screen.readPixels(pixels.data()));
        const size_t visible = (6 * 100 + 36) * 4;
        const size_t blank = (6 * 100 + 66) * 4;
        check("clicked pixel shows child, rejected pixel is blank", pixels[visible] == 255 &&
              pixels[visible + 3] == 255 && pixels[blank + 3] == 0);
        window.rootNode = root;
        check(viewport ? "viewport hits visible child at 36,6" : "layer hits composed child at 36,6",
              root->findHitNodeFromScreen(36, 6).node == child);
        check("blank space does not hit child", !root->findHitNodeFromScreen(66, 6).hit());
        MouseEventArgs e;
        e.globalPos = e.pos = Vec2(36, 6);
        e.button = MouseButton::Left;
        e.syncLegacy();
        internal::WindowRequestAccess::dispatchMousePressToTree(fixture, e);
        internal::WindowRequestAccess::dispatchMouseReleaseToTree(fixture, e);
        check(viewport ? "viewport click has child-local coordinates" : "layer click has child-local coordinates",
              presses == 1 && std::abs(local.x - 1) < 0.001f && std::abs(local.y - 1) < 0.001f);
        check("coordinate conversion matches child drawing", child->globalToLocal(Vec3(36, 6, 0)).distance(Vec3(1, 1, 0)) < 0.001f);
        window.rootNode.reset();
    }
}

void orthoGetterChecks(Window& fixture) {
    Fbo screen;
    screen.allocate(1920, 1080);
    auto root = std::make_shared<TreeDriver>();
    auto child = std::make_shared<HitPaint>();
    child->setRect(100, 100, 100, 100);
    root->addChild(child);
    screen.begin(0,0,0,0);
    setupScreenOrtho();
    root->drawChildren();
    screen.end();
    std::vector<unsigned char> pixels(1920 * 1080 * 4);
    check("1080p image readback", screen.readPixels(pixels.data()));
    auto& ctx = internal::WindowRequestAccess::context(fixture);
    ctx.mouseX = 120; ctx.mouseY = 150;
    ctx.pmouseX = 113; ctx.pmouseY = 146;
    const size_t index = (150 * 1920 + 120) * 4;
    std::printf("ortho drawnPixel=(%u,%u,%u,%u) mouse=(%g,%g) localGetter=(%g,%g) legacy=(%g,%g) previous=(%g,%g)\n",
        pixels[index],pixels[index+1],pixels[index+2],pixels[index+3],ctx.mouseX,ctx.mouseY,
        child->getMouseX(),child->getMouseY(),child->globalToLocal(Vec3(120,150,0)).x,child->globalToLocal(Vec3(120,150,0)).y,
        child->getPMouseX(),child->getPMouseY());
    check("visible child returns pixel-local mouse", pixels[index]==255 &&
        std::abs(child->getMouseX()-20)<0.001f && std::abs(child->getMouseY()-50)<0.001f);
    check("visible child previous getters remain pixels",
        std::abs(child->getPMouseX()-13)<0.001f && std::abs(child->getPMouseY()-46)<0.001f);
}

void clippingChecks() {
    Fbo canvas;
    canvas.allocate(32, 32);
    for (bool viewport : {false, true}) for (bool deeper : {false, true}) {
        auto parent = std::make_shared<Node>();
        parent->setPos(3, 4);
        std::shared_ptr<RectNode> boundary = viewport
            ? std::static_pointer_cast<RectNode>(std::make_shared<ViewportNode>())
            : std::static_pointer_cast<RectNode>(std::make_shared<LayerNode>());
        boundary->setRect(5, 4, 16, 16);
        parent->addChild(boundary);
        auto container = std::make_shared<Node>();
        container->setPos(1, 1);
        auto clipped = std::make_shared<RectNode>();
        clipped->setRect(1, 1, 8, 8);
        clipped->setClipping(true);
        if (deeper) { boundary->addChild(container); container->addChild(clipped); }
        else boundary->addChild(clipped);
        auto paint = std::make_shared<Paint>();
        paint->setPos(-2, -2);
        clipped->addChild(paint);
        canvas.begin(0, 0, 0, 0);
        drawNode(parent);
        canvas.end();
        auto pixels = read(canvas);
        expect(pixels, 11, 11, Color(1, 0, 0), viewport
            ? (deeper ? "viewport nested clipping includes interior" : "viewport child clipping includes interior")
            : (deeper ? "layer nested clipping includes interior" : "layer child clipping includes interior"));
        expect(pixels, 8, 8, Color(0, 0, 0, 0), "clip excludes paint before container origin");
        expect(pixels, 19, 19, Color(0, 0, 0, 0), "clip excludes paint beyond container extent");
    }
}

[[maybe_unused]] void checks() {
    setDefaultScreenOrtho();
    Fbo canvas;
    canvas.allocate(32, 32);
    auto layer = std::make_shared<LayerNode>();
    layer->setRect(4, 4, 20, 20);
    auto paint = std::make_shared<Paint>();
    layer->addChild(paint);
    auto overlap = std::make_shared<Paint>();
    overlap->setPos(4, 0);
    layer->addChild(overlap);
    layer->setOpacity(0.5f);
    canvas.begin(0, 0, 0, 0);
    drawNode(layer);
    canvas.end();
    auto pixels = read(canvas);
    expect(pixels, 8, 8, Color(0.5f, 0, 0, 0.5f), "group opacity premultiplies RGB and alpha");
    expect(pixels, 12, 8, Color(0.5f, 0, 0, 0.5f), "overlap fades once as a group");
    expect(pixels, 26, 26, Color(0, 0, 0, 0), "layer composite stays in rect");
    check("owned Fbo allocated", layer->getFbo().getWidth() == 20);
    paint->setVisible(false);
    overlap->setVisible(false);
    canvas.begin(0, 0, 0, 0);
    drawNode(layer);
    canvas.end();
    expect(read(canvas), 8, 8, Color(0, 0, 0, 0), "default clear removes previous frame");
    layer->setSize(24, 24);
    layer->setClearColor(Color(0, 1, 0));
    layer->setOpacity(1);
    canvas.begin(0, 0, 0, 0);
    drawNode(layer);
    canvas.end();
    expect(read(canvas), 8, 8, Color(0, 1, 0), "custom clear color");
    check("Fbo resizes", layer->getFbo().getWidth() == 24);
    layer->setClearColor(Color(1, 0, 0, 0.5f));
    canvas.begin(0, 0, 0, 0);
    drawNode(layer);
    canvas.end();
    expect(read(canvas), 8, 8, Color(0.5f, 0, 0, 0.5f), "half-transparent clear is premultiplied (128,0,0,128)");
    layer->setOpacity(0.5f);
    canvas.begin(0, 0, 0, 0);
    drawNode(layer);
    canvas.end();
    expect(read(canvas), 8, 8, Color(0.25f, 0, 0, 0.25f), "clear respects group opacity");
    layer->setOpacity(1);
    layer->setClearColor(Color(1, 0, 0, 0));
    canvas.begin(0, 0, 0, 0);
    drawNode(layer);
    canvas.end();
    expect(read(canvas), 8, 8, Color(0, 0, 0, 0), "zero-alpha clear contributes no color");
    layer->setClearColor(Color(0, 1, 0));
    canvas.begin(0, 0, 0, 0);
    drawNode(layer);
    canvas.end();
    layer->disableClear();
    layer->setClearColor(Color(0, 0, 1));
    canvas.begin(0, 0, 0, 0);
    drawNode(layer);
    canvas.end();
    expect(read(canvas), 8, 8, Color(0, 1, 0), "disabled clear preserves pixels across Fbo versions");
    layer->enableClear();
    canvas.begin(0, 0, 0, 0);
    drawNode(layer);
    canvas.end();
    expect(read(canvas), 8, 8, Color(0, 0, 1), "clear reenabled");

    auto viewport = std::make_shared<ViewportNode>();
    viewport->setRect(8, 4, 16, 16);
    viewport->setScale(3);
    viewport->setRot(1.0f);
    auto vpPaint = std::make_shared<Paint>();
    viewport->addChild(vpPaint);
    canvas.begin(0, 0, 0, 0);
    drawNode(viewport);
    canvas.end();
    pixels = read(canvas);
    expect(pixels, 9, 5, Color(1, 0, 0), "viewport origin ignores node rotation and scale");
    expect(pixels, 23, 19, Color(1, 0, 0), "viewport extent ignores node rotation and scale");
    expect(pixels, 25, 21, Color(0, 0, 0, 0), "outside viewport transparent");

    canvas.begin(0, 0, 0, 0);
    setColor(0.2f, 0.3f, 0.4f);
    translate(2, 3);
    int skippedWarnings = 0;
    auto warning = getLogger().onLog.listen([&](LogEventArgs& event) {
        if (event.level == LogLevel::Warning && event.message.find("subtree skipped") != std::string::npos) ++skippedWarnings;
    });
    const int draws = paint->draws;
    layer->getFbo().begin(); // Reject recursive activation without drawing children to this target.
    const auto target = &internal::currentTarget();
    drawNode(layer);
    check("failed Fbo activation skips subtree", paint->draws == draws && &internal::currentTarget() == target);
    check("failed activation warns", skippedWarnings == 1);
    layer->getFbo().end();
    canvas.end();

    auto outer = std::make_shared<ViewportNode>();
    outer->setRect(4, 4, 24, 24);
    auto nestedLayer = std::make_shared<LayerNode>();
    nestedLayer->setRect(2, 2, 16, 16);
    nestedLayer->setClearColor(Color(0, 0, 1));
    auto inner = std::make_shared<ViewportNode>();
    inner->setRect(4, 4, 8, 8);
    inner->addChild(std::make_shared<Paint>());
    nestedLayer->addChild(inner);
    outer->addChild(nestedLayer);
    canvas.begin(0, 0, 0, 0);
    drawNode(outer);
    canvas.end();
    pixels = read(canvas);
    expect(pixels, 11, 11, Color(1, 0, 0), "nested viewport inside layer inside viewport");
    expect(pixels, 7, 7, Color(0, 0, 1), "nested layer retains its own clear");
    expect(pixels, 23, 23, Color(0, 0, 0, 0), "nested passes restore destination extent");

    canvas.begin(0, 0, 0, 0);
    {
        auto parentViewport = scopedViewport(Rect(1, 2, 28, 28));
        pushScissor(3, 4, 15, 14);
        const auto cameraBefore = internal::currentTarget().camera.currentCameraContext;
        const auto scissorBefore = internal::currentTarget().currentScissor;
        {
            internal::RenderPassScope pass(Rect(2, 2, 10, 10));
            translate(9, 9);
            setColor(1, 1, 0);
            pushViewport(Rect(0, 0, 5, 5));
            pushScissor(1, 1, 1, 1);
        }
        const auto& restored = internal::currentTarget();
        check("scope restores existing viewport and camera", getViewportSize() == Vec2(28, 28) &&
            restored.camera.currentCameraContext == cameraBefore && restored.viewportStack.size() == 1);
        check("scope restores existing scissor", restored.currentScissor.x == scissorBefore.x &&
            restored.currentScissor.y == scissorBefore.y && restored.currentScissor.w == scissorBefore.w &&
            restored.currentScissor.h == scissorBefore.h && restored.currentScissor.active == scissorBefore.active);
        popScissor();
    }
    canvas.end();

    // Existing ordinary Node rendering remains identical to direct drawing.
    auto root = std::make_shared<Node>();
    root->setPos(3, 4);
    auto legacy = std::make_shared<Paint>();
    legacy->setPos(2, 1);
    root->addChild(legacy);
    canvas.begin(0, 0, 0, 0);
    drawNode(root);
    canvas.end();
    const auto treePixels = read(canvas);
    canvas.begin(0, 0, 0, 0);
    setColor(1, 0, 0);
    drawRect(5, 5, 16, 16);
    canvas.end();
    check("existing scene byte-identical to direct drawing", treePixels == read(canvas));
}
#if defined(TC_LAYER_VIEWPORT_EGL) && defined(SOKOL_GLCORE)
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
        Window fixture;
        internal::WindowRequestAccess::bindForTests(fixture, 111);
        auto& owner = internal::WindowRequestAccess::context(fixture);
        owner.render = &render;
        auto* previous = internal::currentWindowCtx();
        internal::currentWindowCtx() = &owner;
        checks();
        clippingChecks();
        pickingChecks(fixture);
        orthoGetterChecks(fixture);
        sg_commit();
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
#if defined(TC_LAYER_VIEWPORT_EGL) && defined(SOKOL_GLCORE)
    return runSurfaceless();
#else
    std::puts("SKIP: surfaceless EGL unavailable");
    return 0;
#endif
}
