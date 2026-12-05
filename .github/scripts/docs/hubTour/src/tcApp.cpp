#include "tcApp.h"

void tcApp::setup() {
    garden_ = make_shared<Garden>();
    garden_->setName("garden");
    garden_->setPos(480, 0);
    addChild(garden_);
    particles_.setup(1500, Vec2(480, 600));
}

void tcApp::update() {
    particles_.step(getDeltaTime());
}

void tcApp::draw() {
    clear(0.08f);
    particles_.draw();
}

void tcApp::keyPressed(int key) {
    if (key == 'F') toggleFullscreen();
}
