#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cstdio>
using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool passed) {
    std::printf("%s: %s\n", passed ? "PASS" : "FAIL", label);
    if (!passed) ++failures;
}
bool approxEq(Vec2 a, Vec3 b) {
    return std::abs(a.x - b.x) < 0.003f && std::abs(a.y - b.y) < 0.003f;
}
struct Probe : RectNode {
    Probe() { enableEvents(); setSize(400, 400); }
    bool consume = true;
    Vec2 press, release, move, drag, delta, scroll;
    bool onMousePress(const MouseEventArgs& e) override { press = e.pos; return consume; }
    bool onMouseRelease(const MouseEventArgs& e) override { release = e.pos; return consume; }
    bool onMouseMove(const MouseMoveEventArgs& e) override { move = e.pos; delta = e.delta; return consume; }
    bool onMouseDrag(const MouseDragEventArgs& e) override { drag = e.pos; delta = e.delta; return consume; }
    bool onMouseScroll(const ScrollEventArgs& e) override { scroll = e.pos; return consume; }
};
template<class Base>
struct Canvas : Base {
    bool onMousePress(const MouseEventArgs&) override { return false; }
    bool onMouseScroll(const ScrollEventArgs&) override { return false; }
};
class Driver {
public:
    Driver() {
        prev_ = tc::internal::currentWindowCtx();
        tc::internal::currentWindowCtx() = &trussc::internal::WindowRequestAccess::context(win_);   // grab state lands here
    }
    ~Driver() {
        trussc::internal::WindowRequestAccess::context(win_).rootNode.reset();
        tc::internal::currentWindowCtx() = prev_;
    }
    Window& window() { return win_; }
    void setRoot(const Node::Ptr& root) { trussc::internal::WindowRequestAccess::context(win_).rootNode = root; }
    tc::internal::WindowContext& ctx() { return trussc::internal::WindowRequestAccess::context(win_); }

