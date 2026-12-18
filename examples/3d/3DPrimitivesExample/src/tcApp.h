#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;
    void keyPressed(int key) override;

private:
    void makeShapes();

    static const int kShapes = 8;
    Mesh shapes[kShapes];
    Material materials[kShapes];

    EasyCam cam;
    Light keyLight, fillLight;

    int detail = 2;            // 1 (coarse) to 4 (fine)
    bool wireframe = true;
};
