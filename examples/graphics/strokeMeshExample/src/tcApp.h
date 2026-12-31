#pragma once

#include <TrussC.h>
using namespace std;
using namespace tc;

// strokeMeshExample - StrokeMesh (thick line drawing) demo
// Cap Types: BUTT, ROUND, SQUARE
// Join Types: MITER, ROUND, BEVEL
// Variable width stroke support

class tcApp : public App {
public:
    void setup() override;
    void draw() override;

private:
    vector<StrokeMesh> zigzags;   // 3 caps x 3 joins
    vector<StrokeMesh> stars;     // closed paths, one per join
    StrokeMesh wave;              // width changes along the line
};
