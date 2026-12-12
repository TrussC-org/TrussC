#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

// A frame that keeps turning. Everything it draws, and every child node,
// turns with it: positions inside are relative to the frame's center.
class TurningFrame : public Node {
public:
    float speed = 0.4f;   // radians per second
    Color color;

    void update() override {
        setRot(getRot() + speed * getDeltaTime());
    }

    void draw() override {
        // Outline of the frame
        noFill();
        setColor(0.3f);
        drawRect(-110, -110, 220, 220);
        fill();

        // The frame's own x and y axes
        setColor(0.95f, 0.42f, 0.40f);
        drawLine(0, 0, 60, 0);
        setColor(0.45f, 0.85f, 0.60f);
        drawLine(0, 0, 0, 60);

        // getMouseX() / getMouseY() inside a node give the mouse position
        // in that node's own coordinates
        noFill();
        setColor(color);
        drawCircle(getMouseX(), getMouseY(), 12);
        fill();
    }
};

// A small square, placed as a child of a frame
class Square : public Node {
public:
    Color color;

    void draw() override {
        setColor(color);
        drawRect(-16, -16, 32, 32);
    }
};

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    shared_ptr<TurningFrame> addFrame(float x, float speed, Color color);

    shared_ptr<TurningFrame> left, right;
};
