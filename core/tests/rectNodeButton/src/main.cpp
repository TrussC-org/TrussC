// =============================================================================
// rectNodeButton — RectNodeButton's click, disabled state, corner shapes and
// label options.
//
// Headless part (always runs): drives Node::dispatch* through a headless
// Window, like mouseBubbling. `clicked` fires for a press + release pair of
// the same mouse button inside the button, after mouseReleased; the inherited
// mousePressed / mouseReleased / mouseDragged keep firing as on a RectNode;
// `doubleClicked` follows the second of two quick clicks (the window clock is
// replaced, so no sleeping); a disabled button swallows the gesture and
// notifies nothing, and the nodes behind it get nothing either.
//
// Pixel part (--gpu-check, Xvfb works on Linux): draws the button into an Fbo.
// A default button is pixel-identical to the pre-existing drawing code, the
// three corner types cut the corners, and the label follows labelColor,
// labelScale, labelScreenFixed, the Font and the disabled state. `--gpu-check --dump <dir>`
// writes one PNG per case.
// =============================================================================

#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace std;
using namespace tc;

namespace {

int failures = 0;
bool completed = false;
filesystem::path dumpDir;

void check(const string& name, bool ok) {
    printf("%-76s %s\n", name.c_str(), ok ? "PASS" : "FAIL");
    fflush(stdout);
    if (!ok) ++failures;
}

// ---------------------------------------------------------------------------
// Headless part
// ---------------------------------------------------------------------------

// The window clock doubleClicked measures with (internal::windowClockNow()).
chrono::steady_clock::time_point fakeNow;
chrono::steady_clock::time_point readFakeClock() { return fakeNow; }
void advance(double seconds) {
    fakeNow += chrono::duration_cast<chrono::steady_clock::duration>(chrono::duration<double>(seconds));
}

// A consuming RectNode that counts what reaches it: the node "behind".
class Backdrop : public RectNode {
public:
    Backdrop() { enableEvents(); }
    bool onMousePress(const MouseEventArgs& e) override {
        ++pressCount;
        return RectNode::onMousePress(e);
    }
    bool onMouseRelease(const MouseEventArgs& e) override {
        ++releaseCount;
        return RectNode::onMouseRelease(e);
    }
    int pressCount = 0, releaseCount = 0;
};

// Same doorway into Node's dispatch as mouseBubbling.
class Driver {
public:
    Driver() {
        prev_ = tc::internal::currentWindowCtx();
        tc::internal::currentWindowCtx() = &trussc::internal::WindowRequestAccess::context(win_);
    }
    ~Driver() {
        trussc::internal::WindowRequestAccess::context(win_).rootNode.reset();
        tc::internal::currentWindowCtx() = prev_;
    }
    void setRoot(const Node::Ptr& root) { trussc::internal::WindowRequestAccess::context(win_).rootNode = root; }
    tc::internal::WindowContext& ctx() { return trussc::internal::WindowRequestAccess::context(win_); }

