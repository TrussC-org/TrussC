#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void update() override;
    void draw() override;
    void keyPressed(int key) override;

private:
    // Screenshot save path
    std::filesystem::path savePath;
    int screenshotCount = 0;
    int requestedCount = 0;
    EventListener screenshotListener;

    // Screen drawing content (for demo)
    float time = 0.0f;
};
