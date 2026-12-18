#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    // The same 16 x 16 heart with two filters
    Image heartNearest, heartLinear;

    // The heart enlarged on the CPU, to 192 x 192 pixels
    Image heartResized;

    // The same 8 x 8 brick tile with three wrap modes
    Image brickRepeat, brickClamp, brickMirrored;
};