    void press(float x, float y, MouseButton button = MouseButton::Left) {
        MouseEventArgs e;
        e.globalPos = Vec2(x, y); e.pos = e.globalPos; e.button = button;
        e.syncLegacy();
        trussc::internal::WindowRequestAccess::dispatchMousePressToTree(win_, e);
    }
    void release(float x, float y, MouseButton button = MouseButton::Left) {
        MouseEventArgs e;
        e.globalPos = Vec2(x, y); e.pos = e.globalPos; e.button = button;
        e.syncLegacy();
        trussc::internal::WindowRequestAccess::dispatchMouseReleaseToTree(win_, e);
    }
    void move(float x, float y) {
        internal::MouseEventRaw e;
        e.globalPos = Vec2(x, y); e.pos = e.globalPos;
        e.globalDelta = Vec2(1, 0); e.delta = e.globalDelta;
        trussc::internal::WindowRequestAccess::dispatchMouseMoveToTree(win_, e);
    }
    void click(float x, float y, MouseButton button = MouseButton::Left) {
        press(x, y, button);
        release(x, y, button);
    }
private:
    Window win_;
    tc::internal::WindowContext* prev_ = nullptr;
};

// What the button's events reported, in order.
struct Recorder {
    explicit Recorder(RectNodeButton& b) : button(b) {
        listeners.push_back(b.mousePressed.listen([this](MouseEventArgs& e) {
            log.push_back("pressed"); ++pressed; pressedInPress = button.isPressed(); last = e;
        }));
        listeners.push_back(b.mouseReleased.listen([this](MouseEventArgs& e) {
            log.push_back("released"); ++released; pressedInRelease = button.isPressed(); last = e;
            if (disableOnRelease) button.setEnabled(false);
            if (toggleOnRelease) { button.setEnabled(false); button.setEnabled(true); }
        }));
        listeners.push_back(b.mouseDragged.listen([this](MouseDragEventArgs&) { ++dragged; }));
        listeners.push_back(b.clicked.listen([this](MouseEventArgs& e) {
            log.push_back("clicked"); ++clicked; pressedInClick = button.isPressed(); lastClick = e;
            if (disableOnClick) button.setEnabled(false);
        }));
        listeners.push_back(b.doubleClicked.listen([this](MouseEventArgs& e) {
            log.push_back("doubleClicked"); ++doubleClicked; lastDouble = e;
        }));
    }
    void reset() {
        log.clear();
        pressed = released = dragged = clicked = doubleClicked = 0;
    }
    string joined() const {
        string s;
        for (const string& entry : log) s += (s.empty() ? "" : ",") + entry;
        return s;
    }
    RectNodeButton& button;
    vector<EventListener> listeners;
    vector<string> log;
    int pressed = 0, released = 0, dragged = 0, clicked = 0, doubleClicked = 0;
    bool pressedInPress = false, pressedInRelease = true, pressedInClick = true;
    bool disableOnRelease = false, toggleOnRelease = false, disableOnClick = false;
    MouseEventArgs last, lastClick, lastDouble;
};

void headlessChecks() {
    fakeNow = chrono::steady_clock::time_point(chrono::hours(1));
    internal::windowClockForTests() = readFakeClock;
    {
        Driver drv;

        // root (no events, 800x600)
        //   panel (consuming, (50,50) 300x200): the button's parent, so a
        //   |     press the button does not consume bubbles to it
        //   |- backdrop (consuming, same rect as the button, behind it)
        //   |- button   (global (100,100) 120x40, in front)
        //   other (consuming, elsewhere)
        auto root = make_shared<RectNode>();
        root->setSize(800, 600);
        auto panel = make_shared<Backdrop>();
        panel->setRect(50, 50, 300, 200);
        auto backdrop = make_shared<Backdrop>();
        backdrop->setRect(50, 50, 120, 40);
        auto button = make_shared<RectNodeButton>();
        button->setRect(50, 50, 120, 40);
        auto other = make_shared<Backdrop>();
        other->setRect(400, 100, 120, 40);
        root->addChild(panel);
        panel->addChild(backdrop);
        panel->addChild(button);
        root->addChild(other);
        drv.setRoot(root);
        auto& ctx = drv.ctx();
        Recorder rec(*button);

        const float inX = 130, inY = 110;     // inside the button: local (30, 10)
        const float outX = 300, outY = 300;   // on the bare root
        const float otherX = 420, otherY = 110;

        // --- defaults -------------------------------------------------------
        check("default: enabled", button->isEnabled());
        check("default: events enabled", button->isEventsEnabled());
        check("default: not pressed", !button->isPressed());
        check("default: cornerType Round, radius 0, n 5",
              button->cornerType == CornerType::Round && button->cornerRadius == 0.0f &&
              button->superellipseN == 5.0f);
        check("default: labelColor white, labelScale 1, labelScreenFixed",
              button->labelColor == Color(1.0f, 1.0f, 1.0f) && button->labelScale == 1.0f &&
              button->labelScreenFixed);
        check("default: no font", !button->getFont().isLoaded());
        check("default: doubleClickInterval 0.4", button->doubleClickInterval == 0.4);
        check("default: colors unchanged",
              button->normalColor == Color(0.3f, 0.3f, 0.3f) && button->hoverColor == Color(0.4f, 0.4f, 0.5f) &&
              button->pressColor == Color(0.2f, 0.2f, 0.3f));

        // --- press + release inside: clicked ---------------------------------
        drv.press(inX, inY);
        check("press: mousePressed notified once", rec.pressed == 1 && rec.clicked == 0);
        check("press: isPressed() already true in the listener", rec.pressedInPress && button->isPressed());
        check("press: local position in the args", rec.last.pos.x == 30.0f && rec.last.pos.y == 10.0f);
        check("press: the button grabs the pointer", ctx.grabbedNode.lock() == button);
        check("press: the nodes behind get nothing", backdrop->pressCount == 0 && panel->pressCount == 0);
        drv.move(inX + 2, inY);
        check("drag: mouseDragged notified", rec.dragged == 1);
        drv.release(inX + 2, inY);
        check("release inside: mouseReleased then clicked", rec.joined() == "pressed,released,clicked");
        check("release inside: isPressed() false in both listeners",
              !rec.pressedInRelease && !rec.pressedInClick && !button->isPressed());
        check("clicked: carries the button and the local release position",
              rec.lastClick.button == MouseButton::Left && rec.lastClick.pos.x == 32.0f &&
              rec.lastClick.pos.y == 10.0f && rec.lastClick.globalPos.x == inX + 2);
        check("release inside: no doubleClicked for one click", rec.doubleClicked == 0);
        advance(10);

        // --- press inside, release outside: no clicked ------------------------
        rec.reset();
        drv.press(inX, inY);
        drv.release(outX, outY);
        check("release outside: mousePressed + mouseReleased as before", rec.joined() == "pressed,released");
        check("release outside: not left pressed", !button->isPressed());
        // The next release over the button has no press of its own.
        drv.release(inX, inY);
        check("release without a press: mouseReleased only", rec.joined() == "pressed,released,released");
        advance(10);

        // --- every mouse button clicks, each on its own pair ------------------
        rec.reset();
        drv.click(inX, inY, MouseButton::Right);
        check("right click: clicked carries MouseButton::Right",
              rec.clicked == 1 && rec.lastClick.button == MouseButton::Right);
        drv.click(inX, inY, MouseButton::Middle);
        check("middle click: clicked carries MouseButton::Middle",
              rec.clicked == 2 && rec.lastClick.button == MouseButton::Middle);
        advance(10);

        rec.reset();
        drv.press(inX, inY, MouseButton::Left);
        drv.press(inX, inY, MouseButton::Right);
        drv.release(inX, inY, MouseButton::Right);
        check("overlapping presses: the right pair clicks first",
              rec.clicked == 1 && rec.lastClick.button == MouseButton::Right);
        drv.release(inX, inY, MouseButton::Left);
        check("overlapping presses: the left pair clicks on its own release",
              rec.clicked == 2 && rec.lastClick.button == MouseButton::Left);
        advance(10);

        rec.reset();
        drv.press(inX, inY, MouseButton::Left);
        drv.release(inX, inY, MouseButton::Right);
        check("a release of another mouse button does not click", rec.clicked == 0);
        drv.release(inX, inY, MouseButton::Left);
        check("...and the pressed one still clicks", rec.clicked == 1 && rec.lastClick.button == MouseButton::Left);
        advance(10);

        // --- a release that belongs to another press must not click -----------
        // Left goes down on the button, right goes down on `other` and takes
        // the grab, so the left release (outside) never reaches the button.
        rec.reset();
        drv.press(inX, inY, MouseButton::Left);
        drv.press(otherX, otherY, MouseButton::Right);
        drv.release(outX, outY, MouseButton::Left);
        drv.release(otherX, otherY, MouseButton::Right);
        check("lost release: nothing clicked", rec.clicked == 0 && rec.released == 0);
        // A new left press on the bare root (no grab), released over the button.
        drv.press(outX, outY, MouseButton::Left);
        drv.release(inX, inY, MouseButton::Left);
        check("lost release: a later press elsewhere released here does not click",
              rec.released == 1 && rec.clicked == 0);
        drv.click(inX, inY);
        check("lost release: the next real click works", rec.clicked == 1);
        advance(10);

        // --- doubleClicked ---------------------------------------------------
        rec.reset();
        drv.click(inX, inY);
        check("double: first click is not delayed", rec.clicked == 1 && rec.doubleClicked == 0);
        advance(0.2);
        drv.click(inX, inY);
        check("double: second quick click -> clicked, then doubleClicked",
              rec.clicked == 2 && rec.doubleClicked == 1 &&
              rec.joined() == "pressed,released,clicked,pressed,released,clicked,doubleClicked");
        check("double: doubleClicked carries the button", rec.lastDouble.button == MouseButton::Left);
        advance(0.1);
        drv.click(inX, inY);
        check("double: a third quick click starts a new count", rec.clicked == 3 && rec.doubleClicked == 1);
        advance(0.2);
        drv.click(inX, inY);
        check("double: the fourth pairs with the third", rec.clicked == 4 && rec.doubleClicked == 2);
        advance(10);

        rec.reset();
        drv.click(inX, inY);
        advance(0.6);
        drv.click(inX, inY);
        check("double: two clicks 0.6 s apart are two single clicks", rec.clicked == 2 && rec.doubleClicked == 0);
        advance(0.3);
        drv.click(inX, inY);
        check("double: the slow second click counts as a first one", rec.clicked == 3 && rec.doubleClicked == 1);
        advance(10);

        rec.reset();
        drv.click(inX, inY);
        advance(0.4);
        drv.click(inX, inY);
        check("double: exactly doubleClickInterval apart still counts", rec.doubleClicked == 1);
        advance(10);

        rec.reset();
        button->doubleClickInterval = 1.0;
        drv.click(inX, inY);
        advance(0.8);
        drv.click(inX, inY);
        check("double: doubleClickInterval is honoured", rec.doubleClicked == 1);
        advance(10);

        rec.reset();
        button->doubleClickInterval = 0.0;
        drv.click(inX, inY);
        drv.click(inX, inY);
        check("double: doubleClickInterval 0 turns it off", rec.clicked == 2 && rec.doubleClicked == 0);
        button->doubleClickInterval = 0.4;
        advance(10);

        rec.reset();
        drv.click(inX, inY, MouseButton::Left);
        advance(0.1);
        drv.click(inX, inY, MouseButton::Right);
        check("double: clicks of different mouse buttons do not pair", rec.clicked == 2 && rec.doubleClicked == 0);
        advance(0.1);
        drv.click(inX, inY, MouseButton::Right);
        check("double: the right button pairs with itself",
              rec.doubleClicked == 1 && rec.lastDouble.button == MouseButton::Right);
        advance(10);

        rec.reset();
        drv.click(inX, inY);
        advance(0.1);
        drv.press(inX, inY);
        drv.release(outX, outY);
        check("double: a press released outside is not a click", rec.clicked == 1 && rec.doubleClicked == 0);
        advance(10);

        // --- disabled: swallows the gesture, notifies nothing ------------------
        rec.reset();
        button->setEnabled(false);
        check("disabled: isEnabled() false, still a hit target", !button->isEnabled() && button->isEventsEnabled());
        const int backdropBefore = backdrop->pressCount;
        const int panelBefore = panel->pressCount;
        const int panelReleasesBefore = panel->releaseCount;
        drv.press(inX, inY);
        check("disabled press: nothing notified", rec.log.empty());
        check("disabled press: not pressed", !button->isPressed());
        check("disabled press: consumed (the button holds the grab)", ctx.grabbedNode.lock() == button);
        check("disabled press: the sibling behind and the parent get nothing",
              backdrop->pressCount == backdropBefore && panel->pressCount == panelBefore);
        drv.move(inX + 2, inY);
        check("disabled drag: mouseDragged not notified", rec.dragged == 0);
        drv.release(inX + 2, inY);
        check("disabled release: nothing notified", rec.log.empty() && rec.clicked == 0);
        check("disabled release: the sibling behind and the parent get nothing",
              backdrop->releaseCount == 0 && panel->releaseCount == panelReleasesBefore);
        check("disabled release: grab cleared", ctx.grabbedNode.expired());
        drv.click(inX, inY, MouseButton::Right);
        check("disabled right click: nothing notified", rec.log.empty());
        button->setEnabled(true);
        drv.click(inX, inY);
        check("enabled again: clicks", rec.joined() == "pressed,released,clicked");
        advance(10);

        // --- disabling while pressed -------------------------------------------
        rec.reset();
        drv.press(inX, inY);
        check("disable while pressed: pressed first", button->isPressed());
        button->setEnabled(false);
        check("disable while pressed: pressed state cleared at once", !button->isPressed());
        drv.release(inX, inY);
        check("disable while pressed: the release notifies nothing", rec.joined() == "pressed");
        button->setEnabled(true);
        check("disable while pressed: still not pressed after enabling", !button->isPressed());
        drv.release(inX, inY);
        check("disable while pressed: no clicked later", rec.clicked == 0);
        advance(10);

        rec.reset();
        drv.press(inX, inY);
        button->setEnabled(false);
        button->setEnabled(true);
        drv.release(inX, inY);
        check("disable + enable while pressed: mouseReleased, but no clicked", rec.joined() == "pressed,released");
        advance(10);

        rec.reset();
        drv.click(inX, inY);
        advance(0.1);
        button->setEnabled(false);
        button->setEnabled(true);
        drv.click(inX, inY);
        check("disabling drops the double-click count", rec.clicked == 2 && rec.doubleClicked == 0);
        advance(10);

        // --- a listener that disables the button --------------------------------
        rec.reset();
        rec.disableOnRelease = true;
        drv.click(inX, inY);
        check("disabled by a mouseReleased listener: no clicked", rec.joined() == "pressed,released");
        rec.disableOnRelease = false;
        button->setEnabled(true);
        advance(10);

        rec.reset();
        rec.toggleOnRelease = true;
        drv.click(inX, inY);
        check("disabled and enabled again by a mouseReleased listener: no clicked",
              rec.joined() == "pressed,released" && button->isEnabled());
        rec.toggleOnRelease = false;
        drv.click(inX, inY);
        check("...and the next click works", rec.clicked == 1);
        advance(10);

        rec.reset();
        drv.click(inX, inY);
        advance(0.1);
        rec.disableOnClick = true;
        drv.click(inX, inY);
        check("disabled by a clicked listener: no doubleClicked", rec.clicked == 2 && rec.doubleClicked == 0);
        rec.disableOnClick = false;
        button->setEnabled(true);
        advance(10);

        // --- events disabled between press and release ---------------------------
        rec.reset();
        drv.press(inX, inY);
        button->disableEvents();
        drv.release(inX, inY);
        check("disableEvents() before the release: no clicked", rec.joined() == "pressed,released");
        button->enableEvents();
    }
    internal::windowClockForTests() = nullptr;
}

// ---------------------------------------------------------------------------
// Pixel part
// ---------------------------------------------------------------------------

constexpr int kW = 200, kH = 100;
constexpr int kBx = 40, kBy = 30, kBw = 120, kBh = 40;   // button rect in the Fbo

using Image8 = vector<unsigned char>;

struct Box {
    int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
    bool empty() const { return x1 < 0; }
    void add(int x, int y) {
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x > x1) x1 = x;
        if (y > y1) y1 = y;
    }
    int width() const { return x1 - x0 + 1; }
    int height() const { return y1 - y0 + 1; }
    string str() const {
        return "[" + to_string(x0) + "," + to_string(y0) + " - " + to_string(x1) + "," + to_string(y1) + "]";
    }
};

