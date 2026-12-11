#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void draw() override;

private:
    // One panel per idea. `center` is the middle of the panel.
    void drawDirection(Vec2 center);
    void drawRotation(Vec2 center);
    void drawLerp(Vec2 center);
    void drawDot(Vec2 center);
};
