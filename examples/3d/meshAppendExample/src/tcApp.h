#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    EasyCam cam;
    Light sun, sky;
    Material material;

    Mesh tree;      // a trunk and three cones
    Mesh forest;    // the ground and every tree, in one mesh
};
