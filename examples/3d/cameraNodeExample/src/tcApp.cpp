#include "tcApp.h"

void tcApp::setup() {
    output.allocate(800, 400);
    left->setFbo(output);
    right->setFbo(output);
    left->setViewport(Normalized(0, 0, 0.5f, 1));
    right->setViewport(Normalized(0.5f, 0, 0.5f, 1));
    left->setClearColor(Color(0.08f, 0.12f, 0.18f));
    right->setClearColor(Color(0.18f, 0.1f, 0.08f));
    left->setPos(0, 0, 400);
    right->setPos(0, 0, 400);
    rig->addChild(right);
    addChild(rig);
}

void tcApp::update() {
    rig->setX(sin(getElapsedTimef()) * 80);
}

void tcApp::draw() {
    clear(0.05f);
    for (const auto& camera : {left, right}) {
        auto view = camera->scopedView();
        if (view.active()) {
            setColor(1, 0.8f, 0.3f);
            rotate(getElapsedTimef() * 0.2f, getElapsedTimef() * 0.3f, 0);
            drawBox(80);
        }
    }
    setColor(1);
    output.draw(0, 0, getViewportWidth(), getViewportHeight());
}
