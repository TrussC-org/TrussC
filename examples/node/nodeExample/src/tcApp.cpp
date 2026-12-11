// =============================================================================
// nodeExample - Children move with their parent.
//
// Each turning frame is a node with four squares as children. The squares
// are placed once, relative to the frame, and never moved again: they turn
// (and scale) because their parent does.
// The same goes the other way: each frame sees the mouse in its own coordinates.
// =============================================================================

#include "tcApp.h"

shared_ptr<TurningFrame> tcApp::addFrame(float x, float speed, Color color) {
    auto frame = make_shared<TurningFrame>();
    frame->setPos(x, 310);
    frame->speed = speed;
    frame->color = color;
    addChild(frame);

    // Four squares at the corners, in the frame's coordinates
    const Vec2 corners[4] = { {-80, -80}, {80, -80}, {-80, 80}, {80, 80} };
    for (const Vec2& corner : corners) {
        auto square = make_shared<Square>();
        square->setPos(corner.x, corner.y);
        square->color = color;
        frame->addChild(square);
    }
    return frame;
}

void tcApp::setup() {
    left = addFrame(260, 0.4f, Color(0.35f, 0.60f, 0.95f));

    // The right frame turns the other way and is scaled down
    right = addFrame(700, -0.25f, Color(0.98f, 0.80f, 0.38f));
    right->setScale(0.75f, 0.75f);
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);

    setColor(0.9f);
    drawBitmapString("Node: children turn and scale with their parent", 60, 60);
    setColor(0.55f);
    drawBitmapString("mouse in the window: " + toString(getMouseX(), 0) + ", " + toString(getMouseY(), 0), 60, 80);

    // The same mouse position, seen from each frame
    drawBitmapString("mouse in this frame: " + toString(left->getMouseX(), 0) + ", " + toString(left->getMouseY(), 0), 150, 520);
    drawBitmapString("mouse in this frame: " + toString(right->getMouseX(), 0) + ", " + toString(right->getMouseY(), 0), 590, 520);
}
