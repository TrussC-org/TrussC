#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcWindowTest.h"
#include "../../common/tcInjectedWindowTest.h"

#include <cstdio>
#include <vector>

using namespace tc;

namespace {
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("scrollWidgetEvents: %s: %s\n", label, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}

class BarProbe : public ScrollBar {
public:
    using ScrollBar::ScrollBar;
    using ScrollBar::onMousePress;
    using ScrollBar::onMouseRelease;
    using ScrollBar::onMouseDrag;
    bool dragging() const { return isDragging_; }
    std::vector<int> calls;

    bool onMousePress(Vec2 pos, int button) override {
        check("legacy press receives local position and button", pos == Vec2(2, 3) && button == 0);
        calls.push_back(2);
        return true;
    }
    bool onMouseRelease(Vec2, int) override { calls.push_back(4); return false; }
    bool onMouseDrag(Vec2, int) override { calls.push_back(6); return true; }
};

class ContainerProbe : public ScrollContainer {
public:
    using ScrollContainer::onMouseScroll;
    using ScrollContainer::update;
    std::vector<int> calls;
    bool onMouseScroll(Vec2 pos, Vec2 scroll) override {
        check("legacy scroll receives local position and delta", pos == Vec2(4, 5) && scroll == Vec2(-1, -2));
        calls.push_back(2);
        return true;
    }
};

void checkBar(ScrollBar::Direction direction) {
    ScrollContainer container;
    container.setSize(100, 100);
    auto content = std::make_shared<RectNode>();
    content->setSize(300, 300);
    container.setContent(content);
    BarProbe bar(&container, direction);
    bar.updateFromContainer();

    auto pressed = bar.mousePressed.listen([&](MouseEventArgs& e) {
        check("press event precedes drag setup", !bar.dragging());
        check("press event receives original arguments", e.pos == Vec2(2, 3) && e.button == MouseButton::Left);
        bar.calls.push_back(1);
        e.consumed = true;
    });
    auto released = bar.mouseReleased.listen([&](MouseEventArgs& e) {
        check("release event precedes drag teardown", bar.dragging());
        bar.calls.push_back(3);
        e.consumed = true;
    });
    auto dragged = bar.mouseDragged.listen([&](MouseDragEventArgs& e) {
        check("drag event precedes scroll mutation", container.getScroll() == Vec2(0, 0));
        bar.calls.push_back(5);
        e.consumed = true;
    });

    MouseEventArgs press;
    press.pos = Vec2(2, 3);
    press.button = MouseButton::Left;
    MouseDragEventArgs drag;
    drag.pos = Vec2(22, 23);
    drag.button = MouseButton::Left;
    check("left press consumes and starts drag", bar.onMousePress(press) && bar.dragging());
    check("active drag consumes", bar.onMouseDrag(drag));
    check("drag still scrolls despite consumed listener", direction == ScrollBar::Vertical
          ? container.getScrollY() > 0 : container.getScrollX() > 0);
    check("release consumes and ends drag", bar.onMouseRelease(press) && !bar.dragging());
    check("events and legacy hooks fire exactly once in order", bar.calls == std::vector<int>({1, 2, 5, 6, 3, 4}));

    // Rejected paths must notify too, without changing their return values.
    BarProbe detached(nullptr);
    int pressCount = 0, releaseCount = 0, dragCount = 0;
    auto detachedPress = detached.mousePressed.listen([&](MouseEventArgs& e) { ++pressCount; e.consumed = true; });
    auto detachedRelease = detached.mouseReleased.listen([&](MouseEventArgs& e) { ++releaseCount; e.consumed = true; });
    auto detachedDrag = detached.mouseDragged.listen([&](MouseDragEventArgs& e) { ++dragCount; e.consumed = true; });
    check("detached press still bubbles", !detached.onMousePress(press));
    check("inactive drag still bubbles", !detached.onMouseDrag(drag));
    press.button = MouseButton::Right;
    check("right release still consumes", detached.onMouseRelease(press));
    check("rejected paths notify exactly once", pressCount == 1 && releaseCount == 1 && dragCount == 1);
}

// Exercise production Window delivery: a nested press supersedes the admitting
// dispatch, even when it originates from a legacy hook after public notification.
class ReentrantBar : public ScrollBar {
public:
    using ScrollBar::ScrollBar;
    bool dragging() const { return isDragging_; }
    float offset() const { return dragOffset_; }
    std::function<void(int)> callback;
    bool onMousePress(Vec2, int) override { if (callback) callback(0); return false; }
    bool onMouseRelease(Vec2, int) override { if (callback) callback(1); return false; }
    bool onMouseDrag(Vec2, int) override { if (callback) callback(2); return false; }
};

void checkReentry(ScrollBar::Direction direction, int phase, bool legacy) {
    std::printf("reentry direction=%d phase=%d legacy=%d\n", int(direction), phase, legacy);
    tcCoreTest::WindowFixture fixture(701);
    auto& window = *fixture.window;
    tcCoreTest::InjectedWindow device(window, 701);
    auto& ctx = internal::WindowRequestAccess::context(window);
    auto app = internal::makeConstructedAppAt<App>(&ctx);
    internal::attachCandidate(window, app);
    internal::applyPendingAppForTests(window);
    internal::AppOwnerScope owner(internal::appOwner(*app));
    app->RectNode::setSize(100, 100);
    auto container = std::make_shared<ScrollContainer>();
    container->setSize(100, 100);
    auto content = std::make_shared<RectNode>();
    content->setSize(300, 300);
    container->setContent(content);
    auto bar = std::make_shared<ReentrantBar>(container.get(), direction);
    container->addChild(bar);
    app->addChild(container);
    bar->updateFromContainer();
    const Vec2 start = direction == ScrollBar::Vertical ? Vec2(94, 5) : Vec2(5, 94);
    const Vec2 nested = direction == ScrollBar::Vertical ? Vec2(94, 10) : Vec2(10, 94);
    const Vec2 moved = direction == ScrollBar::Vertical ? Vec2(94, 25) : Vec2(25, 94);
    bool reentered = false;
    auto reenter = [&](int eventPhase) {
        if (eventPhase != phase || reentered) return;
        reentered = true;
        check("nested Window press accepted", window.injectInput(InputEvent::mousePressed(nested, MouseButton::Left)));
    };
    if (legacy) bar->callback = reenter;
    auto press = bar->mousePressed.listen([&](MouseEventArgs&) { if (!legacy) reenter(0); });
    auto release = bar->mouseReleased.listen([&](MouseEventArgs&) { if (!legacy) reenter(1); });
    auto drag = bar->mouseDragged.listen([&](MouseDragEventArgs&) { if (!legacy) reenter(2); });
    check("initial Window press accepted", window.injectInput(InputEvent::mousePressed(start, MouseButton::Left)));
    if (phase == 1)
        check("outer Window release accepted", window.injectInput(InputEvent::mouseReleased(start, MouseButton::Left)));
    if (phase == 2)
        check("outer Window move accepted", window.injectInput(InputEvent::mouseMoved(moved)));
    check("callback started new gesture", reentered);
    check("new gesture keeps drag state, grab and held button", bar->dragging() &&
          ctx.grabbedNode.lock() == bar && (ctx.pressedMouseButtons & 1u));
    check("old continuation preserves new grab offset", bar->offset() == 8);
    check("superseded dispatch does not scroll", container->getScroll() == Vec2(0, 0));
    check("next Window move accepted", window.injectInput(InputEvent::mouseMoved(moved)));
    check("new gesture continues scrolling", direction == ScrollBar::Vertical
          ? container->getScrollY() > 0 : container->getScrollX() > 0);
    check("final Window release accepted", window.injectInput(InputEvent::mouseReleased(moved, MouseButton::Left)));
    check("final release ends new gesture", !bar->dragging() && ctx.grabbedNode.expired() && !ctx.pressedMouseButtons);
}

void checkContainer() {
    ContainerProbe container;
    container.setSize(100, 100);
    int count = 0;
    auto listener = container.mouseScrolled.listen([&](ScrollEventArgs& e) {
        ++count;
        container.calls.push_back(1);
        check("scroll event receives original arguments", e.pos == Vec2(4, 5) && e.scroll == Vec2(-1, -2));
        check("scroll event precedes accumulation", container.getScroll() == Vec2(0, 0));
        e.consumed = true;
    });
    ScrollEventArgs scroll;
    scroll.pos = Vec2(4, 5);
    scroll.scroll = Vec2(-1, -2);
    check("empty container bubbles despite listener and legacy consumption", !container.onMouseScroll(scroll));
    auto content = std::make_shared<RectNode>();
    content->setSize(300, 300);
    container.setContent(content);
    container.setVerticalScrollEnabled(false);
    check("disabled axes bubble despite scroll range", !container.onMouseScroll(scroll));
    container.setVerticalScrollEnabled(true);
    container.setHorizontalScrollEnabled(true);
    check("scrollable container consumes", container.onMouseScroll(scroll));
    check("scroll remains deferred", container.getScroll() == Vec2(0, 0));
    container.update();
    check("only enabled scroll accumulated despite consumed listener", container.getScroll() == Vec2(20, 40));
    check("content moved with scroll", content->getX() == -20 && content->getY() == -40);
    container.update();
    check("accumulation applied once", container.getScroll() == Vec2(20, 40));
    check("scroll events and legacy hooks fire once in order", count == 3 && container.calls == std::vector<int>({1, 2, 1, 2, 1, 2}));
}
} // namespace

TC_CORE_TEST_MAIN() {
    checkBar(ScrollBar::Vertical);
    checkBar(ScrollBar::Horizontal);
    checkContainer();
    getMainThreadId();
    for (auto direction : {ScrollBar::Vertical, ScrollBar::Horizontal})
        for (int phase = 0; phase < 3; ++phase)
            for (bool legacy : {false, true}) checkReentry(direction, phase, legacy);
    return failures ? 1 : 0;
}
