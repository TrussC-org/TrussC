#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

    void mousePressed(const MouseEventArgs& e) override;

private:
    EasyCam cam;

    Vec3 pointer;            // the mouse, as a point on the sheet
    vector<Vec3> markers;    // the clicked points on the sheet
};
