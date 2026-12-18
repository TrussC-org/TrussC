#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

// One entry of a list
class Item : public RectNode {
public:
    Color color;
    string label;

    Item(float w, float h, Color itemColor, const string& itemLabel) {
        setSize(w, h);
        color = itemColor;
        label = itemLabel;
    }

    void draw() override {
        setColor(color);
        drawRect(0, 0, getWidth(), getHeight());
        setColor(0.07f, 0.08f, 0.10f);
        drawBitmapString(label, 12, 12);
    }
};

// A large sheet with a numbered grid, bigger than the area it is shown in
class GridSheet : public RectNode {
public:
    void draw() override {
        const float cell = 120;
        for (float y = 0; y < getHeight(); y += cell) {
            for (float x = 0; x < getWidth(); x += cell) {
                setColor(0.25f);
                drawLine(x, y, x + cell, y);
                drawLine(x, y, x, y + cell);
                setColor(0.55f);
                drawBitmapString(toString(x, 0) + ", " + toString(y, 0), x + 10, y + 10);
            }
        }
    }
};

class tcApp : public App {
public:
    void setup() override;
    void update() override;
    void draw() override;

private:
    // A scroll area showing `content`, with a scroll bar for each enabled direction
    void addScrollArea(float x, float y, float w, float h, shared_ptr<RectNode> content,
                       bool horizontal, bool vertical);

    vector<shared_ptr<ScrollContainer>> areas;
    vector<shared_ptr<ScrollBar>> bars;
};
