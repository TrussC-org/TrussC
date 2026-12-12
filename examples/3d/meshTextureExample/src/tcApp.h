#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    void makeTexture();

    EasyCam cam;
    Image texture;
    Mesh plane, box, sphere, cylinder, cone, torus;
};
