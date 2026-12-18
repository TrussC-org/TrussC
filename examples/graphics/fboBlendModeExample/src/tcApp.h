#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

enum class Shape { Circle, Square };

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    void drawRow(Shape shape);   // one tile per blend mode; drawn to the screen and into the Fbo
    Fbo fbo_;
};
