#pragma once
#include <string>
#include <utility>
#include <vector>

namespace projectOps {
struct Size {
    float w = 0, h = 0;
    std::string key; // Name for ordering ties; index breaks equal-name ties.
};
struct GraphRect { float x = 0, y = 0, w = 0, h = 0; };
struct GraphLayout {
    std::vector<GraphRect> boxes;
    Size size;
    std::vector<int> reversed; // Original edge indices; only layering reverses them.
};
GraphLayout layoutLayered(const std::vector<Size>& boxSizes,
    const std::vector<std::pair<int, int>>& edges, float layerGap, float siblingGap);
}
