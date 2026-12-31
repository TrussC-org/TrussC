#pragma once
#include <TrussC.h>
using namespace std;
using namespace tc;

// Plain class (not a Node): a small particle simulation stepped from tcApp::update().
class Particles {
public:
    void setup(int count, Vec2 size);
    void step(float dt);
    void draw() const;
private:
    Vec2 attraction(Vec2 p) const;
    struct Particle { Vec2 pos, vel; };
    vector<Particle> particles_;
    Vec2 size_;
};