bool isNear(const unsigned char* p, const Color& c, int tolerance = 2) {
    const int r = (int)lround(c.r * 255), g = (int)lround(c.g * 255), b = (int)lround(c.b * 255);
    return abs(p[0] - r) <= tolerance && abs(p[1] - g) <= tolerance && abs(p[2] - b) <= tolerance;
}
const unsigned char* at(const Image8& img, int x, int y) { return &img[(y * kW + x) * 4]; }
int countNear(const Image8& img, const Color& c) {
    int n = 0;
    for (int y = 0; y < kH; ++y) for (int x = 0; x < kW; ++x) if (isNear(at(img, x, y), c)) ++n;
    return n;
}
Box boxNear(const Image8& img, const Color& c) {
    Box box;
    for (int y = 0; y < kH; ++y) for (int x = 0; x < kW; ++x) if (isNear(at(img, x, y), c)) box.add(x, y);
    return box;
}

// Exposes the press hook, so the pixel part can press without a dispatch tree.
class TestButton : public RectNodeButton {
public:
    void pressLeft() {
        MouseEventArgs e;
        e.pos = Vec2(10, 10); e.globalPos = e.pos; e.button = MouseButton::Left;
        e.syncLegacy();
        onMousePress(e);
    }
    void releaseLeft() {
        MouseEventArgs e;
        e.pos = Vec2(10, 10); e.globalPos = e.pos; e.button = MouseButton::Left;
        e.syncLegacy();
        onMouseRelease(e);
    }
};

