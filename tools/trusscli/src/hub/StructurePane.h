#pragma once
#include "../RunMonitor.h"
#include "../IncludeGraph.h"
#include <functional>
#include <set>
namespace gui2 {
// STRUCTURE views, in segmented-control order: Files first (the essential picture), then Classes.
constexpr int kStructureFiles = 0, kStructureClasses = 1;
struct StructurePaneState {
    projectOps::LifecycleWeightCache lifecycleWeights;
    int view = kStructureFiles;
    bool initialized = false, fit = true, fitAll = false;
    float zoom = 1, x = 0, y = 0;
    float canvasWidth = 0; // Refit when the canvas width changes (narrow <-> wide).
    float layoutWidth = 0;
    bool autoFit = true; // Cleared when the user pans or zooms.
    std::string selected;
    std::set<std::string> expanded;
    bool showFramework = false;
    bool allLinks = false;
    std::set<std::string> collapsedFileAreas, knownFileAreas;
};
void structurePane(StructurePaneState& state, const projectOps::MonitorSnapshot* monitor,
    const projectOps::IncludeGraph& files, const std::map<std::string, std::vector<std::string>>& classFiles, const projectOps::ClassLifecycle& lifecycle, bool hasBuild,
    const std::function<void(const std::string&)>& openFile,
    const std::function<void(const std::string&)>& showProfiler);
}
