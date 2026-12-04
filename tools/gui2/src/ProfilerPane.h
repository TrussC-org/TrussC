#pragma once
#include "../../src/RunMonitor.h"
#include <set>
namespace gui2 {
struct ProfilerPaneState {
    int window = 5;
    int view = 1;
    int phase = 0;
    int codeFilter = 0;
    std::string typeFilter, selected;
    std::set<std::string> expandedClasses, expandedMethods;
};
void profilerPane(ProfilerPaneState& state, projectOps::RunMonitor* monitor, bool supportedTarget, const std::string& executable);
}
