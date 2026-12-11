// =============================================================================
// customModExample - Drag and shake shapes and watch a circle follow the mouse using custom Mods.
//
// Draggable consumes the press to capture dragging. Shake removes the previous
// offset before updating; FollowMouse uses window coordinates.
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
    // Draggable circle
    auto circle = make_shared<Circle>();
    circle->setRect(250, 250, 100, 100);
    // needed for mouse hit-testing; the follower below gets no input, so it skips this
    circle->enableEvents();
    circle->addMod<Draggable>();
    addChild(circle);

    // Draggable box that also shakes
    auto box = make_shared<Box>();
    box->setRect(610, 250, 100, 100);
    box->enableEvents();
    box->addMod<Draggable>();
    box->addMod<Shake>();
    addChild(box);

    // Dot that follows the mouse
    auto follower = make_shared<DotNode>();
    follower->setPos(480, 450);
    follower->addMod<FollowMouse>();
    addChild(follower);
}

void tcApp::update() {
    // Empty on purpose: the Mods attached in setup() update their nodes
    // every frame, so the app doesn't need to move anything here.
}

void tcApp::draw() {
    clear(0.07f, 0.08f, 0.10f);
    setColor(0.9f);
    drawBitmapString("Circle:  Draggable", 60, 60);
    drawBitmapString("Box:     Draggable + Shake", 60, 80);
    drawBitmapString("Dot:     FollowMouse", 60, 100);
}
