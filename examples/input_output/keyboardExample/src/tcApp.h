#pragma once

#include <TrussC.h>
#include <deque>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void update() override;
    void draw() override;

    void keyPressed(int key) override;
    void keyReleased(int key) override;

private:
    int lastKey = 0;
    deque<string> history;        // newest first
    Vec2 squarePos = { 660, 325 };  // moved with the arrow keys
};
