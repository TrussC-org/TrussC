// =============================================================================
// vectorMathExample - Four everyday uses of Vec2.
//
//   Direction: subtract two points, then normalized() and perpendicular()
//   Rotation:  Vec2::fromAngle() and rotated()
//   Lerp:      a point part of the way between two others
//   Dot:       how far one vector reaches along another
// =============================================================================

#include "tcApp.h"

static const Color kCoral(0.95f, 0.42f, 0.40f), kGreen(0.45f, 0.85f, 0.60f);
static const Color kBlue(0.35f, 0.60f, 0.95f), kYellow(0.98f, 0.80f, 0.38f);

// Panels: two columns, two rows
static constexpr float kPanelW = 400, kPanelH = 200;
static const Vec2 kDirection(260, 210), kRotation(700, 210);   // panel centers
static const Vec2 kLerp(260, 460), kDot(700, 460);

static void drawPanel(Vec2 center, const string& title) {
    setColor(0.11f, 0.12f, 0.16f);
    drawRect(center.x - kPanelW / 2, center.y - kPanelH / 2, kPanelW, kPanelH);
    setColor(0.9f);
    drawBitmapString(title, center.x - kPanelW / 2, center.y - kPanelH / 2 - 22);
}

// A dim line of text in the top left corner of a panel
static void drawValue(Vec2 center, const string& text, int line = 0) {
    setColor(0.55f);
    drawBitmapString(text, center.x - kPanelW / 2 + 16, center.y - kPanelH / 2 + 16 + line * 18);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    drawPanel(kDirection, "Direction: normalized() and perpendicular()");
    drawDirection(kDirection);

    drawPanel(kRotation, "Rotation: fromAngle() and rotated()");
    drawRotation(kRotation);

    drawPanel(kLerp, "Lerp: a.lerp(b, t)");
    drawLerp(kLerp);

    drawPanel(kDot, "Dot product: a.dot(b)");
    drawDot(kDot);
}

// The direction from the panel's center to the mouse
void tcApp::drawDirection(Vec2 center) {
    Vec2 toMouse = getMousePos() - center;
    Vec2 direction = toMouse.normalized();           // same direction, length 1
    Vec2 side = direction.perpendicular();           // turned a quarter

    setColor(kBlue);
    drawLine(center - side * 50, center + side * 50);

    setColor(kCoral);
    drawLine(center, center + direction * 80);
    drawCircle(center + direction * 80, 5);

    setColor(0.9f);
    drawCircle(center, 4);

    drawValue(center, "length  " + toString(toMouse.length(), 0));
    drawValue(center, "angle   " + toString(toMouse.angle(), 2) + " rad", 1);
}

// Twelve points on a circle, all rotated by the same angle
void tcApp::drawRotation(Vec2 center) {
    float turn = getElapsedTimef() * 0.5f;

    for (int i = 0; i < 12; i++) {
        Vec2 point = Vec2::fromAngle(TAU * i / 12, 75).rotated(turn);

        if (i == 0) {
            setColor(0.3f);
            drawLine(center, center + point);
        }
        setColor(i == 0 ? kYellow : Color(0.55f));
        drawCircle(center + point, i == 0 ? 8 : 5);
    }

    setColor(0.9f);
    drawCircle(center, 4);

    drawValue(center, "turn  " + toString(fmod(turn, TAU), 2) + " rad");
}

// A point that travels between a and b as t goes from 0 to 1
void tcApp::drawLerp(Vec2 center) {
    Vec2 a = center + Vec2(-140, 30);
    Vec2 b = center + Vec2(140, -30);
    float t = 0.5f + 0.5f * sin(getElapsedTimef());
    Vec2 point = a.lerp(b, t);

    setColor(0.3f);
    drawLine(a, b);

    setColor(0.9f);
    drawCircle(a, 4);
    drawCircle(b, 4);
    drawBitmapString("a", a.x - 4, a.y + 14);
    drawBitmapString("b", b.x - 4, b.y + 14);

    setColor(kGreen);
    drawCircle(point, 8);

    drawValue(center, "t  " + toString(t, 2));
}

// The dot product with a length-1 vector tells how far the other vector
// reaches along it: here, how far the mouse direction reaches along the axis
void tcApp::drawDot(Vec2 center) {
    Vec2 axis = Vec2::fromAngle(-0.03f * TAU);              // length 1
    Vec2 toMouse = (getMousePos() - center).normalized() * 80;
    float along = toMouse.dot(axis);
    Vec2 foot = center + axis * along;                      // the point on the axis below the tip

    setColor(0.3f);
    drawLine(center - axis * 160, center + axis * 160);
    drawLine(center + toMouse, foot);

    setColor(kCoral);
    drawLine(center, center + toMouse);
    drawCircle(center + toMouse, 5);

    setColor(kYellow);
    drawLine(center, foot);
    drawCircle(foot, 5);

    setColor(0.9f);
    drawCircle(center, 4);

    drawValue(center, "dot  " + toString(along, 0));
}
