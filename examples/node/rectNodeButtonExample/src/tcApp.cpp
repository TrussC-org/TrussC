// =============================================================================
// rectNodeButtonExample - The ready-made button.
//
// RectNodeButton is a RectNode that draws a background and a centered label,
// and changes color while the mouse is over it or pressing it.
// This example shows what you can set on it:
//   - the corner shape: cornerType, cornerRadius, superellipseN
//   - the colors: normalColor, hoverColor, pressColor, disabledColor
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
    addButton("no radius", x1, 68, w, 56);

    auto round = addButton("Round", x2, 68, w, 56);
    round->cornerType = CornerType::Round;              // the corners are circle arcs
    round->cornerRadius = 24;

    auto squircle = addButton("Squircle", x3, 68, w, 56);
    squircle->cornerType = CornerType::Squircle;        // the corners start to bend earlier, more gently
    squircle->cornerRadius = 24;

    auto superellipse = addButton("Superellipse", x4, 68, w, 56);
    superellipse->cornerType = CornerType::Superellipse;   // the whole outline is one curve
    superellipse->superellipseN = 4;

    // ---- Colors ----
    auto blue = addButton("blue", x1, 174, w, 48);
    blue->normalColor = Color(0.16f, 0.36f, 0.72f);     // the background
    blue->hoverColor = Color(0.22f, 0.46f, 0.86f);      // while the mouse is over it
    blue->pressColor = Color(0.10f, 0.26f, 0.56f);      // while a mouse button is down on it

    auto green = addButton("green", x2, 174, w, 48);
    green->normalColor = Color(0.14f, 0.50f, 0.30f);
    green->hoverColor = Color(0.18f, 0.62f, 0.38f);
    green->pressColor = Color(0.09f, 0.36f, 0.21f);

    // ---- Label ----
    addButton("bitmap font", x1, 272, w, 48);

    auto large = addButton("scale 2", x2, 272, w, 48);
    large->labelScale = 2;

    auto colored = addButton("labelColor", x3, 272, w, 48);
    colored->labelColor = Color(0.98f, 0.80f, 0.38f);

    auto withFont = addButton("setFont()", x4, 272, w, 48);
    withFont->setFont(font);                            // the button keeps its own copy

    // ---- Size ----
    addButton("small", x1, 370, 90, 28);
    addButton("medium", 170, 370, 150, 44);
    addButton("large", 340, 370, 235, 64);

    // ---- Disabled ----
    switchable = addButton("enabled", x4, 370, w, 48);
    auto toggle = addButton("turn it off / on", x4, 430, w, 32);
    toggle->cornerRadius = 6;
    toggleListener = toggle->clicked.listen(this, &tcApp::onToggle);

    // ---- Events ----
    auto main = addButton("Click or double-click", x1, 506, 300, 56);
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
    drawBitmapString("cornerType", 60, 46);
    drawBitmapString("normalColor, hoverColor, pressColor", 60, 152);
    drawBitmapString("label", 60, 250);
    drawBitmapString("size", 60, 348);
    drawBitmapString("setEnabled()", 705, 348);
    drawBitmapString("clicked and doubleClicked", 60, 484);

    drawBitmapString("clicked: " + toString(clicks), 390, 518);
    drawBitmapString("last mouse button: " + lastButton, 390, 536);
    drawBitmapString("doubleClicked: " + toString(doubleClicks), 390, 554);
}
