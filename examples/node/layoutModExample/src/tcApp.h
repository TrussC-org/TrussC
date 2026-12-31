#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

// A colored box with a label
class Box : public RectNode {
public:
    Color color;
    string label;

    Box(float w, float h, Color boxColor, const string& boxLabel) {
        setSize(w, h);
        color = boxColor;
        label = boxLabel;
    }

    void draw() override {
        setColor(color);
        drawRect(0, 0, getWidth(), getHeight());
        setColor(0.07f, 0.08f, 0.10f);
        drawBitmapString(label, 10, 10);
    }
};

// A background panel. Its LayoutMod arranges its children.
class Panel : public RectNode {
public:
    void draw() override {
        setColor(0.15f, 0.17f, 0.22f);
        drawRect(0, 0, getWidth(), getHeight());
    }
};

class tcApp : public App {
public:
    void setup() override;
    void draw() override;
    void keyPressed(int key) override;

private:
    shared_ptr<Panel> addPanel(float x, float y, float w, float h, LayoutDirection direction);
    void removeLastBox(shared_ptr<Panel> panel);

    shared_ptr<Panel> vertical, horizontal, nested;
    int boxCount = 0;
};
