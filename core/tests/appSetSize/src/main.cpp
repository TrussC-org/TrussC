#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <chrono>
#include <cstdio>
#include <string_view>
using namespace tc;
namespace {
int failures = 0;
void check(bool ok, const char* label) {
    std::printf("appSetSize: %s: %s\n", label, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}
struct RectProbe : RectNode {
    int changes = 0;
    void onSizeChanged() override { ++changes; }
};
struct VirtualProbe : RectProbe {
    int calls = 0;
    void setSize(float w, float h) override {
        ++calls;
        RectNode::setSize(w, h);
    }
};
void nodeChecks() {
    RectProbe plain;
    plain.setWidth(120);
    check(plain.getWidth() == 120 && plain.getHeight() == 100 && plain.changes == 1,
          "plain width changes one axis and notifies once");
    plain.setHeight(80);
    check(plain.getWidth() == 120 && plain.getHeight() == 80 && plain.changes == 2,
          "plain height changes one axis and notifies once");
    plain.setWidth(120); plain.setHeight(80);
    check(plain.changes == 2, "equal sizes do not notify");
    VirtualProbe derived;
    RectNode& base = derived;
    base.setWidth(130); base.setHeight(70);
    check(derived.calls == 2 && derived.changes == 2 && derived.getSize() == Vec2(130, 70),
          "both setters dispatch once through the virtual override");
    base.setWidth(130); base.setHeight(70);
    check(derived.calls == 4 && derived.changes == 2,
          "equal sizes reach the override without duplicate base notifications");
    for (auto direction : {LayoutDirection::Vertical, LayoutDirection::Horizontal}) {
        auto parent = std::make_shared<VirtualProbe>();
        parent->setSize(300, 200);
        auto child = std::make_shared<VirtualProbe>();
        parent->addChild(child);
        auto layout = parent->addMod<LayoutMod>(direction);
        child->calls = child->changes = 0;
        layout->setCrossAxis(AxisMode::Fill);
        check(child->calls == 1 && child->changes == 1 &&
              child->getSize() == (direction == LayoutDirection::Vertical ? Vec2(300, 100) : Vec2(100, 200)),
              "LayoutMod cross Fill uses child override once");
        child->calls = child->changes = 0;
        layout->setMainAxis(AxisMode::Fill);
        check(child->calls == 2 && child->changes == 1 && child->getSize() == Vec2(300, 200),
              "LayoutMod main Fill uses override and only changed axis notifies");
        layout->setCrossAxis(AxisMode::None).setMainAxis(AxisMode::None);
        child->setSize(90, 60);
        parent->calls = parent->changes = 0;
        layout->setMainAxis(AxisMode::Content);
        check(parent->calls == 1 && parent->changes == 1,
              "LayoutMod main Content uses owner override once");
        parent->calls = parent->changes = 0;
        layout->setCrossAxis(AxisMode::Content);
        check(parent->calls == 2 && parent->changes == 1 && parent->getSize() == Vec2(90, 60),
              "LayoutMod cross Content uses owner override without duplicate notifications");
    }
}
struct SizeProbe : App {
    void setup() override {
        auto other = internal::makeConstructedApp<App>();
        other->setSize(123, 45);
        check(other->getSize() == Vec2(123, 45), "unattached setSize changes only node size");
        other->setWidth(234);
        check(other->getSize() == Vec2(234, 45), "unattached setWidth preserves height");
        other->setHeight(67);
        check(other->getSize() == Vec2(234, 67), "unattached setHeight preserves width");
        other.reset();
        exitApp();
    }
};
// The real window path is opt-in so the existing headless test stays headless.
bool displayCompleted = false;
struct WindowProbe : App {
    int phase = 0;
    int callbacks = 0, changes = 0, eventsSeen = 0;
    EventListener resizeListener;
    std::chrono::steady_clock::time_point started;
    void setup() override {
        started = std::chrono::steady_clock::now();
        resizeListener = events().windowResized.listen([this](ResizeEventArgs& e) {
            if ((e.width == 800 && e.height == 240) || (e.width == 800 && e.height == 360)) ++eventsSeen;
        });
        setWidth(800);
    }
    void onSizeChanged() override {
        if (getWidth() == 800 && (getHeight() == 240 || getHeight() == 360)) ++changes;
    }
    void windowResized(int w, int h) override {
        if (w == 800 && (h == 240 || h == 360)) ++callbacks;
    }
    void update() override {
        if (phase == 0 && getSize() == Vec2(800, 240) && (getWindow()->getWidth() == 800 && getWindow()->getHeight() == 240)) {
            check(callbacks == 1 && changes == 1 && eventsSeen == 1,
                  "setWidth(800) resizes window and notifies each path once");
            phase = 1;
            setHeight(360);
        } else if (phase == 1 && getSize() == Vec2(800, 360) && (getWindow()->getWidth() == 800 && getWindow()->getHeight() == 360)) {
            check(callbacks == 2 && changes == 2 && eventsSeen == 2,
                  "setHeight preserves width and notifies each path once");
            displayCompleted = true;
            exitApp();
        }
        if (!displayCompleted && std::chrono::steady_clock::now() - started > std::chrono::seconds(10)) {
            check(false, "window reached requested dimensions before timeout");
            exitApp();
        }
    }
};
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--display") {
        WindowSettings settings;
        settings.setSize(320, 240);
        return tcCoreTest::runDisplayTest<WindowProbe>(settings, failures, [] {
            check(displayCompleted, "display resize sequence completed");
        });
    }
    nodeChecks();
    const int result = runHeadlessApp<SizeProbe>();
    return result || failures ? 1 : 0;
}
