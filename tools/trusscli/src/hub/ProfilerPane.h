#pragma once
#include "../RunMonitor.h"
#include <set>
#include <functional>
namespace gui2 {
struct ProfilerPaneState {
    int window = 5;
    int view = 2; // 0 Nodes, 1 Classes, 2 Callstack
    int phase = 0;
    int codeFilter = 1;
    bool showSelf = false;  // Self column (Nodes, Callstack): off by default, right-click the header to show it
    bool showParent = false;  // Parent % column (all views): off by default, right-click the header to show it
    std::optional<unsigned> callTreeRevision;
    int callTreeFilter = -1;
    std::string callTreeExecutable;
    std::vector<projectOps::ProfileRow> callTree;
    double callTreeIdle = 0;  // wait samples in the whole tree (the Callstack % leaves them out)
    struct ThreadTree {
        std::optional<unsigned> revision;
        int filter = -1;
        std::string executable;
        std::vector<projectOps::ProfileRow> roots;
    };
    std::map<std::string, ThreadTree> threadTrees;
    std::vector<std::string> openThreads;
    std::vector<std::string> threadOrder;   // thread rows keep their place across refreshes
    std::set<std::string> loudThreads;      // shown outside "+N quiet threads" (hysteresis)
    std::string typeFilter, selected;
    std::set<std::string> expandedClasses, expandedMethods;
};
// Shared by the pane button and the Hub shortcut; never start an unavailable run.
inline void toggleProfiler(ProfilerPaneState& state, projectOps::RunMonitor* monitor,
    const projectOps::MonitorSnapshot* snapshot, bool supportedTarget) {
    if (!monitor || !snapshot || !supportedTarget || snapshot->profileUnsupported ||
        snapshot->state != projectOps::MonitorSnapshot::State::Connected) return;
    const bool running = !snapshot->profileLastRun && snapshot->profile.running.value_or(false);
    if (!running) state.threadOrder.clear();
    monitor->profileAction(running ? "stop" : "start");
}
struct SourceOpenRequest {
    std::vector<std::string> files;
    std::string address;
    std::string module;  // with the address: a hot reload can reuse an address in a new guest copy
    int64_t pid = 0;
};
using SourceLocations = std::vector<std::pair<std::string, int>>;
struct ProfilerSourceContext {
    const std::map<std::string, std::vector<std::string>>* classFiles = nullptr;
    std::string openLabel;
    // nullopt while background resolution is pending; empty means no source.
    std::function<std::optional<SourceLocations>(SourceOpenRequest)> resolve;
    std::function<void(const SourceLocations&)> open;
};
void profilerPane(ProfilerPaneState& state, projectOps::RunMonitor* monitor, const projectOps::MonitorSnapshot* frameSnapshot, bool supportedTarget, const std::string& executable, const ProfilerSourceContext& source);
}
