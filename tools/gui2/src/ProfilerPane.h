#pragma once
#include "../../src/RunMonitor.h"
#include <set>
namespace gui2 {
struct ProfilerPaneState {
    int window = 5;
    int view = 2; // 0 Nodes, 1 Classes, 2 Callstack
    int phase = 0;
    int codeFilter = 1;
    std::optional<unsigned> callTreeRevision;
    int callTreeFilter = -1;
    std::string callTreeExecutable;
    std::vector<projectOps::ProfileRow> callTree;
    std::string typeFilter, selected;
    std::set<std::string> expandedClasses, expandedMethods;
};
void profilerPane(ProfilerPaneState& state, projectOps::RunMonitor* monitor, bool supportedTarget, const std::string& executable);
}
