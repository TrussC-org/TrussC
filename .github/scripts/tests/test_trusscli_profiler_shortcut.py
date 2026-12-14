"""Compile the Hub's actual profiler control logic without a display or MCP server."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class ProfilerShortcut(unittest.TestCase):
    @unittest.skipIf(shutil.which(os.environ.get("CXX", "c++")) is None, "needs C++ compiler")
    def test_toggle_and_indicator(self):
        header = (ROOT / "tools/trusscli/src/hub/ProfilerPane.h").read_text(encoding="utf-8")
        toggle = header[header.index("inline void toggleProfiler("):header.index("struct SourceOpenRequest")]
        hub = (ROOT / "tools/trusscli/src/hub/main.cpp").read_text(encoding="utf-8")
        clock = hub[hub.index("    std::optional<Clock::time_point> profilingStarted;"):hub.index("    Clock::time_point lastDraw")]
        pane = (ROOT / "tools/trusscli/src/hub/ProfilerPane.cpp").read_text(encoding="utf-8")
        self.assertIn("toggleProfiler(state, monitor, frameSnapshot, supportedTarget)", pane)
        self.assertIn("ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_I, flags) && monitor && operation.valid()", hub)
        source = r'''
#include <cassert>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <vector>
namespace projectOps {
struct MonitorSnapshot {
    enum class State { Connecting, Connected, Unavailable, Exited };
    State state = State::Connecting;
    bool profileUnsupported = false, profileLastRun = false;
    struct { std::optional<bool> running; } profile;
};
struct RunMonitor {
    std::vector<std::string> actions;
    void profileAction(const std::string& action) { actions.push_back(action); }
};
}
struct ProfilerPaneState { std::vector<std::string> threadOrder; };
''' + toggle + r'''
struct Indicator {
    using Clock = std::chrono::steady_clock;
    std::shared_ptr<projectOps::RunMonitor> runMonitor;
    std::shared_ptr<projectOps::MonitorSnapshot> frameMonitor;
    const projectOps::RunMonitor* observedMonitor = nullptr;
''' + clock + r'''
};
int main() {
    using namespace projectOps;
    RunMonitor monitor;
    MonitorSnapshot snapshot;
    ProfilerPaneState pane;
    pane.threadOrder = {"thread"};
    toggleProfiler(pane, nullptr, &snapshot, true);
    toggleProfiler(pane, &monitor, nullptr, true);
    for (auto state : {MonitorSnapshot::State::Connecting, MonitorSnapshot::State::Unavailable, MonitorSnapshot::State::Exited}) {
        snapshot.state = state;
        toggleProfiler(pane, &monitor, &snapshot, true);
    }
    snapshot.state = MonitorSnapshot::State::Connected;
    toggleProfiler(pane, &monitor, &snapshot, false);
    snapshot.profileUnsupported = true;
    toggleProfiler(pane, &monitor, &snapshot, true);
    assert(monitor.actions.empty() && pane.threadOrder.size() == 1);
    snapshot.profileUnsupported = false;
    toggleProfiler(pane, &monitor, &snapshot, true);
    assert(monitor.actions == std::vector<std::string>{"start"});
    assert(pane.threadOrder.empty());
    snapshot.profile.running = true;
    pane.threadOrder = {"thread"};
    toggleProfiler(pane, &monitor, &snapshot, true);
    assert(monitor.actions.back() == "stop" && pane.threadOrder.size() == 1);
    snapshot.profileLastRun = true;
    toggleProfiler(pane, &monitor, &snapshot, true);
    assert(monitor.actions.back() == "start" && pane.threadOrder.empty());
    snapshot.profileLastRun = false;
    snapshot.profile.running = false;
    toggleProfiler(pane, &monitor, &snapshot, true);
    assert(monitor.actions.back() == "start");

    Indicator indicator;
    const Indicator::Clock::time_point start{};
    indicator.updateProfilingIndicator(start);
    assert(!indicator.profilingStarted);
    indicator.runMonitor = std::make_shared<RunMonitor>();
    indicator.frameMonitor = std::make_shared<MonitorSnapshot>(snapshot);
    indicator.observedMonitor = indicator.runMonitor.get();
    indicator.updateProfilingIndicator(start);
    assert(!indicator.profilingStarted);
    indicator.frameMonitor->profile.running = true;
    indicator.updateProfilingIndicator(start);
    assert(indicator.profilingStarted && indicator.profilingSeconds == 0);
    indicator.updateProfilingIndicator(start + std::chrono::milliseconds(12999));
    assert(indicator.profilingSeconds == 12);
    indicator.updateProfilingIndicator(start + std::chrono::seconds(65));
    assert(indicator.profilingSeconds == 65); // not the profiler's trailing 5/30 s window
    indicator.frameMonitor->profile.running = false;
    indicator.updateProfilingIndicator(start + std::chrono::seconds(66));
    assert(!indicator.profilingStarted && indicator.profilingSeconds == 0);
    indicator.frameMonitor->profile.running = true;
    indicator.updateProfilingIndicator(start + std::chrono::seconds(70));
    assert(indicator.profilingStarted && indicator.profilingSeconds == 0);
    indicator.runMonitor = std::make_shared<RunMonitor>();
    indicator.updateProfilingIndicator(start + std::chrono::seconds(90));
    assert(indicator.profilingSeconds == 0); // next run cannot inherit the previous clock
    indicator.observedMonitor = indicator.runMonitor.get();
    indicator.frameMonitor->profileLastRun = true;
    indicator.updateProfilingIndicator(start + std::chrono::seconds(91));
    assert(!indicator.profilingStarted);
    indicator.frameMonitor->profileLastRun = false;
    for (auto state : {MonitorSnapshot::State::Connecting, MonitorSnapshot::State::Unavailable, MonitorSnapshot::State::Exited}) {
        indicator.frameMonitor->state = state;
        indicator.updateProfilingIndicator(start + std::chrono::seconds(92));
        assert(!indicator.profilingStarted);
    }
}
'''
        with tempfile.TemporaryDirectory(prefix="profiler-shortcut-") as directory:
            cpp = Path(directory) / "test.cpp"
            binary = Path(directory) / "test"
            cpp.write_text(source, encoding="utf-8")
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror", str(cpp), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
