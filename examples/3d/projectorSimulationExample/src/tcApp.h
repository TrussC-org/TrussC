#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

    void mouseDragged(const MouseDragEventArgs& e) override;

private:
    void placeProjector();
    void drawProjectedImage();          // draws into the Fbo that the projector projects
    void drawScene(bool shadowPass);    // the floor and the three panels

    EasyCam cam;

    // The scene: a floor and three standing panels
    Mesh floorMesh, centerPanel, wingPanel;
    Material floorMaterial, screenMaterial, projectorMaterial;

    // The projector: a spot light that projects the contents of an Fbo
    Light projector;
    Fbo image;
    Vec3 projectorPos = {0, 10, 250};

    // Room lighting: a dim light from above, and a downlight shaped by an IES profile
    Light roomLight, downlight;
    IesProfile iesProfile;
};
