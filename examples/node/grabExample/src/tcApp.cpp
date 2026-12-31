// =============================================================================
// grabExample - A pressed node keeps receiving the drag.
//
// Drag the card: it follows even when the pointer moves faster than the card.
// Draw on the canvas and leave it while drawing: the line continues outside
// (hidden by clipping) and comes back in with the pointer.
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
    canvas = make_shared<DrawingCanvas>();
    canvas->setPos(360, 110);
    addChild(canvas);

    auto card = make_shared<DraggableCard>();
    card->setPos(90, 270);
    addChild(card);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    setColor(0.9f);
    drawBitmapString("Drag", 60, 68);
    drawBitmapString("Draw", 360, 68);
    setColor(0.55f);
    drawBitmapString("The card follows the pointer.", 60, 88);
    drawBitmapString("Keep drawing past the edge. C clears the canvas.", 360, 88);
}

void tcApp::keyPressed(int key) {
    if (key == 'C') canvas->clearLines();
}
