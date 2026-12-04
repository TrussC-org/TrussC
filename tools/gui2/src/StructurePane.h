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
    float layoutWidth = 0;
    bool autoFit = true; // Cleared when the user pans or zooms.
    std::string selected;
    std::set<std::string> expanded;
    std::set<std::string> expandedClasses, expandedSections;
    bool showFramework = false;
    bool allLinks = false;
    std::set<std::string> collapsedFileAreas, knownFileAreas;
};
void structurePane(StructurePaneState& state, const projectOps::MonitorSnapshot* monitor,
    const projectOps::IncludeGraph& files, bool hasBuild,
    const std::function<void(const std::string&)>& openFile,
    const std::function<void(const std::string&)>& showProfiler);
}
