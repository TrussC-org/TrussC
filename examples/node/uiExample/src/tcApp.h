#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

// A widget is a RectNode that draws itself and reacts to the mouse.
// The buttons in this example are RectNodeButton, which comes with TrussC.
// The slider below is made here, to show how to build a widget of your own.

// A slider. It handles the mouse by overriding onMousePress() and
// onMouseDrag(). `value` goes from 0 to 1.
class Slider : public RectNode {
public:
    string label;
    float value = 0.5f;

    Slider(const string& sliderLabel) {
        label = sliderLabel;
        setSize(300, 28);
        enableEvents();
    }

    void draw() override {
        // Track
        setColor(0.15f, 0.17f, 0.22f);
        drawRect(0, getHeight() / 2 - 2, getWidth(), 4);

        // Knob
        setColor(0.35f, 0.60f, 0.95f);
        drawRect(value * getWidth() - 5, 0, 10, getHeight());

        setColor(0.9f);
        drawBitmapString(label + ": " + toString(value, 2), 0, -22);
    }

protected:
    // e.pos is relative to the slider, so its x maps straight to the value
    bool onMousePress(const MouseEventArgs& e) override {
        value = clamp(e.pos.x / getWidth(), 0.0f, 1.0f);
        return true;
    }

    bool onMouseDrag(const MouseDragEventArgs& e) override {
        value = clamp(e.pos.x / getWidth(), 0.0f, 1.0f);
        return true;
    }
};

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    shared_ptr<RectNodeButton> addButton(const string& label, float x);

    void nextColor(MouseEventArgs& e);
    void reset(MouseEventArgs& e);

    shared_ptr<Slider> sizeSlider, cornerSlider;
    int colorIndex = 0;

    // A listener stays connected for as long as this object lives
    EventListener colorListener, resetListener;
};
