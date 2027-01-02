#include "tcApp.h"

namespace {
class Box : public Node {
    void draw() override {
        Material material;
        material.setBaseColor(1, 0.8f, 0.3f);
        material.setRoughness(0.6f);
        setMaterial(material);
        rotate(getElapsedTimef() * 0.2f, getElapsedTimef() * 0.3f, 0);
        drawBox(80);
        clearMaterial();
    }
};
class Floor : public Node {
    void draw() override {
        Material material;
        material.setBaseColor(0.5f, 0.5f, 0.5f);
        setMaterial(material);
        drawBox(400, 10, 400);
        clearMaterial();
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
    auto floor = make_shared<Floor>();
    floor->setY(-80);
    scene->addChild(floor);
    auto sun = make_shared<LightNode>();
    sun->setDirectional(-0.5f, -1, -0.8f);
    sun->setIntensity(2);
    sun->enableShadow();
    scene->addChild(sun);
    bulb = make_shared<LightNode>();
    bulb->setPoint(0, 60, 100);
    bulb->setDiffuse(0.3f, 0.5f, 1);
    bulb->setAttenuation(1, 0, 0.0001f);
    scene->addChild(bulb);
}

void tcApp::update() {
    bulb->setX(sin(getElapsedTimef()) * 100);
}

void tcApp::draw() { clear(0.05f); }
