#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include "viewport.glsl.h"
#include <cstdio>
#include <cstring>
#include <limits>
#include <type_traits>
using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("publicViewport: %s: %s\n", label, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}
bool approxEq(float a, float b) { return std::abs(a - b) < 0.001f; }
bool sameMatrix(const Mat4& a, const Mat4& b) { return std::memcmp(a.m, b.m, sizeof(a.m)) == 0; }
static_assert(!std::is_copy_constructible_v<ViewportScope> && !std::is_move_constructible_v<ViewportScope>);
void cpuChecks() {
    Window fixture;
    internal::WindowRequestAccess::bindForTests(fixture, 101);
    auto& window = internal::WindowRequestAccess::context(fixture);
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    auto& target = window.swapchainTarget;
    target.width = window.fbWidth = 600;
    target.height = window.fbHeight = 400;
    const bool previousPixelMode = internal::pixelPerfectMode();
    int warnings = 0;
    auto listener = getLogger().onLog.listen([&](const LogEventArgs& e) {
        if (e.level == LogLevel::Warning && e.message.rfind("[Viewport]", 0) == 0) ++warnings;
    });
    for (float dpi : {1.0f, 1.1f, 1.2f, 1.25f, 1.3f, 1.4f, 1.7f, 2.0f}) for (bool pixel : {false, true}) {
        window.dpiScale = dpi;
        internal::pixelPerfectMode() = pixel;
        const float scale = pixel ? 1.0f : dpi;
        target.viewport = {0, 0, 600, 400, true};
        target.automaticViewport = true;
        target.camera.currentViewMatrix = Mat4::translate(3, 4, 5);
        target.camera.currentProjectionMatrix = Mat4::scale(2, 3, 4);
        const auto saved = target.camera;
        {
            auto viewport = scopedViewport(Rect(40, 30, 200.5f, 100.5f));
            check("viewport sizes truncate logical dimensions", getViewportWidth() == 200 && getViewportHeight() == 100 && getViewportSize() == Vec2(200, 100));
            check("one DPI conversion", approxEq(target.viewport.x, 40 * scale) && approxEq(target.viewport.w, 200.5f * scale));
            const auto camera = target.camera.currentCameraContext;
            check("camera retains fractional extent and origin", camera && approxEq(camera->viewW, 200.5f) && approxEq(camera->viewX, 40));
            const auto ray = camera->screenPointToRay(60, 50).intersectZPlane();
            check("picking subtracts viewport origin", ray.hit && approxEq(ray.point.x, 20) && approxEq(ray.point.y, 20));
            check("outside picking rejects all four edges", !camera->containsScreenPoint(39, 50) && !camera->containsScreenPoint(50, 29) && !camera->containsScreenPoint(240.5f, 50) && !camera->containsScreenPoint(50, 130.5f));
            auto node = std::make_shared<RectNode>();
            node->setSize(400, 400);
            node->enableEvents();
            node->setCameraContext(camera);
            check("node picking accepts local geometry and rejects outside viewport", node->findHitNodeFromScreen(60, 50).hit() && !node->findHitNodeFromScreen(250, 50).hit());
            const auto screen = camera->worldToScreen(Vec3(20, 20, 0));
            check("context projection includes origin", approxEq(screen.x, 60) && approxEq(screen.y, 50));
            {
                auto nested = scopedViewport(Rect(10, 5, 40, 20));
                check("nested origins accumulate", approxEq(target.viewport.x, 50 * scale) && approxEq(target.viewport.y, 35 * scale) && getViewportSize() == Vec2(40, 20));
            }
            {
                auto exact = scopedViewport(Rect(1, 2, 15, 13));
                check("fractional DPI cannot shrink integer logical extents", getViewportSize() == Vec2(15, 13) && internal::targetLogicalSize() == Vec2(15, 13));
                internal::updateScreenCameraWithSize(0, 10, 10);
                const auto custom = target.camera.currentCameraContext;
                const auto centerRay = custom->screenPointToRay(custom->viewX + 7.5f, custom->viewY + 6.5f).intersectZPlane();
                check("custom projection still picks across the actual viewport extent", custom->viewW == 15 && custom->viewH == 13 && custom->containsScreenPoint(custom->viewX + 14, custom->viewY + 12) && centerRay.hit && approxEq(centerRay.point.x, 5) && approxEq(centerRay.point.y, 5));
                const auto projected = worldToScreen(Vec3(5, 5, 0));
                const auto unprojected = screenToWorld(Vec2(7.5f, 6.5f));
                check("screen conversions use viewport coordinates with a custom projection", approxEq(projected.x, 7.5f) && approxEq(projected.y, 6.5f) && approxEq(unprojected.x, 5) && approxEq(unprojected.y, 5));
            }
            check("nested scope restores exact camera pointer", target.camera.currentCameraContext == camera);
            const auto before = target.viewport;
            const int count = warnings;
            for (const auto& invalid : {Rect(0, 0, 0, 20), Rect(0, 0, -1, 20), Rect(0, 0, 20, 0),
                    Rect(0, 0, std::numeric_limits<float>::infinity(), 20), Rect(std::numeric_limits<float>::quiet_NaN(), 0, 20, 20)}) {
                auto rejected = scopedViewport(invalid);
            }
            check("invalid scopes warn each time and leave outer push intact", warnings == count + 5 && target.viewportStack.size() == 1 && target.viewport.w == before.w);
        }
        check("scope restores viewport camera and automatic provenance", target.viewport.w == 600 && target.automaticViewport && sameMatrix(target.camera.currentViewMatrix, saved.currentViewMatrix) && sameMatrix(target.camera.currentProjectionMatrix, saved.currentProjectionMatrix));
    }
    window.dpiScale = 1.25f;
    internal::pixelPerfectMode() = false;
    const int setWarnings = warnings;
    setViewport(Rect(10, 20, 200, 100));
    setViewport(Rect(100, 10, 60, 50));
    check("consecutive absolute sets without push do not nest", target.viewportLogicalOrigin == Vec2(100, 10) && getViewportSize() == Vec2(60, 50) && target.viewportStack.empty());
    setViewportNormalized(Rect(0, 0, 0.5f, 1));
    check("set without push uses full logical target", getViewportSize() == Vec2(240, 320) && target.viewportStack.empty());
    setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
    check("consecutive normalized sets do not nest", target.viewport.x == 300 && target.viewport.w == 300 && target.camera.currentCameraContext->viewX == 240);
    setupScreenOrtho();
    check("screen setup preserves set without push", target.viewport.x == 300 && getViewportWidth() == 240);
    const auto beforePush = target.camera.currentCameraContext;
    pushViewport();
    check("no argument push only saves", target.viewport.x == 300 && target.camera.currentCameraContext == beforePush);
    setViewport(Rect(10, 20, 80, 60));
    setViewport(Rect(20, 10, 70, 50));
    check("sets after push use saved origin", target.viewportLogicalOrigin == Vec2(260, 10) && getViewportSize() == Vec2(70, 50));
    pushViewport(Rect(5, 6, 30, 20));
    setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
    check("set after nested push uses saved parent", target.viewportLogicalOrigin == Vec2(295, 10) && internal::targetLogicalSize() == Vec2(35, 50));
    resetViewport();
    check("reset uses last push base with default camera", target.viewportLogicalOrigin == Vec2(260, 10) && getViewportSize() == Vec2(70, 50) && target.camera.currentCameraContext->viewW == 70);
    popViewport();
    popViewport();
    check("pop restores prior set", target.camera.currentCameraContext == beforePush && target.viewport.x == 300);
    resetViewport();
    check("reset without push uses full target", target.viewport.x == 0 && target.viewport.w == 600 && getViewportSize() == Vec2(480, 320));
    {
        auto saved = scopedViewport();
        setViewport(Rect(10, 20, 80, 60));
        {
            auto normalized = scopedViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
            check("normalized scope nests in current viewport", target.viewportLogicalOrigin == Vec2(50, 20) && getViewportSize() == Vec2(40, 60));
        }
        check("normalized scope restores set", target.viewportLogicalOrigin == Vec2(10, 20) && getViewportWidth() == 80);
        pushViewportNormalized(Rect(0, 0.5f, 1, 0.5f));
        check("normalized push uses current viewport", target.viewportLogicalOrigin == Vec2(10, 50) && getViewportSize() == Vec2(80, 30));
        popViewport();
    }
    check("no argument scope restores full target", target.viewport.w == 600 && target.viewportStack.empty());
    const auto invalidCamera = target.camera.currentCameraContext;
    for (auto invalid : {Rect(0, 0, 0, 1), Rect(0, 0, -1, 1), Rect(0, 0, 1, std::numeric_limits<float>::infinity()), Rect(std::numeric_limits<float>::quiet_NaN(), 0, 1, 1)}) {
        setViewport(invalid);
        setViewportNormalized(invalid);
        pushViewportNormalized(invalid);
    }
    check("invalid sets and normalized pushes change nothing", target.camera.currentCameraContext == invalidCamera && target.viewportStack.empty() && warnings == setWarnings + 12);
    target.explicitViewport = false;
    auto parentContext = std::make_shared<CameraContext>();
    target.camera.currentCameraContext = parentContext;
    target.cameraStack.push_back({target.camera, target.selectedPipeline, &target});
    target.currentScissor = {1, 2, 3, 4, true};
    target.scissorStack.push_back({});
    {
        auto viewport = scopedViewport(Rect(20, 30, 100, 80));
        check("viewport starts independent camera and scissor stacks", target.cameraStack.empty() && target.scissorStack.empty());
        pushViewport(Rect(1, 2, 20, 10));
    }
    check("scope unwinds leaked child push and restores parent camera/clipping scopes", target.viewportStack.empty() && target.camera.currentCameraContext == parentContext && target.cameraStack.size() == 1 && target.scissorStack.size() == 1 && target.currentScissor.x == 1);
    target.cameraStack.clear();
    target.scissorStack.clear();
    target.currentScissor = {};
    const int emptyBefore = warnings;
    popViewport();
    popViewport();
    check("empty pops repeatedly warn without changing viewport", warnings == emptyBefore + 2 && target.viewport.w == 600);
    {
        auto stale = scopedViewport(Rect(0, 0, 50, 50));
        target.discardViewports();
        pushViewport(Rect(1, 2, 30, 40));
    }
    check("stale guard cannot pop a later push", target.viewportStack.size() == 1 && getViewportWidth() == 30);
    target.discardViewports();
    check("leaks discarded and parent restored", target.viewportStack.empty() && target.viewport.w == 600);
    internal::currentWindowCtx() = nullptr;
    auto& process = internal::currentWindowContext();
    auto* processTarget = process.currentTarget;
    internal::RenderTarget offscreen;
    offscreen.isFbo = true;
    offscreen.width = 80;
    offscreen.height = 40;
    process.currentTarget = &offscreen;
    {
        auto viewport = scopedViewport(Rect(5, 6, 20, 10));
        check("process-context offscreen viewport", getViewportSize() == Vec2(20, 10));
    }
    setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
    check("Fbo normalized set uses attachment pixels", getViewportSize() == Vec2(40, 40) && offscreen.viewport.x == 40);
    {
        auto viewport = scopedViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
        check("Fbo normalized scope uses current attachment viewport", getViewportSize() == Vec2(20, 40) && offscreen.viewport.x == 60);
        resetViewport();
        check("Fbo reset inside scope uses saved viewport", getViewportSize() == Vec2(40, 40) && offscreen.viewport.x == 40);
    }
    pushViewportNormalized(Rect(0, 0.5f, 1, 0.5f));
    check("Fbo normalized push uses current attachment viewport", getViewportSize() == Vec2(40, 20) && offscreen.viewport.y == 20);
    popViewport();
    setViewportNormalized(Rect(0, 0, 0.5f, 1));
    check("Fbo consecutive sets do not nest", offscreen.viewport.x == 0 && offscreen.viewport.w == 40);
    resetViewport();
    check("Fbo reset uses full attachment", getViewportSize() == Vec2(80, 40));
    offscreen.explicitViewport = false;
    check("process-context guard restores its viewport", offscreen.viewportStack.empty() && getViewportSize() == Vec2(80, 40));
    {
        auto stale = scopedViewport(Rect(0, 0, 10, 10));
        ++offscreen.activation;
        pushViewport(Rect(1, 1, 5, 5));
    }
    check("guard cannot close another target activation", offscreen.viewportStack.size() == 2);
    offscreen.discardViewports();
    process.currentTarget = processTarget;
    internal::pixelPerfectMode() = previousPixelMode;
    internal::currentWindowCtx() = previous;
    internal::shutdownRuntime();
}

