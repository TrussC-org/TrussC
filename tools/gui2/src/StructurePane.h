#pragma once
#include "../../src/RunMonitor.h"
#include "../../src/IncludeGraph.h"
#include <functional>
#include <set>
namespace gui2 {
struct StructurePaneState {
    int view = 0;
    bool initialized = false, fit = true, fitAll = false;
    float zoom = 1, x = 0, y = 0;
    float canvasWidth = 0; // Refit when the canvas width changes (narrow <-> wide).
    std::string selected;
    std::set<std::string> expanded;
};
void structurePane(StructurePaneState& state, const projectOps::MonitorSnapshot* monitor,
    const projectOps::IncludeGraph& files, bool hasBuild,
    const std::function<void(const std::string&)>& openFile,
    const std::function<void(const std::string&)>& showProfiler);
}
