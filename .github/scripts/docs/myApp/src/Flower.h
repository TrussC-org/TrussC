#pragma once
#include <TrussC.h>
using namespace std;
using namespace tc;

// One flower: petals turn slowly; drawing is the costly part.
class Flower : public Node {
public:
    explicit Flower(int petals) : petals_(petals) {}
    void update() override { angle_ += 0.4f * getDeltaTime(); }
    void draw() override {
        for (int ring = 0; ring < 12; ++ring) {
            for (int i = 0; i < petals_; ++i) {
                float a = angle_ + TAU * i / petals_ + ring * 0.15f;
                float r = 8.0f + ring * 3.0f;
                setColor(0.95f, 0.55f + ring * 0.02f, 0.65f, 0.5f);
                drawCircle(Vec2(cos(a), sin(a)) * r, 3.0f);
            }
        }
    }
private:
    int petals_;
    float angle_ = 0;
};
