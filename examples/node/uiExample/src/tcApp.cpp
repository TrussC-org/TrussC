// =============================================================================
// uiExample - Buttons and a slider made of RectNode.
//
// The widgets on the left control the shape on the right:
// the sliders set its size and how round its corners are, and the buttons
// change its color or put everything back.
// =============================================================================

#include "tcApp.h"

static const Color kColors[4] = {
    Color(0.35f, 0.60f, 0.95f), Color(0.45f, 0.85f, 0.60f),
    Color(0.98f, 0.80f, 0.38f), Color(0.95f, 0.42f, 0.40f),
};

void tcApp::setup() {
    sizeSlider = make_shared<Slider>("size");
    sizeSlider->setPos(60, 150);
    addChild(sizeSlider);

    cornerSlider = make_shared<Slider>("corner");
    cornerSlider->setPos(60, 240);
    addChild(cornerSlider);

    // A button's clicked event fires when the mouse goes down and comes up on it
    auto colorButton = addButton("Next color", 60);
    colorListener = colorButton->clicked.listen(this, &tcApp::nextColor);

    auto resetButton = addButton("Reset", 220);
    resetListener = resetButton->clicked.listen(this, &tcApp::reset);
}

shared_ptr<RectNodeButton> tcApp::addButton(const string& label, float x) {
    auto button = make_shared<RectNodeButton>();
    button->setRect(x, 330, 140, 44);
    button->label = label;
    button->cornerRadius = 8;
    button->normalColor = Color(0.15f, 0.17f, 0.22f);
    button->hoverColor = Color(0.24f, 0.27f, 0.35f);
    button->pressColor = Color(0.35f, 0.60f, 0.95f);
    addChild(button);
    return button;
}

void tcApp::nextColor(MouseEventArgs& e) {
    colorIndex = (colorIndex + 1) % 4;
}

void tcApp::reset(MouseEventArgs& e) {
    sizeSlider->value = 0.5f;
    cornerSlider->value = 0.5f;
    colorIndex = 0;
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    // Stage
    setColor(0.11f, 0.12f, 0.16f);
    drawRect(420, 110, 480, 430);

    // The shape, driven by the widgets
    float size = 80 + sizeSlider->value * 240;
    float corner = cornerSlider->value * size / 2;
    setColor(kColors[colorIndex]);
    drawRectRounded(660 - size / 2, 325 - size / 2, size, size, corner);

    setColor(0.9f);
    drawBitmapString("Drag the sliders, press the buttons.", 60, 60);
}
