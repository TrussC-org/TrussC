#include "Garden.h"

void Garden::setup() {
    for (int i = 0; i < 12; ++i) {
        auto flower = make_shared<Flower>(5 + i % 4);
        flower->setName("flower " + to_string(i + 1));
        flower->setPos(80 + (i % 6) * 70, 80 + (i / 6) * 90);
        addChild(flower);
    }
}

void Garden::update() {
    sway_ += getDeltaTime();
    setRot(sin(sway_ * 0.5f) * 0.02f);
}
