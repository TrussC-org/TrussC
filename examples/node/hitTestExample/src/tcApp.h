#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

// A button that counts its clicks
class CounterButton : public RectNode {
public:
    Color color;
    int count = 0;

    CounterButton(Color buttonColor) {
        color = buttonColor;
        setSize(200, 80);
        enableEvents();   // without this, a node receives no mouse events
    }

    void draw() override {
        // Brighter while the mouse is over this node
        setColor(isMouseOver() ? color * 1.2f : color);
        drawRect(0, 0, getWidth(), getHeight());

        setColor(0.07f, 0.08f, 0.10f);
        drawBitmapString("clicks: " + toString(count), 14, 14, false);   // false: the text turns with the node
    }

protected:
    bool onMousePress(const MouseEventArgs& e) override {
        count++;
        return true;   // handled: nodes behind this one do not get the click
    }
};

// A panel that keeps turning around its center, together with its children
class TurningPanel : public Node {
public:
    void update() override {
        setRot(getRot() + 0.3f * getDeltaTime());
    }

    void draw() override {
        setColor(0.15f, 0.17f, 0.22f);
        drawRect(-140, -110, 280, 220);
    }
};

class tcApp : public App {
public:
    void setup() override;
    void draw() override;
};
