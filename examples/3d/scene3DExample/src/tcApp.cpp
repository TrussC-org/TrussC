#include "tcApp.h"

namespace {
class Box : public Node {
    void draw() override {
        setColor(1, 0.8f, 0.3f);
        rotate(getElapsedTimef() * 0.2f, getElapsedTimef() * 0.3f, 0);
        drawBox(80);
    }
};
}

void tcApp::setup() {
    auto scene = make_shared<Scene3D>();
    addChild(scene);
    for (int i = 0; i < 2; ++i) {
        auto camera = make_shared<CameraNode>();
        camera->setViewportNormalized(Rect(i * 0.5f, 0, 0.5f, 1));
        camera->setClearColor(Color(0.08f, 0.12f, 0.18f));
        scene->addChild(camera);
        scene->addCamera(camera);
        if (i == 0) camera->addMod<OrbitMod>()->enableMouseInput();
        else camera->setPos(0, 0, 400);
    }
    scene->addChild(make_shared<Box>());
}

void tcApp::draw() { clear(0.05f); }
