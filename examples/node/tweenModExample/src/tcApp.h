#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

// A square with a TweenMod. The TweenMod animates the node's position,
// scale and rotation; the square itself only draws.
class Box : public Node {
public:
    float size;
    Color color;
    Vec2 home;                    // where it starts
    TweenMod* tween = nullptr;

    Box(float x, float y, float boxSize, Color boxColor) {
        home = Vec2(x, y);
        size = boxSize;
        color = boxColor;
        tween = addMod<TweenMod>();
        reset();
    }

    // Back to the start, unscaled and unrotated
    void reset() {
        setPos(home.x, home.y);
        setScale(1.0f);
        setRot(0);
    }

    void draw() override {
        setColor(color);
        drawRect(-size / 2, -size / 2, size, size);
    }
};

class tcApp : public App {
public:
    void setup() override;
    void draw() override;
    void keyPressed(int key) override;

private:
    shared_ptr<Box> addBox(float y, float size, Color color);
    void play();

    shared_ptr<Box> moveBox, scaleBox, rotateBox, comboBox;
    shared_ptr<Box> cubicBox, elasticBox, bounceBox;
    vector<shared_ptr<Box>> boxes;   // all of them, for reset
};
