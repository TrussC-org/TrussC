#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcWindowTest.h"

#include <cstdio>

using namespace tc;

namespace {
int failures = 0;

void check(const char* label, bool ok) {
    std::printf("rectNodeButtonRedraw: %s: %s\n", label, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}

void checkMode(float drawFps) {
    tcCoreTest::WindowFixture fixture;
    auto& window = *fixture.window;
    auto& ctx = internal::WindowRequestAccess::context(window);
    setIndependentFps(60, drawFps);
    check("draw mode configured", ctx.loop.drawTargetFps == drawFps);

    auto root = std::make_shared<Node>();
    auto button = std::make_shared<RectNodeButton>();
    button->setRect(20, 20, 120, 40);
    root->addChild(button);
    ctx.rootNode = root;

    int presses = 0, releases = 0;
    auto pressed = button->mousePressed.listen([&](MouseEventArgs& e) {
        ++presses;
        check("press listener sees pressed state and redraw", button->isPressed() && ctx.loop.redrawCount > 0);
        e.consumed = true;
    });
    auto released = button->mouseReleased.listen([&](MouseEventArgs& e) {
        ++releases;
        check("release listener sees released state and redraw", !button->isPressed() && ctx.loop.redrawCount > 0);
        e.consumed = true;
    });

    const Vec2 inside(40, 40), outside(200, 200);
    auto hover = [&](Vec2 pos) {
        ctx.loop.redrawCount = 0;
        ctx.mouseX = pos.x;
        ctx.mouseY = pos.y;
        internal::WindowRequestAccess::tickTree(window);
    };
    auto press = [&] {
        ctx.loop.redrawCount = 0;
        MouseEventArgs e;
        e.pos = e.globalPos = inside;
        e.button = MouseButton::Left;
        internal::WindowRequestAccess::dispatchMousePressToTree(window, e);
        check("press requests redraw and preserves consumption", button->isPressed() && ctx.loop.redrawCount > 0 && ctx.grabbedNode.lock() == button);
    };
    auto release = [&](Vec2 pos) {
        ctx.loop.redrawCount = 0;
        MouseEventArgs e;
        e.pos = e.globalPos = pos;
        e.button = MouseButton::Left;
        internal::WindowRequestAccess::dispatchMouseReleaseToTree(window, e);
        check("release requests redraw", !button->isPressed() && ctx.loop.redrawCount > 0);
    };

    hover(outside);
    check("idle does not request redraw", ctx.loop.redrawCount == 0);
    hover(inside);
    check("enter requests redraw", button->isMouseOver() && ctx.loop.redrawCount > 0);
    hover(inside);
    check("unchanged hover does not request redraw", ctx.loop.redrawCount == 0);
    press();
    release(inside);
    hover(outside);
    check("leave requests redraw", !button->isMouseOver() && ctx.loop.redrawCount > 0);
    hover(inside);
    press();
    hover(outside);
    check("leave while pressed requests redraw and retains press", !button->isMouseOver() && button->isPressed() && ctx.loop.redrawCount > 0);
    release(outside);
    check("both press and release events delivered", presses == 2 && releases == 2);
    ctx.rootNode.reset();
}
} // namespace

TC_CORE_TEST_MAIN() {
    for (float drawFps : {EVENT_DRIVEN, VSYNC, 30.0f}) checkMode(drawFps);
    return failures ? 1 : 0;
}