    void press(float x, float y, int button = 0) {
        MouseEventArgs e;
        e.globalPos = Vec2(x, y); e.pos = e.globalPos; e.button = static_cast<MouseButton>(button);
        e.syncLegacy();
        trussc::internal::WindowRequestAccess::dispatchMousePressToTree(win_, e);
    }
    void release(float x, float y, int button = 0) {
        MouseEventArgs e;
        e.globalPos = Vec2(x, y); e.pos = e.globalPos; e.button = static_cast<MouseButton>(button);
        e.syncLegacy();
        trussc::internal::WindowRequestAccess::dispatchMouseReleaseToTree(win_, e);
    }
    void move(float x, float y) {
        internal::MouseEventRaw e;
        e.globalPos = Vec2(x, y); e.pos = e.globalPos;
        e.globalDelta = Vec2(7, 4); e.delta = e.globalDelta;
        trussc::internal::WindowRequestAccess::dispatchMouseMoveToTree(win_, e);
    }
private:
    Window win_;
    tc::internal::WindowContext* prev_ = nullptr;
};

} // namespace
TC_CORE_TEST_MAIN() {
    Driver driver;
    auto ownerApp = internal::makeConstructedAppAt<App>(&driver.ctx());
    internal::AppOwnerScope owner(internal::appOwner(*ownerApp));
    for (int scenario = 0; scenario < 8; ++scenario) {
        auto root = std::make_shared<Node>();
        auto parent = std::make_shared<Probe>();
        auto child = std::make_shared<Probe>();
        parent->setPos(40, 30, scenario ? -120 : 0);
        child->setPos(20, 25, scenario ? -30 : 0);
        root->addChild(parent);
        parent->addChild(child);
        if (scenario == 2 || scenario >= 4) parent->setEuler(0.35f, 0.2f, 0.1f);
        std::shared_ptr<CameraContext> camera;
        if (scenario >= 3) {
            camera = std::make_shared<CameraContext>();
            camera->viewW = 800; camera->viewH = 600;
            camera->view = Mat4::lookAt(Vec3(400, 300, 700), Vec3(400, 300, 0), Vec3(0, 1, 0));
            // Keep the near clip away from zero to limit float unprojection error.
            camera->projection = Mat4::perspective(1.0f, 800.0f / 600, 50, 3000);
            root->setCameraContext(camera); // children inherit the screen / camera scope
        }
        if (scenario == 5) {
            auto ownCamera = std::make_shared<CameraContext>(*camera);
            ownCamera->view = Mat4::lookAt(Vec3(200, 100, 600), Vec3(100, 100, 0), Vec3(0, 1, 0));
            child->setCameraContext(ownCamera);
            camera = ownCamera;
        }
        if (scenario >= 6) {
            std::shared_ptr<RectNode> canvas = scenario == 6
                ? std::static_pointer_cast<RectNode>(std::make_shared<Canvas<LayerNode>>())
                : std::static_pointer_cast<RectNode>(std::make_shared<Canvas<ViewportNode>>());
            canvas->setSize(400, 400);
            canvas->setPos(10, 15, -20);
            canvas->setEuler(0.15f, 0.1f, 0);
            parent->addChild(canvas);
            canvas->addChild(child);
            auto offscreen = std::make_shared<CameraContext>();
            offscreen->pickable = false;
            child->setCameraContext(offscreen); // ignored inside the composed image
        }
        driver.setRoot(root);
        Vec3 desired(60, 70, 0);
        Vec3 world = child->localToGlobal(desired);
        Vec3 screen = camera ? camera->worldToScreen(world) : world;
        auto hit = root->findHitNodeFromScreen(screen.x, screen.y);
        std::printf("scenario %d\n", scenario);
        std::printf("hit child=%d point=(%.6f, %.6f, %.6f) error=%.6f\n",
                    hit.node == child, hit.localPoint.x, hit.localPoint.y, hit.localPoint.z,
                    hit.localPoint.distance(desired));
        check("picking selects child at projected local point", hit.node == child && hit.localPoint.distance(desired) < 0.003f);
        driver.press(screen.x, screen.y);
        check("press matches hit point", approxEq(child->press, hit.localPoint));
        auto& ctx = driver.ctx();
        ctx.mouseX = screen.x; ctx.mouseY = screen.y;
        ctx.pmouseX = screen.x - 7; ctx.pmouseY = screen.y - 4;
        Ray previousRay = camera ? camera->screenPointToRay(ctx.pmouseX, ctx.pmouseY)
                                 : Ray::fromScreenPoint2D(ctx.pmouseX, ctx.pmouseY);
        Vec3 previous = previousRay.transformed(child->getGlobalMatrixInverse()).intersectZPlane().point;
        check("current accessors match hit point", approxEq(Vec2(child->getMouseX(), child->getMouseY()), hit.localPoint));
        check("previous accessors intersect previous ray", approxEq(Vec2(child->getPMouseX(), child->getPMouseY()), previous));
        driver.move(screen.x, screen.y);
        check("move and drag match hit point", approxEq(child->move, hit.localPoint) && approxEq(child->drag, hit.localPoint));
        check("delta is difference of plane intersections", approxEq(child->delta, hit.localPoint - previous));
        // Project a known point outside the receiver instead of deriving the
        // oracle from the legacy float inverse (unstable near a tilted horizon).
        const Vec3 outside(450, 420, 0);
        const Vec3 outsideWorld = child->localToGlobal(outside);
        const Vec3 outsideScreen = camera ? camera->worldToScreen(outsideWorld) : outsideWorld;
        driver.move(outsideScreen.x, outsideScreen.y);
        check("grabbed drag outside bounds uses receiver plane", approxEq(child->drag, outside));
        driver.release(outsideScreen.x, outsideScreen.y);
        check("grabbed release outside bounds uses receiver plane", approxEq(child->release, outside));
        child->consume = false;
        driver.press(screen.x, screen.y);
        auto parentCamera = root->getCameraContext();
        Ray parentRay = parentCamera ? parentCamera->screenPointToRay(screen.x, screen.y)
                                     : Ray::fromScreenPoint2D(screen.x, screen.y);
        Vec3 parentPoint = parentRay.transformed(parent->getGlobalMatrixInverse()).intersectZPlane().point;
        check("bubbled press uses ancestor's own plane and camera", approxEq(parent->press, parentPoint));
        driver.release(screen.x, screen.y);
        ScrollEventArgs scroll;
        scroll.pos = scroll.globalPos = Vec2(screen.x, screen.y);
        internal::WindowRequestAccess::dispatchMouseScrollToTree(driver.window(), scroll);
        check("scroll localizes per receiver", approxEq(child->scroll, hit.localPoint) && approxEq(parent->scroll, parentPoint));
    }
    // Use the real screen-camera registration path, including its ortho depth.
    for (auto size : {Vec2(800, 600), Vec2(1920, 1080), Vec2(3840, 2160)}) {
        internal::updateScreenCameraWithSize(0, size.x, size.y);
        auto root = std::make_shared<Node>();
        root->setCameraContext(driver.ctx().currentTarget->camera.currentCameraContext);
        auto child = std::make_shared<Probe>();
        child->setPos(100, 100);
        root->addChild(child);
        driver.setRoot(root);
        driver.ctx().mouseX = 120; driver.ctx().mouseY = 150;
        driver.ctx().pmouseX = 110; driver.ctx().pmouseY = 130;
        check("screen ortho root getters remain pixels", approxEq(Vec2(root->getMouseX(), root->getMouseY()), Vec3(120, 150, 0)));
        check("screen ortho child getters remain pixels", approxEq(Vec2(child->getMouseX(), child->getMouseY()), Vec3(20, 50, 0)));
        check("screen ortho previous getters remain pixels", approxEq(Vec2(child->getPMouseX(), child->getPMouseY()), Vec3(10, 30, 0)));
        auto hit = root->findHitNodeFromScreen(120, 150);
        check("screen ortho picking remains pixels", hit.node == child && approxEq(Vec2(20, 50), hit.localPoint));
        driver.press(120, 150);
        check("screen ortho press remains pixels", approxEq(child->press, Vec3(20, 50, 0)));
        driver.release(120, 150);
    }
    for (float scale : {1.0f, 0.0001f}) {
        auto root = std::make_shared<Node>();
        auto parent = std::make_shared<Node>();
        auto child = std::make_shared<Probe>();
        parent->setScale(scale);
        root->addChild(parent); parent->addChild(child);
        driver.setRoot(root);
        const float x = 60 * scale, y = 70 * scale;
        auto hit = root->findHitNodeFromScreen(x, y);
        check("small scale picking selects child", hit.node == child && approxEq(Vec2(60, 70), hit.localPoint));
        driver.press(x, y);
        check("small scale press agrees with picking", approxEq(child->press, Vec3(60, 70, 0)));
        driver.ctx().mouseX = x; driver.ctx().mouseY = y;
        driver.ctx().pmouseX = 50 * scale; driver.ctx().pmouseY = 55 * scale;
        check("small scale current getters agree with picking", approxEq(Vec2(child->getMouseX(), child->getMouseY()), Vec3(60, 70, 0)));
        check("small scale previous getters use checked inverse", approxEq(Vec2(child->getPMouseX(), child->getPMouseY()), Vec3(50, 55, 0)));
        driver.release(x, y);
    }
    // A parallel ray has no plane point; preserve the former inverse-model value.
    auto parallel = std::make_shared<Probe>();
    parallel->setEuler(TAU / 4, 0, 0);
    driver.setRoot(parallel);
    driver.ctx().mouseX = 12; driver.ctx().mouseY = 13;
    check("parallel ray retains legacy fallback", approxEq(Vec2(parallel->getMouseX(), parallel->getMouseY()),
          parallel->globalToLocal(Vec3(12, 13, 0))));
    return failures ? 1 : 0;
}
