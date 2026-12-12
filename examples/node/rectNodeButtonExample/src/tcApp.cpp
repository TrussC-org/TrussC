// =============================================================================
// rectNodeButtonExample - The ready-made button.
//
// RectNodeButton is a RectNode that draws a background and a centered label,
// and changes color while the mouse is over it or pressing it.
// This example shows what you can set on it:
//   - the corner shape: cornerType, cornerRadius, superellipseN
//   - the label: labelScale and labelColor for the bitmap font, or setFont()
//   - its size, like any RectNode
//   - setEnabled(false): drawn dimmed, and it does not react
// and the two events to listen to: clicked and doubleClicked.
// =============================================================================

#include "tcApp.h"

shared_ptr<RectNodeButton> tcApp::addButton(const string& label, float x, float y, float w, float h) {
    auto button = make_shared<RectNodeButton>();
    button->setRect(x, y, w, h);
    button->label = label;
    button->normalColor = Color(0.15f, 0.17f, 0.22f);
    button->hoverColor = Color(0.24f, 0.27f, 0.35f);
    button->pressColor = Color(0.35f, 0.60f, 0.95f);
    button->disabledColor = Color(0.11f, 0.12f, 0.16f);
    addChild(button);
    return button;
}

void tcApp::setup() {
    font.load(TC_FONT_SANS, 18);

    // Four columns
    const float x1 = 60, x2 = 275, x3 = 490, x4 = 705, w = 195;

    // ---- Corners ----
    addButton("no radius", x1, 120, w, 64);

    auto round = addButton("Round", x2, 120, w, 64);
    round->cornerType = CornerType::Round;              // the corners are circle arcs
    round->cornerRadius = 24;

    auto squircle = addButton("Squircle", x3, 120, w, 64);
    squircle->cornerType = CornerType::Squircle;        // the corners start to bend earlier, more gently
    squircle->cornerRadius = 24;

    auto superellipse = addButton("Superellipse", x4, 120, w, 64);
    superellipse->cornerType = CornerType::Superellipse;   // the whole outline is one curve
    superellipse->superellipseN = 4;

    // ---- Label ----
    addButton("bitmap font", x1, 242, w, 48);

    auto large = addButton("scale 2", x2, 242, w, 48);
    large->labelScale = 2;

    auto colored = addButton("labelColor", x3, 242, w, 48);
    colored->labelColor = Color(0.98f, 0.80f, 0.38f);

    auto withFont = addButton("setFont()", x4, 242, w, 48);
    withFont->setFont(font);                            // the button keeps its own copy

    // ---- Size ----
    addButton("small", x1, 350, 90, 28);
    addButton("medium", 170, 350, 150, 44);
    addButton("large", 340, 350, 235, 64);

    // ---- Disabled ----
    switchable = addButton("enabled", x4, 350, w, 48);
    auto toggle = addButton("turn it off / on", x4, 410, w, 32);
    toggle->cornerRadius = 6;
    toggleListener = toggle->clicked.listen(this, &tcApp::onToggle);

    // ---- Events ----
    auto main = addButton("Click or double-click", x1, 480, 300, 64);
    main->setFont(font);
    main->cornerRadius = 12;
    clickListener = main->clicked.listen(this, &tcApp::onClicked);
    doubleClickListener = main->doubleClicked.listen(this, &tcApp::onDoubleClicked);
}

// clicked: a mouse button went down on the button and came up while still over it
void tcApp::onClicked(MouseEventArgs& e) {
    clicks++;
    if (e.button == MouseButton::Left)   lastButton = "left";
    if (e.button == MouseButton::Middle) lastButton = "middle";
    if (e.button == MouseButton::Right)  lastButton = "right";
}

// doubleClicked: the second of two quick clicks with the same mouse button
void tcApp::onDoubleClicked(MouseEventArgs& e) {
    doubleClicks++;
}

void tcApp::onToggle(MouseEventArgs& e) {
    switchable->setEnabled(!switchable->isEnabled());
    switchable->label = switchable->isEnabled() ? "enabled" : "disabled";
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    setColor(0.9f);
    drawBitmapString("cornerType", 60, 98);
    drawBitmapString("label", 60, 220);
    drawBitmapString("size", 60, 328);
    drawBitmapString("setEnabled()", 705, 328);
    drawBitmapString("clicked and doubleClicked", 60, 458);

    drawBitmapString("clicked: " + toString(clicks), 390, 496);
    drawBitmapString("last mouse button: " + lastButton, 390, 514);
    drawBitmapString("doubleClicked: " + toString(doubleClicks), 390, 532);
}
