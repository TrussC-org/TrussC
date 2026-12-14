#pragma once
#include "../RunMonitor.h"
#include "../IncludeGraph.h"
#include "../StructureOverview.h"
#include "../GraphLayout.h"
#include <functional>
#include <set>
namespace gui2 {
// STRUCTURE views, in segmented-control order: Files first (the essential picture), then Nodes and Overview.
constexpr int kStructureFiles = 0, kStructureClasses = 1, kStructureOverview = 2;
struct StructurePaneState {
    projectOps::LifecycleWeightCache lifecycleWeights;
    projectOps::StructureOverviewCache overview;
    std::vector<projectOps::GraphRect> containmentLayout;
    std::vector<projectOps::ContainmentPath> containmentPaths;
    unsigned containmentRevision = 0;
    int64_t containmentPid = 0;
    bool containmentFramework = false;
    int view = kStructureFiles;
    bool initialized = false, fit = true, fitAll = false;
    float zoom = 1, x = 0, y = 0;
    float canvasWidth = 0; // Refit when the canvas width changes (narrow <-> wide).
    float layoutWidth = 0;
    bool autoFit = true; // Cleared when the user pans or zooms.
    // Expanding or folding a file area keeps the clicked box where it was on screen
    // (same zoom) instead of refitting the whole graph.
    std::string anchorPath;
    float anchorX = 0, anchorY = 0;
    std::string selected;
    std::set<std::string> expanded;
    bool showFramework = false;
    int classLinks = 0; // Inheritance, Contains.
    bool classLinksDefaultDecided = false, classLinksUserPicked = false;
    // Resolve once from the first live graph; disconnected/retained data cannot decide it.
    void updateClassLinksDefault(const projectOps::MonitorSnapshot* monitor) {
        if (classLinksUserPicked || classLinksDefaultDecided || !monitor || !monitor->classGraphLive) return;
        classLinksDefaultDecided = true;
        if (!monitor->classGraph.contains.empty()) { classLinks = 1; fit = true; }
    }
    void pickClassLinks(int links) {
        classLinksUserPicked = true; // Clicking the current option also locks the choice.
        if (classLinks != links) fit = true;
        classLinks = links;
    }
    bool allLinks = false;
    std::set<std::string> collapsedFileAreas, knownFileAreas;
};
void structurePane(StructurePaneState& state, const projectOps::MonitorSnapshot* monitor,
    const projectOps::IncludeGraph& files, const std::map<std::string, std::vector<std::string>>& classFiles, const projectOps::ClassLifecycle& lifecycle, bool hasBuild,
    std::uint64_t sourceRevision, const projectOps::ClassSourceDetails& details, const std::vector<std::string>& addons,
    const std::function<void(const std::string&)>& selectNode,
    const std::function<void(const std::string&, int)>& openFile,
    const std::function<void(const std::string&)>& showProfiler);
}
