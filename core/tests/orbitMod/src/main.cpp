#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcInjectedWindowTest.h"
#include <limits>
using namespace tc;
namespace {
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("%s orbitMod: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
    std::fflush(stdout);
}
bool approxEq(float a, float b) { return std::abs(a - b) < 0.001f; }
bool same(Vec3 a, Vec3 b) { return (a - b).length() < 0.001f; }
struct AttachmentProbe : OrbitMod {
    using OrbitMod::canAttachTo;
    using OrbitMod::isExclusive;
};
void runNativeChecks() {
    auto* previous = internal::currentWindowCtx();
    {
        Window injectedFixture;
        tcCoreTest::InjectedWindow native(injectedFixture, 1887);
        internal::currentWindowCtx() = &internal::WindowRequestAccess::context(injectedFixture);
        CameraNode injectedCamera;
        const auto scrollListeners = injectedFixture.events().mouseScrolled.listenerCount();
        auto* injectedOrbit = injectedCamera.addMod<OrbitMod>(); injectedOrbit->enableMouseInput();
        check("native input listener installed", injectedFixture.events().mouseScrolled.listenerCount() == scrollListeners + 1);
        check("native positioning accepted", injectedFixture.injectInput(InputEvent::mouseMoved({150, 200})));
        check("native finite scroll accepted", injectedFixture.injectInput(InputEvent::mouseScrolled({0, -std::numeric_limits<float>::max()})));
        check("native out-of-range scroll preserves pose", injectedOrbit->getDistance() == 400 && same(injectedCamera.getPos(), Vec3(0, 0, 400)));
        { auto pass = injectedCamera.scopedView(); check("native out-of-range scroll preserves rendering", pass.active()); }
        check("native ordinary scroll accepted", injectedFixture.injectInput(InputEvent::mouseScrolled({0, 1})));
        check("native ordinary scroll changes distance", injectedOrbit->getDistance() == 390);
    }
    internal::currentWindowCtx() = previous;
}
void runParityChecks() {
    Window fixture;
    internal::WindowRequestAccess::bindForTests(fixture, 1888);
    auto& window = internal::WindowRequestAccess::context(fixture);
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    window.fbWidth = window.swapchainTarget.width = 600;
    window.fbHeight = window.swapchainTarget.height = 400;
    window.dpiScale = 1;
    struct Pose { Vec3 eye, target; Quaternion orientation; float distance; };
    for (auto modifier : {EasyCam::Modifier::None, EasyCam::Modifier::Shift,
            EasyCam::Modifier::Ctrl, EasyCam::Modifier::Alt, EasyCam::Modifier::Super}) {
        for (bool custom : {false, true}) {
            auto camera = std::make_shared<CameraNode>();
            auto* orbit = camera->addMod<OrbitMod>();
            EasyCam easy;
            const auto orbitButton = custom ? MouseButton::Right : MouseButton::Left;
            const auto panButton = custom ? MouseButton::Left : MouseButton::Middle;
            auto configure = [&](auto& controller) {
                controller.setDragModifier(modifier);
                controller.setOrbitMouseButton(orbitButton);
                controller.setPanMouseButton(panButton);
                if (custom) {
                    controller.setSensitivity(0.7f);
                    controller.setPanSensitivity(1.3f);
                    controller.setZoomSensitivity(7);
                }
            };
            configure(*orbit); configure(easy);
            std::vector<Pose> expected;
            auto replay = [&](auto sample) {
                auto mouse = [&](auto& stream, auto e, MouseButton button, float x, float y, bool held) {
                    // Both event types have the same button, position and modifier fields.
                    auto fill = [&](auto& e) {
                        e.button = button; e.pos = {x, y};
                        e.shift = held && modifier == EasyCam::Modifier::Shift;
                        e.ctrl = held && modifier == EasyCam::Modifier::Ctrl;
                        e.alt = held && modifier == EasyCam::Modifier::Alt;
                        e.super = held && modifier == EasyCam::Modifier::Super;
                        stream.notify(e);
                    };
                    fill(e); sample();
                };
                // Include edge starts, retained motion outside the viewport and modifier release.
                for (auto button : {orbitButton, panButton, MouseButton::Right}) {
                    mouse(events().mousePressed, MouseEventArgs{}, button, 5, 100, false);
                    mouse(events().mouseDragged, MouseDragEventArgs{}, button, 25, 110, false);
                    mouse(events().mouseReleased, MouseEventArgs{}, button, 25, 110, false);
                    mouse(events().mousePressed, MouseEventArgs{}, button, 100, 100, true);
                    mouse(events().mouseDragged, MouseDragEventArgs{}, button, 120, 125, false);
                    mouse(events().mouseDragged, MouseDragEventArgs{}, button, 700, 450, false);
                    mouse(events().mouseReleased, MouseEventArgs{}, button, 700, 450, false);
                }
                for (bool held : {false, true}) {
                    ScrollEventArgs e; e.pos = {150, 200}; e.scroll = {0, 2};
                    e.shift = held && modifier == EasyCam::Modifier::Shift;
                    e.ctrl = held && modifier == EasyCam::Modifier::Ctrl;
                    e.alt = held && modifier == EasyCam::Modifier::Alt;
                    e.super = held && modifier == EasyCam::Modifier::Super;
                    events().mouseScrolled.notify(e); sample();
                }
            };
            easy.enableMouseInput();
            replay([&] { expected.push_back({easy.getPos(), easy.getTarget(), easy.getOrientation(), easy.getDistance()}); });
            easy.disableMouseInput();
            orbit->enableMouseInput();
            size_t index = 0;
            bool equal = true;
            replay([&] {
                const auto& pose = expected[index++];
                equal &= same(camera->getPos(), pose.eye) && same(orbit->getTarget(), pose.target) &&
                    approxEq(orbit->getDistance(), pose.distance) &&
                    same(camera->getQuaternion().rotate(Vec3(1, 0, 0)), pose.orientation.rotate(Vec3(1, 0, 0))) &&
                    same(camera->getQuaternion().rotate(Vec3(0, 1, 0)), pose.orientation.rotate(Vec3(0, 1, 0)));
            });
            check(custom ? "scripted EasyCam parity: custom bindings and sensitivities" : "scripted EasyCam parity: defaults", equal && index == expected.size());
        }
    }
    internal::currentWindowCtx() = previous;
}
void runChecks() {
    Window fixture;
    internal::WindowRequestAccess::bindForTests(fixture, 1885);
    auto& window = internal::WindowRequestAccess::context(fixture);
    auto* previous = internal::currentWindowCtx();
    internal::currentWindowCtx() = &window;
    window.fbWidth = window.swapchainTarget.width = 600;
    window.fbHeight = window.swapchainTarget.height = 400;
    window.dpiScale = 1;
    auto left = std::make_shared<CameraNode>(), right = std::make_shared<CameraNode>();
    left->setViewportNormalized(Rect(0, 0, 0.5f, 1));
    right->setViewportNormalized(Rect(0.5f, 0, 0.5f, 1));
    auto* orbit = left->addMod<OrbitMod>();
    auto* other = right->addMod<OrbitMod>();
    AttachmentProbe probe;
    Node plain;
    check("attachment policies", probe.canAttachTo(left.get()) && !probe.canAttachTo(&plain) && probe.isExclusive());
    check("attachment rejects null directly", !probe.canAttachTo(nullptr));
    struct CameraSubclass : CameraNode {} derivedCamera;
    check("attachment accepts camera subclass directly", probe.canAttachTo(&derivedCamera));
    check("exclusive policy through const override", static_cast<const AttachmentProbe&>(probe).isExclusive());
    const size_t presses = events().mousePressed.listenerCount();
    check("input starts disabled", !orbit->isMouseInputEnabled());
    orbit->enableMouseInput(); orbit->enableMouseInput(); other->enableMouseInput();
    check("enable is idempotent", events().mousePressed.listenerCount() == presses + 2);
    check("default pose and settings", same(left->getPos(), Vec3(0, 0, 400)) &&
        orbit->getTarget() == Vec3(0, 0, 0) && orbit->getDistance() == 400 &&
        orbit->getUpAxis() == Vec3(0, 1, 0) && orbit->getDragModifier() == OrbitMod::Modifier::None &&
        orbit->getOrbitMouseButton() == MouseButton::Left && orbit->getPanMouseButton() == MouseButton::Middle);
    {
        Window second;
        internal::WindowRequestAccess::bindForTests(second, 1886);
        auto& secondContext = internal::WindowRequestAccess::context(second);
        internal::currentWindowCtx() = &secondContext;
        ScrollEventArgs e; e.pos = {150, 200}; e.scroll.y = 1;
        second.events().mouseScrolled.notify(e);
        check("listeners stay on enabling window", !e.consumed && orbit->getDistance() == 400);
        internal::currentWindowCtx() = &window;
    }
    auto press = [&](float x, float y, MouseButton button = MouseButton::Left, bool shift = false, bool consumed = false) {
        MouseEventArgs e; e.pos = {x, y}; e.button = button; e.shift = shift; e.consumed = consumed;
        events().mousePressed.notify(e); return e.consumed;
    };
    auto drag = [&](float x, float y, MouseButton button = MouseButton::Left) {
        MouseDragEventArgs e; e.pos = {x, y}; e.button = button;
        events().mouseDragged.notify(e); return e.consumed;
    };
    auto release = [&](MouseButton button = MouseButton::Left) {
        MouseEventArgs e; e.pos = {650, 450}; e.button = button;
        events().mouseReleased.notify(e); return e.consumed;
    };
    auto scroll = [&](float x, float y, float dy, bool shift = false, bool ctrl = false, bool alt = false, bool super = false, bool consumed = false) {
        ScrollEventArgs e; e.pos = {x, y}; e.scroll = {1, dy}; e.shift = shift; e.ctrl = ctrl; e.alt = alt; e.super = super; e.consumed = consumed;
        events().mouseScrolled.notify(e); return e.consumed;
    };
    check("outside presses rejected", !press(-1, 200) && !press(600, 200));
    press(150, 200, MouseButton::Left, false, true); drag(170, 200); release();
    check("consumed press cannot start orbit", same(left->getPos(), Vec3(0, 0, 400)));
    EasyCam easy;
    easy.mousePressed(150, 200, 0); easy.mouseDragged(170, 215, 0); easy.mouseReleased(170, 215, 0);
    check("center orbit claims press and drag", press(150, 200) && drag(170, 215) && release());
    check("orbit math matches EasyCam", same(left->getPos(), easy.getPos()) && same(right->getPos(), Vec3(0, 0, 400)));
    const Vec3 before = left->getPos(); drag(100, 100);
    check("release ends orbit", same(before, left->getPos()));
    press(150, 200); drag(700, 500); release();
    check("drag retained beyond viewport", !same(before, left->getPos()) && same(right->getPos(), Vec3(0, 0, 400)));
    orbit->reset(); press(150, 200); drag(160, 200);
    auto motionBlocker = events().mouseDragged.listen([](auto& e) { e.consumed = true; }, EventPriority::App);
    const Vec3 beforeBlocked = left->getPos();
    drag(180, 200);
    check("claimed motion precedes consuming App", !same(beforeBlocked, left->getPos()));
    motionBlocker.disconnect(); drag(190, 200); release();
    EasyCam retained; retained.mousePressed(150, 200, 0); retained.mouseDragged(190, 200, 0);
    check("claimed motion has no reentry jump", same(left->getPos(), retained.getPos()));
    orbit->reset(); easy.reset();
    easy.mousePressed(150, 200, 2); easy.mouseDragged(160, 220, 2); easy.mouseReleased(160, 220, 2);
    press(150, 200, MouseButton::Middle); drag(160, 220, MouseButton::Middle); release(MouseButton::Middle);
    check("pan math matches EasyCam", same(orbit->getTarget(), easy.getTarget()) && same(left->getPos(), easy.getPos()));
    orbit->reset();
    check("unbound right drag rejected", !press(150, 200, MouseButton::Right) &&
        !drag(150, 210, MouseButton::Right) && !release(MouseButton::Right));
    check("unbound right drag preserves pose", orbit->getDistance() == 400 && same(left->getPos(), Vec3(0, 0, 400)));
    check("scroll owns only its viewport", scroll(300, 200, 1) && orbit->getDistance() == 400 && other->getDistance() == 390);
    scroll(150, 200, 1, false, false, false, false, true);
    check("consumed scroll ignored", orbit->getDistance() == 400);
    check("horizontal scroll ignored", !scroll(150, 200, 0));
    scroll(150, 200, 1);
    check("wheel defaults and distance clamp", orbit->getDistance() == 390);
    scroll(150, 200, 1000); check("zoom minimum", orbit->getDistance() == 0.1f);
    for (auto modifier : {OrbitMod::Modifier::Shift, OrbitMod::Modifier::Ctrl, OrbitMod::Modifier::Alt, OrbitMod::Modifier::Super}) {
        orbit->reset(); orbit->setDragModifier(modifier);
        check("modifier gates scroll", !scroll(150, 200, 1) && orbit->getDistance() == 400);
        check("configured modifier accepts scroll", scroll(150, 200, 1,
            modifier == OrbitMod::Modifier::Shift, modifier == OrbitMod::Modifier::Ctrl,
            modifier == OrbitMod::Modifier::Alt, modifier == OrbitMod::Modifier::Super) && orbit->getDistance() == 390);
    }
    orbit->reset(); orbit->setDragModifier(OrbitMod::Modifier::Shift);
    check("modifier gates press", !press(150, 200));
    press(150, 200, MouseButton::Left, true); drag(170, 200); release();
    check("drag survives modifier release", !same(left->getPos(), Vec3(0, 0, 400)));
    auto blocker = events().mouseReleased.listen([](auto& e) { e.consumed = true; }, EventPriority::App);
    press(150, 200, MouseButton::Left, true); release();
    const Vec3 stopped = left->getPos(); drag(200, 200);
    check("release before consuming App ends drag", same(stopped, left->getPos()));
    blocker.disconnect(); orbit->setDragModifier(OrbitMod::Modifier::None);
    orbit->reset(); easy.reset();
    press(5, 200); drag(25, 210); release();
    easy.mousePressed(5, 200, 0); easy.mouseDragged(25, 210, 0); easy.mouseReleased(25, 210, 0);
    check("edge drag orbits like EasyCam", same(left->getPos(), easy.getPos()));
    orbit->reset();
    window.dpiScale = 1.25f; window.fbWidth = 601;
    check("fractional DPI boundary belongs right", press(301.0f / 1.25f, 100));
    drag(280, 100); release();
    check("DPI area follows rounded camera pixels", same(left->getPos(), Vec3(0, 0, 400)));
    window.dpiScale = 1; window.fbWidth = 600;
    window.dpiScale = 2; window.fbWidth = 1200; window.fbHeight = 800;
    window.swapchainTarget.width = 1200; window.swapchainTarget.height = 800;
    const bool previousPixelPerfect = internal::pixelPerfectMode();
    internal::pixelPerfectMode() = true;
    other->reset();
    check("pixel perfect scroll inside rendered right viewport", scroll(900, 200, 1) && other->getDistance() == 390);
    check("pixel perfect right rejects left viewport", scroll(450, 200, 1) && other->getDistance() == 390);
    other->reset(); easy.reset();
    press(605, 400); drag(650, 450); release();
    easy.mousePressed(605, 400, 0); easy.mouseDragged(650, 450, 0); easy.mouseReleased(650, 450, 0);
    check("pixel perfect edge drag matches EasyCam", same(right->getPos(), easy.getPos()));
    internal::pixelPerfectMode() = previousPixelPerfect;
    window.dpiScale = 1; window.fbWidth = window.swapchainTarget.width = 600;
    window.fbHeight = window.swapchainTarget.height = 400;
    orbit->reset(); left->setOrtho(200, 0.1f, 10000);
    float initialScale = 0;
    { auto pass = left->scopedView(); initialScale = getProjectionMatrix().m[5]; }
    check("ortho enable preserves configured height", approxEq(initialScale, 0.01f));
    check("ortho scroll claimed", scroll(150, 200, 10));
    { auto pass = left->scopedView(); check("ortho wheel scales configured framing", pass.active() && approxEq(getProjectionMatrix().m[5], initialScale * 400 / 300)); }
    orbit->setDistance(400);
    { auto pass = left->scopedView(); check("ortho distance restores framing", pass.active() && approxEq(getProjectionMatrix().m[5], initialScale)); }
    left->setOrtho(80, 0.1f, 10000); scroll(150, 200, 20);
    { auto pass = left->scopedView(); check("ortho zoom follows newly configured height", pass.active() && approxEq(getProjectionMatrix().m[5], 0.05f)); }
    left->setPerspective(TAU / 8, 0.1f, 10000);
    orbit->reset();
    for (float invalid : {std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
            std::numeric_limits<float>::quiet_NaN(), -std::numeric_limits<float>::max(), std::numeric_limits<float>::max()}) {
        check("ignore non-finite or out-of-range scroll input", !scroll(150, 200, invalid) && orbit->getDistance() == 400 && same(left->getPos(), Vec3(0, 0, 400)));
    }
    {
        ScrollEventArgs e; e.pos = {150, 200}; e.scroll = {std::numeric_limits<float>::infinity(), 1};
        events().mouseScrolled.notify(e);
        check("non-finite horizontal component ignored", !e.consumed && orbit->getDistance() == 400);
    }
    check("ordinary scroll recovers unchanged state", scroll(150, 200, 1) && orbit->getDistance() == 390);
    orbit->reset();
    int fboWarnings = 0, matrixWarnings = 0;
    auto warnings = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level != LogLevel::Warning) return;
        if (e.message.find("mouse input needs a camera that draws to the window in this version") != std::string::npos) ++fboWarnings;
        if (e.message.find("cancels setMatrices") != std::string::npos) ++matrixWarnings;
    });
    Fbo fbo; left->setFbo(fbo);
    orbit->disableMouseInput(); orbit->enableMouseInput();
    check("Fbo enable warns", fboWarnings == 1);
    check("Fbo camera input excluded", !press(150, 200) && !scroll(150, 200, 1));
    check("Fbo rejected press warns", fboWarnings == 2);
    press(150, 200); press(150, 200);
    check("every Fbo rejected press warns", fboWarnings == 4);
    left->resetFbo();
    left->setPos(10, 20, 30);
    left->setQuaternion(Quaternion::fromAxisAngle(Vec3(0, 1, 0), 0.5f));
    left->setMatrices(Mat4::identity(), Mat4::identity());
    orbit->setDistance(400);
    check("direct matrices warn at pose application", matrixWarnings == 1);
    check("OrbitMod overwrites local position and orientation", same(left->getPos(), Vec3(0, 0, 400)) && left->getQuaternion() == Quaternion());
    { auto pass = left->scopedView(); check("OrbitMod cancels direct matrices", pass.active() && !approxEq(getProjectionMatrix().m[0], 1)); }
    orbit->setDistance(400);
    check("node pose application has no direct matrix warning", matrixWarnings == 1);
    orbit->setTarget(1, 2, 3); orbit->setDistance(100); orbit->setUpAxis(0, 0, 1); orbit->setAzimuth(0.4f); orbit->setElevation(0.2f);
    easy.setTarget(1, 2, 3); easy.setDistance(100); easy.setUpAxis(0, 0, 1); easy.setAzimuth(0.4f); easy.setElevation(0.2f);
    check("target distance angles and up axis match", same(left->getPos(), easy.getPos()) && approxEq(orbit->getAzimuth(), easy.getAzimuth()));
    press(150, 200); orbit->disableMouseInput(); orbit->enableMouseInput();
    const Vec3 disabled = left->getPos(); drag(170, 200);
    check("disable cancels drag", same(disabled, left->getPos()));
    orbit->disableMouseInput(); other->disableMouseInput();
    check("disable disconnects listeners", events().mousePressed.listenerCount() == presses);
    orbit->enableMouseInput(); left->removeMod<OrbitMod>();
    check("removal disconnects", events().mousePressed.listenerCount() == presses && !press(150, 200));
    other->enableMouseInput(); right.reset();
    check("destruction disconnects", events().mousePressed.listenerCount() == presses && !scroll(450, 200, 1));
    // Reentrant notification paths: never continue applying a removed controller's pose.
    for (int path = 0; path < 4; ++path) {
        auto camera = std::make_shared<CameraNode>();
        auto* mod = camera->addMod<OrbitMod>();
        if (path != 2) mod->enableMouseInput();
        const Quaternion original = camera->getQuaternion();
        auto removal = camera->localMatrixChanged.listen([&] { camera->removeMod<OrbitMod>(); });
        if (path == 0) mod->setAzimuth(0.5f);
        if (path == 1) scroll(150, 200, 1);
        if (path == 2) mod->enableMouseInput();
        if (path == 3) { press(150, 200); drag(170, 200); release(); }
        check("transform notification removes mod safely", !camera->hasMod<OrbitMod>() && camera->getQuaternion() == original);
        check("reentrant removal disconnects listeners", events().mousePressed.listenerCount() == presses);
    }
    {
        auto camera = std::make_shared<CameraNode>();
        auto* mod = camera->addMod<OrbitMod>(); mod->enableMouseInput();
        std::weak_ptr<CameraNode> weak = camera;
        auto destruction = camera->localMatrixChanged.listen([&] { camera.reset(); });
        scroll(150, 200, 1);
        check("owner release during notification is safe", weak.expired() && events().mousePressed.listenerCount() == presses);
    }
    internal::currentWindowCtx() = previous;
}
} // namespace
TC_CORE_TEST_MAIN() { runNativeChecks(); runParityChecks(); runChecks(); return failures ? 1 : 0; }
