#pragma once
#include "Flower.h"

// A Node that owns a grid of Flower Nodes.
class Garden : public Node {
public:
    void setup() override;
    void update() override;
private:
    float sway_ = 0;
};
