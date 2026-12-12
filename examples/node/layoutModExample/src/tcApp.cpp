// =============================================================================
// layoutModExample - Let LayoutMod place the children.
//
// A node with a LayoutMod lines its children up in a column or a row, with a
// gap between them and padding around them. No child is given a position.
// After adding or removing children, call updateLayout().
// A row inside a column makes a grid.
// =============================================================================

#include "tcApp.h"

static const Color kCoral(0.95f, 0.42f, 0.40f), kGreen(0.45f, 0.85f, 0.60f);
static const Color kBlue(0.35f, 0.60f, 0.95f), kYellow(0.98f, 0.80f, 0.38f);
static const Color kViolet(0.66f, 0.52f, 0.95f);

// A panel whose children are laid out in `direction`, 10 apart, 15 from the edges
shared_ptr<Panel> tcApp::addPanel(float x, float y, float w, float h, LayoutDirection direction) {
    auto panel = make_shared<Panel>();
    panel->setRect(x, y, w, h);
    panel->addMod<LayoutMod>(direction, 10.0f)->setPadding(15);
    addChild(panel);
    return panel;
}

void tcApp::setup() {
    // A column
    vertical = addPanel(60, 110, 220, 430, LayoutDirection::Vertical);
    for (int i = 0; i < 4; i++) keyPressed('V');

    // A row
    horizontal = addPanel(340, 110, 560, 90, LayoutDirection::Horizontal);
    for (int i = 0; i < 4; i++) keyPressed('H');

    // A column of rows
    nested = addPanel(340, 260, 560, 280, LayoutDirection::Vertical);
    const Color rowColors[3] = { kGreen, kYellow, kViolet };
    for (int r = 0; r < 3; r++) {
        auto row = make_shared<Panel>();
        row->setSize(530, 76);
        row->addMod<LayoutMod>(LayoutDirection::Horizontal, 8.0f)->setPadding(5);
        for (int c = 0; c < 5; c++) {
            row->addChild(make_shared<Box>(97, 66, rowColors[r], toString(r + 1) + "-" + toString(c + 1)));
        }
        row->getMod<LayoutMod>()->updateLayout();
        nested->addChild(row);
    }
    nested->getMod<LayoutMod>()->updateLayout();
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    setColor(0.9f);
    drawBitmapString("Vertical", 60, 88);
    drawBitmapString("Horizontal", 340, 88);
    drawBitmapString("Nested: a column of rows", 340, 238);
    setColor(0.55f);
    drawBitmapString("V / H: add a box     D / F: remove the last one", 60, 50);
}

void tcApp::keyPressed(int key) {
    if (key == 'V') {
        vertical->addChild(make_shared<Box>(190, 44, kBlue, "Box " + toString(++boxCount)));
        vertical->getMod<LayoutMod>()->updateLayout();
    }
    if (key == 'H') {
        horizontal->addChild(make_shared<Box>(80, 60, kCoral, "Box " + toString(++boxCount)));
        horizontal->getMod<LayoutMod>()->updateLayout();
    }
    if (key == 'D') removeLastBox(vertical);
    if (key == 'F') removeLastBox(horizontal);
}

void tcApp::removeLastBox(shared_ptr<Panel> panel) {
    if (panel->getChildren().empty()) return;
    panel->removeChild(panel->getChildren().back());
    panel->getMod<LayoutMod>()->updateLayout();
}
