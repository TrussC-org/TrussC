#pragma once
#include <TrussC.h>
#include "Garden.h"
#include "Particles.h"
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void update() override;
    void draw() override;
    void keyPressed(int key) override;
private:
    shared_ptr<Garden> garden_;
    Particles particles_;
};