class ButtonApp : public App {
public:
    void setup() override { fbo_.allocate(kW, kH); }

    void draw() override {
        if (completed) return;
        pixelChecks();
        completed = true;
        exitApp();
    }

private:
    template<class F>
    Image8 renderWith(const string& name, F&& drawFn) {
        fbo_.begin(0, 0, 0, 1);
        pushMatrix();
        translate((float)kBx, (float)kBy);
        drawFn();
        popMatrix();
        fbo_.end();
        Image8 px(kW * kH * 4);
        if (!fbo_.readPixels(px.data())) check("readPixels " + name, false);
        if (!dumpDir.empty() && !fbo_.save(dumpDir / (name + ".png")).ok()) check("dump " + name, false);
        return px;
    }
    Image8 render(const string& name, RectNodeButton& b) {
        return renderWith(name, [&] { b.draw(); });
    }

    static shared_ptr<TestButton> makeButton() {
        auto b = make_shared<TestButton>();
        b->setSize((float)kBw, (float)kBh);
        return b;
    }

    void pixelChecks() {
        const Color black(0, 0, 0);
        const Color white(1, 1, 1);
        const int cx = kBx + kBw / 2, cy = kBy + kBh / 2;

        // --- default button == the drawing code before this feature -------------
        auto plain = makeButton();
        plain->label = "A";
        bool fillLeftOn = false;
        Color colorLeft;
        const Image8 defaultImg = renderWith("default", [&] {
            plain->draw();
            fillLeftOn = isFillEnabled();
            colorLeft = getColor();
        });
        const Image8 legacyImg = renderWith("legacy", [&] {
            setColor(plain->normalColor);
            fill();
            drawRect(0, 0, (float)kBw, (float)kBh);
            setColor(1.0f, 1.0f, 1.0f);
            drawBitmapString("A", kBw / 2.0f, kBh / 2.0f, Direction::Center, Direction::Center);
        });
        check("default: pixel-identical to the previous drawing code", defaultImg == legacyImg);
        check("default: sharp corners, all four filled",
              isNear(at(defaultImg, kBx, kBy), plain->normalColor) &&
              isNear(at(defaultImg, kBx + kBw - 1, kBy), plain->normalColor) &&
              isNear(at(defaultImg, kBx, kBy + kBh - 1), plain->normalColor) &&
              isNear(at(defaultImg, kBx + kBw - 1, kBy + kBh - 1), plain->normalColor));
        check("default: nothing outside the rect",
              isNear(at(defaultImg, kBx - 1, cy), black) && isNear(at(defaultImg, kBx + kBw, cy), black));
        const int labelPixels = countNear(defaultImg, white);
        check("default: white label drawn", labelPixels > 0);
        check("default: draw() leaves fill on and the label color current",
              fillLeftOn && colorLeft == Color(1.0f, 1.0f, 1.0f));

        auto bare = makeButton();
        const Image8 bareImg = render("bare", *bare);
        check("no label: whole rect is normalColor", countNear(bareImg, bare->normalColor) == kBw * kBh);
        const int fullArea = kBw * kBh;

        // --- state colors --------------------------------------------------------
        auto& ctx = internal::currentWindowContext();
        const auto hoveredBefore = ctx.hoveredNode;
        auto state = makeButton();
        ctx.hoveredNode = state;
        check("hover: hoverColor", isNear(at(render("hover", *state), cx, cy), state->hoverColor));
        state->pressLeft();
        check("pressed: pressColor wins over hover",
              state->isPressed() && isNear(at(render("pressed", *state), cx, cy), state->pressColor));
        state->setEnabled(false);
        check("disabled while pressed + hovered: disabledColor, not pressed",
              !state->isPressed() && isNear(at(render("disabledHover", *state), cx, cy), state->disabledColor));
        state->releaseLeft();
        state->setEnabled(true);
        check("enabled again while hovered: hoverColor",
              isNear(at(render("hoverAgain", *state), cx, cy), state->hoverColor));
        ctx.hoveredNode = hoveredBefore;
        check("disabledColor differs from the three state colors",
              !(state->disabledColor == state->normalColor) && !(state->disabledColor == state->hoverColor) &&
              !(state->disabledColor == state->pressColor));

        // --- corner types ---------------------------------------------------------
        auto shaped = makeButton();
        shaped->cornerRadius = 12;
        const Image8 roundImg = render("round", *shaped);
        shaped->cornerType = CornerType::Squircle;
        const Image8 squircleImg = render("squircle", *shaped);
        shaped->cornerType = CornerType::Superellipse;
        const Image8 superImg = render("superellipse", *shaped);
        const Color fillColor = shaped->normalColor;
        struct Shape { const char* name; const Image8* img; };
        for (const Shape& s : {Shape{"Round", &roundImg}, Shape{"Squircle", &squircleImg},
                               Shape{"Superellipse", &superImg}}) {
            const string tag = string(s.name) + ": ";
            check(tag + "all four corners cut",
                  isNear(at(*s.img, kBx, kBy), black) && isNear(at(*s.img, kBx + kBw - 1, kBy), black) &&
                  isNear(at(*s.img, kBx, kBy + kBh - 1), black) &&
                  isNear(at(*s.img, kBx + kBw - 1, kBy + kBh - 1), black));
            check(tag + "center and edge midpoints filled",
                  isNear(at(*s.img, cx, cy), fillColor) && isNear(at(*s.img, cx, kBy + 1), fillColor) &&
                  isNear(at(*s.img, cx, kBy + kBh - 2), fillColor) && isNear(at(*s.img, kBx + 1, cy), fillColor) &&
                  isNear(at(*s.img, kBx + kBw - 2, cy), fillColor));
            const int area = countNear(*s.img, fillColor);
            check(tag + "smaller than the full rect (" + to_string(area) + " of " + to_string(fullArea) + ")",
                  area < fullArea && area > fullArea / 2);
            check(tag + "stays inside the rect",
                  isNear(at(*s.img, kBx - 1, cy), black) && isNear(at(*s.img, kBx + kBw, cy), black) &&
                  isNear(at(*s.img, cx, kBy - 1), black) && isNear(at(*s.img, cx, kBy + kBh), black));
        }
        check("the three corner types draw different shapes",
              roundImg != squircleImg && roundImg != superImg && squircleImg != superImg);

        // Round / Squircle: sized by cornerRadius, superellipseN ignored.
        for (CornerType type : {CornerType::Round, CornerType::Squircle}) {
            const string tag = type == CornerType::Round ? "Round: " : "Squircle: ";
            auto b = makeButton();
            b->cornerType = type;
            b->cornerRadius = 0;
            check(tag + "radius 0 is the plain rect", render("r0", *b) == bareImg);
            b->cornerRadius = -5;
            check(tag + "a negative radius is the plain rect", render("rneg", *b) == bareImg);
            b->cornerRadius = 6;
            const Image8 small = render("r6", *b);
            b->cornerRadius = 16;
            const Image8 large = render("r16", *b);
            check(tag + "a larger radius cuts more",
                  countNear(large, fillColor) < countNear(small, fillColor) &&
                  countNear(small, fillColor) < fullArea);
            b->superellipseN = 2;
            check(tag + "superellipseN is ignored", render("r16n2", *b) == large);
        }

        // Superellipse: shaped by superellipseN, cornerRadius ignored.
        {
            auto b = makeButton();
            b->cornerType = CornerType::Superellipse;
            const Image8 n5 = render("n5", *b);
            check("Superellipse: drawn with radius 0 too (cornerRadius is ignored)", n5 == superImg);
            b->cornerRadius = 30;
            check("Superellipse: another radius changes nothing", render("n5r30", *b) == superImg);
            check("Superellipse: default n matches drawSuperellipse's default",
                  n5 == renderWith("n5ref", [&] {
                      setColor(b->normalColor);
                      fill();
                      drawSuperellipse(0, 0, (float)kBw, (float)kBh);
                  }));
            b->superellipseN = 2;
            const Image8 n2 = render("n2", *b);
            b->superellipseN = 10;
            const Image8 n10 = render("n10", *b);
            check("Superellipse: a larger n comes closer to the rect",
                  countNear(n2, fillColor) < countNear(n5, fillColor) &&
                  countNear(n5, fillColor) < countNear(n10, fillColor) && countNear(n10, fillColor) < fullArea);
        }

        // --- label color / disabled label ---------------------------------------------
        {
            auto b = makeButton();
            b->label = "A";
            b->labelColor = Color(1.0f, 0.0f, 0.0f);
            const Image8 red = render("labelRed", *b);
            check("labelColor: the label ink takes it",
                  countNear(red, Color(1.0f, 0.0f, 0.0f)) == labelPixels && countNear(red, white) == 0);
            b->labelColor = white;
            b->setEnabled(false);
            const Image8 disabled = render("disabled", *b);
            const Color dim = white.lerpRGB(b->disabledColor, 0.5f);
            check("disabled: background is disabledColor", isNear(at(disabled, kBx + 2, kBy + 2), b->disabledColor));
            check("disabled: the label is dimmed toward the background",
                  countNear(disabled, dim) == labelPixels && countNear(disabled, white) == 0);
            check("disabled: same pixels as the enabled label, only recolored",
                  boxNear(disabled, dim).str() == boxNear(defaultImg, white).str());
        }

        // --- labelScale -------------------------------------------------------------
        {
            const Box ink1 = boxNear(defaultImg, white);
            auto b = makeButton();
            b->label = "A";
            b->labelScale = 2.0f;
            const Image8 scaled = render("scale2", *b);
            const Box ink2 = boxNear(scaled, white);
            check("labelScale 2: ink is twice as large " + ink2.str() + " vs " + ink1.str(),
                  !ink2.empty() && ink2.width() == 2 * ink1.width() && ink2.height() == 2 * ink1.height());
            // Centered: the ink's offset from the button center doubles too.
            check("labelScale 2: still anchored at the button center",
                  ink2.x0 - cx == 2 * (ink1.x0 - cx) && ink2.y0 - cy == 2 * (ink1.y0 - cy));
            setTextAlign(Direction::Right, Direction::Bottom);
            const Image8 aligned = render("scale2Aligned", *b);
            check("labelScale 2: independent of the current text alignment", aligned == scaled);
            check("labelScale 2: the text alignment is restored",
                  getTextAlignH() == Direction::Right && getTextAlignV() == Direction::Bottom);
            setTextAlign(Direction::Left, Direction::Top);
            b->labelScale = 1.0f;
            check("labelScale 1: the default label again", render("scale1", *b) == defaultImg);
        }

        // --- labelScreenFixed: size and "follows the node" are separate; the label
        //     stays centered on the button under any node transform ----------------------
        {
            auto b = makeButton();
            b->label = "A";
            check("default: labelScreenFixed is true", b->labelScreenFixed);

            // The untransformed label, at scale 1 and 2: where its ink sits
            // relative to the button center (cx, cy).
            const Box ink1 = boxNear(defaultImg, white);
            b->labelScale = 2.0f;
            const Box ink2 = boxNear(render("label2", *b), white);
            b->labelScale = 1.0f;
            auto movedBy = [](const Box& box, int dx, int dy) {
                Box out = box;
                out.x0 += dx; out.x1 += dx; out.y0 += dy; out.y1 += dy;
                return out;
            };
            auto same = [](const Box& p, const Box& q) { return p.str() == q.str(); };
            // The ink of a label that follows the node: `factor` times the
            // untransformed ink, around the button center at (centerX, centerY).
            auto scaledAround = [&](const Box& box, int factor, int centerX, int centerY) {
                Box out;
                out.x0 = centerX + factor * (box.x0 - cx);
                out.y0 = centerY + factor * (box.y0 - cy);
                out.x1 = out.x0 + factor * box.width() - 1;
                out.y1 = out.y0 + factor * box.height() - 1;
                return out;
            };

            // Node scaled by 2: the button covers (kBx, kBy) .. (kBx + 2 kBw,
            // kBy + 2 kBh) and its center lands at (kBx + kBw, kBy + kBh).
            auto scaled = [&](const string& name) {
                return renderWith(name, [&] { scale(2.0f, 2.0f); b->draw(); });
            };
            const int sx = kBx + kBw, sy = kBy + kBh;
            const Box fixed1Ink = boxNear(scaled("nodeScale2"), white);
            check("node scale 2: screen-fixed label keeps its size, centered on the button " + fixed1Ink.str(),
                  same(fixed1Ink, movedBy(ink1, sx - cx, sy - cy)));
            b->labelScale = 2.0f;
            const Box fixed2Ink = boxNear(scaled("nodeScale2Label2"), white);
            check("node scale 2: labelScale 2 doubles it, still fixed and centered " + fixed2Ink.str(),
                  same(fixed2Ink, movedBy(ink2, sx - cx, sy - cy)) &&
                  fixed2Ink.width() == 2 * ink1.width() && fixed2Ink.height() == 2 * ink1.height());
            b->labelScreenFixed = false;
            const Box follow2Ink = boxNear(scaled("nodeScale2Label2Follow"), white);
            check("node scale 2: labelScreenFixed false follows the node (four times), centered " + follow2Ink.str(),
                  same(follow2Ink, scaledAround(ink1, 4, sx, sy)));
            b->labelScale = 1.0f;
            const Box follow1Ink = boxNear(scaled("nodeScale2Follow"), white);
            check("node scale 2: labelScale 1 following is twice the size, centered " + follow1Ink.str(),
                  same(follow1Ink, scaledAround(ink1, 2, sx, sy)));

            // Node turned a quarter: the button covers x kBx + 40 .. kBx + 80
            // (its height) and its center lands at (kBx + 60, kBy + 35).
            auto turned = [&](const string& name) {
                return renderWith(name, [&] { translate(80.0f, -25.0f); rotate(QUARTER_TAU); b->draw(); });
            };
            const int tx = kBx + 60, ty = kBy + 35;
            b->labelScreenFixed = true;
            const Box upright1Ink = boxNear(turned("nodeTurned"), white);
            check("node turned: screen-fixed label stays upright, centered on the button " + upright1Ink.str(),
                  same(upright1Ink, movedBy(ink1, tx - cx, ty - cy)));
            check("node turned: the label is inside the turned button",
                  upright1Ink.x0 >= kBx + 40 && upright1Ink.x1 < kBx + 80);
            b->labelScale = 2.0f;
            const Box upright2Ink = boxNear(turned("nodeTurnedLabel2"), white);
            check("node turned: labelScale 2 stays upright and centered " + upright2Ink.str(),
                  same(upright2Ink, movedBy(ink2, tx - cx, ty - cy)));
            check("node turned: the scaled label is inside the turned button",
                  upright2Ink.x0 >= kBx + 40 && upright2Ink.x1 < kBx + 80);
            b->labelScreenFixed = false;
            const Box turnedInk = boxNear(turned("nodeTurnedLabel2Follow"), white);
            check("node turned: labelScreenFixed false turns with the node " + turnedInk.str(),
                  turnedInk.width() == 2 * ink1.height() && turnedInk.height() == 2 * ink1.width() &&
                  turnedInk.x0 >= kBx + 40 && turnedInk.x1 < kBx + 80);

            // Node turned by 30 degrees and scaled: still centered (within a
            // pixel; the center is off the pixel grid).
            b->labelScreenFixed = true;
            for (float labelScale : {1.0f, 2.0f}) {
                b->labelScale = labelScale;
                Vec2 center;
                const Image8 img = renderWith("nodeMixed", [&] {
                    translate(60.0f, -35.0f); rotate(TAU / 12.0f); scale(1.5f, 1.5f);
                    const Mat4 mat = getMatrix();
                    center = Vec2(mat.m[0] * (kBw / 2.0f) + mat.m[1] * (kBh / 2.0f) + mat.m[3],
                                  mat.m[4] * (kBw / 2.0f) + mat.m[5] * (kBh / 2.0f) + mat.m[7]);
                    b->draw();
                });
                const Box& untransformed = labelScale == 1.0f ? ink1 : ink2;
                const Box expected = movedBy(untransformed, (int)std::lround(center.x) - cx, (int)std::lround(center.y) - cy);
                const Box ink = boxNear(img, white);
                check("node turned 30 degrees and scaled: labelScale " + to_string((int)labelScale) +
                      " centered on the button " + ink.str() + " expect " + expected.str(),
                      abs(ink.x0 - expected.x0) <= 1 && abs(ink.y0 - expected.y0) <= 1 &&
                      abs(ink.x1 - expected.x1) <= 1 && abs(ink.y1 - expected.y1) <= 1);
            }
        }

        // --- Font label --------------------------------------------------------------
        {
            Font font;
            const auto fixture = filesystem::path(__FILE__).parent_path() / "../../renderTargetState/src/fixture.ttf";
            check("font fixture loads", font.load(fixture, 20).ok());
            auto b = makeButton();
            b->label = "A";
            b->setFont(font);
            check("setFont: the button holds a loaded copy", b->getFont().isLoaded());
            const Image8 fontImg = render("font", *b);
            check("font label: not the bitmap label", fontImg != defaultImg && fontImg != bareImg);
            check("font label: drawn centered with the Font",
                  fontImg == renderWith("fontRef", [&] {
                      setColor(b->normalColor);
                      fill();
                      drawRect(0, 0, (float)kBw, (float)kBh);
                      setColor(1.0f, 1.0f, 1.0f);
                      font.drawString("A", kBw / 2.0f, kBh / 2.0f, Direction::Center, Direction::Center);
                  }));
            b->labelScale = 3.0f;
            check("font label: labelScale is ignored", render("fontScale3", *b) == fontImg);
            b->labelScale = 1.0f;
            // A Font label always follows the node: labelScreenFixed changes nothing.
            const Image8 fontScaled = renderWith("fontNodeScale2", [&] { scale(2.0f, 2.0f); b->draw(); });
            b->labelScreenFixed = false;
            check("font label: labelScreenFixed is ignored",
                  render("fontFollow", *b) == fontImg &&
                  renderWith("fontNodeScale2Follow", [&] { scale(2.0f, 2.0f); b->draw(); }) == fontScaled);
            b->labelScreenFixed = true;
            const Box fontInk = boxNear(fontImg, white);
            const Box fontScaledInk = boxNear(fontScaled, white);
            check("font label: follows the node scale " + fontScaledInk.str() + " vs " + fontInk.str(),
                  abs(fontScaledInk.width() - 2 * fontInk.width()) <= 2 &&
                  abs(fontScaledInk.height() - 2 * fontInk.height()) <= 2);
            {
                Font temporary = font;
                b->setFont(temporary);
            }
            check("font label: the copy outlives the Font it was set from", render("fontCopy", *b) == fontImg);
            b->clearFont();
            check("clearFont: back to the bitmap label",
                  !b->getFont().isLoaded() && render("fontCleared", *b) == defaultImg);
            b->setFont(Font());
            check("an unloaded Font falls back to the bitmap label", render("fontUnloaded", *b) == defaultImg);
        }
    }

    Fbo fbo_;
};

} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
    headlessChecks();
    bool gpu = false;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--gpu-check") == 0) gpu = true;
        else if (strcmp(argv[i], "--dump") == 0 && i + 1 < argc) dumpDir = argv[++i];
    }
    if (!gpu) {
        printf("SKIP pixel checks: rectNodeButton needs --gpu-check and a display\n");
        printf("\n%s  (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
        return failures ? 1 : 0;
    }
    if (!dumpDir.empty()) filesystem::create_directories(dumpDir);
    WindowSettings settings;
    settings.setSize(kW, kH);
    settings.setHighDpi(false);
    return tcCoreTest::runDisplayTest<ButtonApp>(settings, failures, [] {
        check("pixel checks completed", completed);
        printf("\n%s  (%d failure%s)\n", failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
    });
}
