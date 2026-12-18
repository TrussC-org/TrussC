#pragma once
#include <string>
#include <utility>
#include <vector>

namespace projectOps {
struct FileOwnership;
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
    const std::vector<std::pair<int, int>>& edges, float layerGap, float siblingGap, bool wrapLeaves = false);
struct ContainmentRoute {
    float ax, ay, bx, by, controlY, sourceControlY;
};
// Incoming ports are evenly spaced on the target's top edge, in stable edge order.
using ContainmentPath = std::vector<std::pair<float, float>>;
ContainmentPath routeContainmentPath(const std::vector<GraphRect>& boxes, int from, int to, int port, int ports);
ContainmentRoute routeContainment(const GraphRect& from, const GraphRect& to, int port, int ports);
// Append a shelf, reserving captionWidth to the left of every row. width is the main graph width.
void layoutFileShelf(GraphLayout& layout, const std::vector<Size>& sizes,
    const std::vector<int>& nodes, float captionWidth, float y, float width);
struct FileCycleUnit {
    GraphRect rect;
    std::vector<int> members;
};
struct FileCycle {
    GraphRect rect;
    bool headerCycle = false;
    int scope = -1; // Containing ownership frame, or the top level.
    std::vector<FileCycleUnit> units;
};
struct FileAreaLayout {
    GraphLayout graph;
    std::vector<GraphRect> frames;
    std::vector<bool> frameVisible;
    std::vector<int> representative;
    std::vector<FileCycle> cycles;
};
// Sizes and ownership use original file indices; common and unreached boxes go on caller shelves.
FileAreaLayout layoutFileAreas(const std::vector<Size>& sizes,
    const std::vector<std::pair<int, int>>& edges, const FileOwnership& ownership,
    const std::vector<bool>& common, const std::vector<bool>& collapsed, float captionHeight = 14,
    const std::vector<std::pair<int, int>>& headerEdges = {});
struct FileEdgeRoute {
    float ax, ay, bx, by, midY;
};
FileEdgeRoute routeFileEdge(const FileAreaLayout& layout, int from, int to);
}
