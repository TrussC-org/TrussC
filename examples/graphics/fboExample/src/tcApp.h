#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    void drawScene();   // what goes into the Fbo

    Fbo fbo;
};
