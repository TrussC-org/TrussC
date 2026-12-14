#pragma once
#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void update() override;
    void draw() override;
private:
    Fbo output;
    shared_ptr<Node> rig = make_shared<Node>();
    shared_ptr<CameraNode> left = make_shared<CameraNode>();
    shared_ptr<CameraNode> right = make_shared<CameraNode>();
};
