#include "tcApp.h"

void tcApp::setup() {
    garden_ = make_shared<Garden>();
    garden_->setName("garden");
    garden_->setPos(480, 0);
    addChild(garden_);
    particles_.setup(1500, Vec2(480, 600));
    physics_ = thread([this] {
        setCurrentThreadName("physics");
        vector<Vec2> bodies(3000);
        for (size_t i = 0; i < bodies.size(); ++i) bodies[i] = Vec2(float(i % 50), float(i / 50));
        while (running_) {
            float energy = 0;
            for (int pass = 0; pass < 20; ++pass)
                for (auto& b : bodies) {
                    b += Vec2(-b.y, b.x) * 0.001f;
                    energy += b.length();
                }
            energy_ = energy;
            this_thread::sleep_for(chrono::milliseconds(4));
        }
    });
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

void tcApp::exit() {
    running_ = false;
    if (physics_.joinable()) physics_.join();
}
