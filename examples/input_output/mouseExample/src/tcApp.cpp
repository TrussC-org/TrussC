// =============================================================================
// mouseExample - Position, buttons, dragging and scrolling.
//
// Press:  a dot marks the spot, colored by the button.
// Drag:   a line follows the pointer from there.
// Scroll: the large ring in the middle changes size.
// =============================================================================

#include "tcApp.h"

static Color buttonColor(MouseButton button) {
    if (button == MouseButton::Left)   return Color(0.95f, 0.42f, 0.40f);
    if (button == MouseButton::Middle) return Color(0.45f, 0.85f, 0.60f);
    return Color(0.35f, 0.60f, 0.95f);
}

static string buttonName(MouseButton button) {
    if (button == MouseButton::Left)   return "left";
    if (button == MouseButton::Middle) return "middle";
    return "right";
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    Vec2 center = getWindowSize() / 2;
    Vec2 mouse = getMousePos();

    // Scroll: the ring in the middle
    noFill();
    setColor(0.3f);
    drawCircle(center, ringRadius);
    setColor(0.55f);
    drawBitmapString("scroll", center.x - 24, center.y - 6);

    fill();

    // Press and drag: a dot where the button went down, then the path of the pointer
    if (!trail.empty()) {
        setColor(pressColor);
        drawCircle(pressPos, 6);
        for (size_t i = 1; i < trail.size(); i++) {
            drawLine(trail[i - 1], trail[i]);
        }
    }

    // Position: a cross at the pointer
    setColor(0.9f);
    drawLine(mouse.x - 10, mouse.y, mouse.x + 10, mouse.y);
    drawLine(mouse.x, mouse.y - 10, mouse.x, mouse.y + 10);

    // Current state
    string button = isMousePressed() ? buttonName(getMouseButton()) : "none";
    setColor(0.9f);
    drawBitmapString("position: " + toString(mouse.x, 0) + ", " + toString(mouse.y, 0), 60, 60);
    drawBitmapString("button:   " + button, 60, 80);

    // Button colors
    setColor(buttonColor(MouseButton::Left));
    drawBitmapString("left", 60, 500);
    setColor(buttonColor(MouseButton::Middle));
    drawBitmapString("middle", 60, 520);
    setColor(buttonColor(MouseButton::Right));
    drawBitmapString("right", 60, 540);
}

void tcApp::mousePressed(const MouseEventArgs& e) {
    pressPos = e.pos;
    pressColor = buttonColor(e.button);

    // Start a new drag path
    trail.clear();
    trail.push_back(e.pos);
}

void tcApp::mouseDragged(const MouseDragEventArgs& e) {
    trail.push_back(e.pos);
}

void tcApp::mouseScrolled(const ScrollEventArgs& e) {
    ringRadius = clamp(ringRadius + e.scroll.y * 4, 20.0f, 280.0f);
}
