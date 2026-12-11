#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    void makeNormalMap();

    EasyCam cam;
    Mesh sphere;
    Light keyLight, fillLight;
    Environment env;

    Texture normalMap;
    Material smooth;     // without the normal map
    Material ribbed;     // the same material with the normal map
};
