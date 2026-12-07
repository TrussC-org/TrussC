#pragma once
#include <TrussC.h>
#include "Garden.h"
#include "Particles.h"
#include <atomic>
#include <thread>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void update() override;
    void draw() override;
    void keyPressed(int key) override;
    void exit() override;
private:
    shared_ptr<Garden> garden_;
    Particles particles_;
    // A named worker so the profiler shows more than the main thread.
    thread physics_;
    atomic<bool> running_{true};
    atomic<float> energy_{0};
};