Pixels read(Fbo& fbo) {
    Pixels pixels;
    pixels.allocate(fbo.getWidth(), fbo.getHeight(), 4);
    check("readback", fbo.readPixels(pixels.getData()));
    return pixels;
}
void expect(const Pixels& pixels, int x, int y, Color color, const char* label) {
    const auto actual = pixels.getColor(x, y);
    check(label, std::abs(actual.r-color.r) < 0.03f && std::abs(actual.g-color.g) < 0.03f && std::abs(actual.b-color.b) < 0.03f);
}
void mixedPipelines() {
    Fbo output;
    output.allocate(160, 80);
    Shader shader;
    check("user shader loads", shader.load(viewport_mesh_shader_desc));
    Mesh triangle, points;
    triangle.setMode(PrimitiveMode::Triangles);
    triangle.addVertex(30, 30, 0).addVertex(50, 30, 0).addVertex(40, 55, 0);
    for (int i = 0; i < 3; ++i) triangle.addNormal(0, 0, 1);
    Material material;
    material.setBaseColor(0, 0, 0).setEmissive(0, 0, 1).setEmissiveStrength(1);
    points.setMode(PrimitiveMode::Points);
    points.addVertex(40, 40, 0).addColor(Color(1, 0, 0));
    output.begin(0, 0, 0);
    for (int side = 0; side < 2; ++side) {
        auto viewport = scopedViewport(Rect(side * 80, 0, 80, 80));
        disableDepthTest();
        setColor(1, 0, 0);
        drawRect(0, 0, 80, 80);
        const ShaderVertex vertices[] = {
            {-1, -1, 0, 0, 0, 0, 1, 0, 1}, {1, -1, 0, 0, 0, 0, 1, 0, 1},
            {-1, 1, 0, 0, 0, 0, 1, 0, 1}, {1, 1, 0, 0, 0, 0, 1, 0, 1}};
        shader.begin();
        shader.submitVertices(vertices, 4, PrimitiveType::TriangleStrip);
        shader.end();
        setColor(1, 1, 1);
        setMaterial(material);
        triangle.draw();
        clearMaterial();
        setPointStyle(PointStyle::Square);
        setPointSize(8);
        points.draw();
        internal::currentTarget().flushLayers();
        setColor(1, 1, 1);
        drawRect(40, 40, 2, 2);
    }
    output.end();
    const auto pixels = read(output);
    for (int side : {0, 80}) {
        expect(pixels, side + 10, 10, Color(0, 1, 0), "user Shader follows sgl in viewport");
        const auto pbr = pixels.getColor(side + 40, 32);
        check("PBR follows user Shader in viewport", pbr.b > 0.5f && pbr.r < 0.1f && pbr.g < 0.1f);
        expect(pixels, side + 38, 40, Color(1, 0, 0), "points follow PBR in viewport");
        expect(pixels, side + 40, 40, Color(1, 1, 1), "sgl follows points across flush");
    }
}
class ViewportApp : public App {
public:
    bool done = false;
    bool captured = false;
    EventListener after, warningListener;
    int viewportWarnings = 0, warningsAtFrameEnd = 0;
    void setup() override {
        warningListener = getLogger().onLog.listen([this](const LogEventArgs& e) {
            if (e.level == LogLevel::Warning && e.message.rfind("[Viewport]", 0) == 0) ++viewportWarnings;
        });
        after = events().afterFrame.listen([this] {
            if (captured || !done) return;
            captured = true;
            Pixels pixels;
            check("window viewport readback", grabScreen(pixels));
            if (pixels.isAllocated()) {
                expect(pixels, pixels.getWidth() / 4, pixels.getHeight() / 2, Color(1, 0, 0), "left window viewport under DPI/pixelPerfect");
                expect(pixels, pixels.getWidth() * 3 / 4, pixels.getHeight() / 2, Color(0, 1, 0), "right window viewport under DPI/pixelPerfect");
            }
        });
    }
    void draw() override {
        if (done) {
            check("frame start clears set without push", internal::currentTarget().viewportStack.empty() && getViewportWidth() == int(getWidth()));
            check("set expires at frame boundary without warning", viewportWarnings == warningsAtFrameEnd);
            check("window captured", captured);
            exitApp(failures ? 1 : 0);
            return;
        }
        done = true;
        setDefaultScreenOrtho();
        Fbo fbo, child;
        fbo.allocate(200, 100);
        child.allocate(16, 12);
        fbo.begin(0, 0, 0);
        setupScreenOrtho();
        auto originalCamera = internal::currentTarget().camera.currentCameraContext;
        for (int side = 0; side < 2; ++side) {
            auto viewport = scopedViewport(Rect(side * 100, 0, 100, 100));
            EasyCam camera;
            camera.begin();
            check("EasyCam aspect fits half", approxEq(std::abs(getProjectionMatrix().m[0]), std::abs(getProjectionMatrix().m[5])));
            camera.end();
            setColor(side == 0 ? Color(1, 0, 0) : Color(0, 1, 0));
            drawRect(0, 0, 100, 100);
            {
                auto nested = scopedViewport(Rect(10, 10, 30, 30));
                setupScreenOrtho();
                check("explicit setup preserves viewport", getViewportWidth() == 30 && internal::currentTarget().viewport.x == side * 100 + 10);
                pushScissor(5, 5, 10, 10);
                setColor(0, 0, 1);
                drawRect(0, 0, 30, 30);
                popScissor();
                auto parentContext = internal::currentTarget().camera.currentCameraContext;
                child.begin(1, 1, 0);
                check("child uses full attachment", getViewportSize() == Vec2(16, 12));
                pushViewport(Rect(0, 0, 8, 8)); // deliberate end leak
                child.end();
                check("child restores parent viewport and camera", getViewportWidth() == 30 && internal::currentTarget().camera.currentCameraContext == parentContext);
                internal::currentTarget().flushLayers();
                setColor(1, 1, 1);
                drawRect(20, 20, 5, 5);
            }
        }
        check("full viewport restores exact camera", internal::currentTarget().camera.currentCameraContext == originalCamera);
        fbo.end();
        const auto pixels = read(fbo);
        expect(pixels, 5, 5, Color(1, 0, 0), "left viewport local origin");
        expect(pixels, 105, 5, Color(0, 1, 0), "right viewport local origin");
        for (int side : {0, 100}) {
            expect(pixels, side + 16, 16, Color(0, 0, 1), "nested local scissor");
            expect(pixels, side + 32, 32, Color(1, 1, 1), "written order across flush and Fbo");
        }
        const int warningsBeforeSet = viewportWarnings;
        child.begin(0, 0, 0);
        setViewportNormalized(Rect(0, 0, 0.5f, 1));
        setColor(1, 0, 0);
        drawRect(0, 0, getViewportWidth(), getViewportHeight());
        setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
        setColor(0, 1, 0);
        drawRect(0, 0, getViewportWidth(), getViewportHeight());
        child.end();
        check("set expires at Fbo end without warning", viewportWarnings == warningsBeforeSet);
        const auto setPixels = read(child);
        expect(setPixels, 2, 4, Color(1, 0, 0), "Fbo consecutive normalized set left pixels");
        expect(setPixels, 12, 4, Color(0, 1, 0), "Fbo consecutive normalized set right pixels");
        child.begin();
        check("Fbo end clears set without push", getViewportSize() == Vec2(16, 12) && !internal::currentTarget().explicitViewport);
        child.end();
        mixedPipelines();
        clear(0, 0, 0);
        setupScreenOrtho();
        for (int side = 0; side < 2; ++side) {
            setViewportNormalized(Rect(side * 0.5f, 0, 0.5f, 1));
            EasyCam camera;
            camera.begin();
            camera.setControlArea(Rect(0, 0, getViewportWidth(), getViewportHeight()));
            const auto context = internal::currentTarget().camera.currentCameraContext;
            const auto orientation = camera.getOrientation();
            camera.mousePressed(int(context->viewX - 10), 20, 0);
            camera.mouseDragged(int(context->viewX + 20), 20, 0);
            camera.mouseReleased(int(context->viewX + 20), 20, 0);
            check("outside press does not orbit", camera.getOrientation().w == orientation.w);
            camera.mousePressed(int(context->viewX + 10), 20, 0);
            camera.mouseDragged(int(context->viewX + 30), 20, 0);
            camera.mouseReleased(int(context->viewX + 30), 20, 0);
            check("inside press uses viewport-local control area", camera.getOrientation().w != orientation.w);
            check("window camera aspect", approxEq(std::abs(getProjectionMatrix().m[5] / getProjectionMatrix().m[0]), float(getViewportWidth()) / getViewportHeight()));
            camera.end();
            setColor(side == 0 ? Color(1, 0, 0) : Color(0, 1, 0));
            drawRect(0, 0, getViewportWidth(), getViewportHeight());
        }
        warningsAtFrameEnd = viewportWarnings;
        // The final set intentionally survives draw(), then expires silently at frame start.
    }
};
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
    cpuChecks();
    if (argc <= 1 || std::strcmp(argv[1], "--gpu-check") != 0) return failures ? 1 : 0;
    WindowSettings settings;
    settings.setSize(400, 200);
    settings.setHighDpi(true);
    for (int i = 2; i < argc; ++i) if (std::strcmp(argv[i], "--pixel-perfect") == 0) settings.pixelPerfect = true;
    return tcCoreTest::runDisplayTest<ViewportApp>(settings, failures);
}
