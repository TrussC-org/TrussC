#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

// A node that receives a mouse press "grabs" the mouse: every drag and the
// release go to that node, even when the pointer has left it.

// A card you can drag around
class DraggableCard : public RectNode {
public:
    DraggableCard() {
        setSize(180, 110);
        enableEvents();
    }

    void draw() override {
        setColor(0.35f, 0.60f, 0.95f);
        drawRect(0, 0, getWidth(), getHeight());

        setColor(0.07f, 0.08f, 0.10f);
        drawBitmapString("Drag me", 14, 14);
    }

protected:
    bool onMousePress(const MouseEventArgs& e) override {
        return true;   // grab the mouse
    }

    bool onMouseDrag(const MouseDragEventArgs& e) override {
        setPos(getX() + e.delta.x, getY() + e.delta.y);
        return true;
    }
};

// A canvas you can draw on. Drawing continues while the pointer is outside.
class DrawingCanvas : public RectNode {
public:
    DrawingCanvas() {
        setSize(540, 430);
        enableEvents();
        setClipping(true);   // lines outside the canvas are not shown
    }

    void draw() override {
        setColor(0.15f, 0.17f, 0.22f);
        drawRect(0, 0, getWidth(), getHeight());

        setColor(0.98f, 0.80f, 0.38f);
        setStrokeWeight(3);
        for (const auto& line : lines) {
            beginStroke();
            for (const auto& point : line) {
                vertex(point.x, point.y);
            }
            endStroke();
        }
    }

    void clearLines() {
        lines.clear();
    }

protected:
    vector<vector<Vec2>> lines;

    bool onMousePress(const MouseEventArgs& e) override {
        lines.push_back({ e.pos });   // start a new line; e.pos is relative to the canvas
        return true;
    }

    bool onMouseDrag(const MouseDragEventArgs& e) override {
        lines.back().push_back(e.pos);
        return true;
    }
};

class tcApp : public App {
public:
    void setup() override;
    void draw() override;
    void keyPressed(int key) override;

private:
    shared_ptr<DrawingCanvas> canvas;
};
