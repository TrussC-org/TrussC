#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

// A plain box. With setClipping(true), its children are cut off at its edges.
class Box : public RectNode {
public:
    void draw() override {
        setColor(0.15f, 0.17f, 0.22f);
        drawRect(0, 0, getWidth(), getHeight());
    }
};

// A ball that bounces around its parent box, going a little past the edges
class Ball : public Node {
public:
    Vec2 velocity;
    Vec2 boxSize;
    Color color;
    float radius = 26;

    void update() override;
    void draw() override;
};

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    void addBox(float x, bool clipping);   // a box with four balls inside
};
