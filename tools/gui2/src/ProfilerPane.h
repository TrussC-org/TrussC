#pragma once
#include "../../src/RunMonitor.h"
namespace gui2 {
struct ProfilerPaneState {
    int window = 5;
    int view = 1;
    int phase = 0;
    std::string typeFilter, selected;
};
void profilerPane(ProfilerPaneState& state, projectOps::RunMonitor* monitor, bool supportedTarget, const std::string& executable);
}
