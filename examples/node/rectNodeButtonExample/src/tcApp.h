#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    // A button in this example's colors, added to the app
    shared_ptr<RectNodeButton> addButton(const string& label, float x, float y, float w, float h);

    // Called by the buttons
    void onClicked(MouseEventArgs& e);
    void onDoubleClicked(MouseEventArgs& e);
    void onToggle(MouseEventArgs& e);

    Font font;
    shared_ptr<RectNodeButton> switchable;   // the button that the toggle turns on and off

    int clicks = 0;
    int doubleClicks = 0;
    string lastButton = "-";

    // A listener stays connected for as long as this object lives
    EventListener clickListener, doubleClickListener, toggleListener;
};
