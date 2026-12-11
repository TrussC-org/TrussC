#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void draw() override;

    void mousePressed(const MouseEventArgs& e) override;
    void mouseDragged(const MouseDragEventArgs& e) override;
    void mouseScrolled(const ScrollEventArgs& e) override;

private:
    Vec2 pressPos;            // where a button last went down
    Color pressColor;         // color of that button
    vector<Vec2> trail;       // path of the drag that followed

    float ringRadius = 90;    // changed by scrolling
};
