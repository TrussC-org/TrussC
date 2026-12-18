#pragma once
#include <nlohmann/json.hpp>
#include "RunProfile.h"
#include "AddressSymbolizer.h"
#include "ClassGraph.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace projectOps {
// Internal owned-child MCP monitor. HTTP and snapshots never run on the UI thread.
struct MonitorPoint { double time; std::optional<double> value; };
using MonitorSeries = std::deque<MonitorPoint>;
struct MemoryBucket { double start = 0, sum = 0, timeSum = 0; int count = 0; double first = 0; };
struct MemoryHistory {
    MonitorSeries raw;
    std::deque<MemoryBucket> buckets;
    std::optional<double> firstSample, availableMB;
};
// Average fps for the run summary. Left out: samples in the first 2 s after the
// first fps sample (startup), samples without maxFrameMs once the app has
// reported it (minimized or otherwise suspended), and the single lowest sample
// (e.g. the poll after a Windows window drag, which blocks the main thread).
struct FpsAverage {
    static constexpr double startupSeconds = 2.0;
    double sum = 0, lowest = 0;
    int count = 0;
    std::optional<double> firstSampleTime;
    bool frameTimeSeen = false;
    void add(double time, std::optional<double> fps, bool hasMaxFrame);
    std::optional<double> value() const; // nullopt: no valid sample
};
struct MemoryGrowthAlert { double windowMinutes, riseMB, mbPerMinute; std::optional<double> hoursToExhaust; };
struct MonitorSnapshot {
    enum class State { Connecting, Connected, Unavailable, Exited };
    enum class MemoryKind { Unknown, Private, Rss };
    int64_t pid = 0;
    State state = State::Connecting;
    MemoryKind memoryKind = MemoryKind::Unknown;
    MonitorSeries cpu, memory, fps;
    // CPU % of each thread (OS thread id), drawn faintly under the process total.
    std::map<uint64_t, MonitorSeries> cpuThreads;
    bool cpuSeen = false;
    std::optional<double> maxFrameMs;
    std::optional<MemoryGrowthAlert> memoryGrowth;
    std::map<std::string, MonitorSeries> graphs;
    nlohmann::json values = nlohmann::json::array();
    std::optional<double> queue, firstMemory, lastMemory, averageFps, lastSample;
    // Mean measured fps over the profile's range: profile ms/frame divide by it (the whole-run
    // average drifts when the window was covered or the frame rate changed earlier).
    std::optional<double> profileFps;
    std::optional<double> frameFps() const { return profileFps ? profileFps : averageFps; }
    double elapsed = 0;
    ProfileView profile;
    std::vector<ProfileRow> profileTree;
    std::map<std::string, ProfileView> profileThreadViews;
    bool profileStoppedUnexpectedly = false;
    bool profileUnsupported = false;
    std::string profileMessage; // the app's reason when the profiler is unavailable
    unsigned profileRevision = 0;
    bool profileLastRun = false;
    ClassGraph classGraph, classGraphFramework;
    std::shared_ptr<const StructureTree> structureTree;
    unsigned classGraphRevision = 0;
    bool classGraphLive = false, classGraphUnsupported = false;
};
class RunMonitor {
public:
    ~RunMonitor();
    static int choosePort();
    void start(int64_t pid, int port, const std::string& token);
    void finish();
    bool quit(); // Serialized with polling; bounded, worker-thread use only.
    std::shared_ptr<const MonitorSnapshot> snapshot() const;
    bool profileRunning() const;
    void profileAction(const std::string& action);
    void profileVisible(bool visible, int seconds, bool lifecycle = false);
    void profileTreeVisible(bool visible);
    void profileThreadTrees(std::vector<std::string> ids);
    void structureVisible(bool visible);
    void selectProfileNode(const std::string& id);
    // One tool call outside the poll loop (trusscli profile --json). Serialized with polling.
    nlohmann::json callTool(const char* name, const nlohmann::json& arguments = nlohmann::json::object(), bool* toolError = nullptr, nlohmann::json* errorBody = nullptr);
private:
    nlohmann::json call(const char* name, const nlohmann::json& arguments = nlohmann::json::object(), bool* toolError = nullptr, nlohmann::json* errorBody = nullptr);
    bool health(double time);
    void poll();
    mutable std::mutex dataMutex_;
    std::mutex requestMutex_, waitMutex_;
    std::condition_variable wake_;
    std::atomic<bool> done_{false};
    std::thread worker_;
    MonitorSnapshot data_; // Mutable polling state, never exposed to readers.
    std::shared_ptr<const MonitorSnapshot> published_ = std::make_shared<const MonitorSnapshot>();
    void publishLocked(); // Caller holds dataMutex_.
    AddressSymbolizer symbolizer_;
    MemoryHistory memoryHistory_;
    FpsAverage fpsAverage_;
    struct CpuReading { double time, seconds; };
    std::optional<CpuReading> lastCpu_;
    std::map<uint64_t, double> lastThreadCpu_; // seconds at lastCpu_->time
    int64_t pid_ = 0;
    int port_ = 0;
    std::string token_;
    bool verified_ = false;
    bool profileVisible_ = false;
    bool profileLifecycle_ = false;
    bool profileTreeVisible_ = false;
    std::vector<std::string> profileThreadIds_;
    bool structureVisible_ = false;
    unsigned structureVisibilityRevision_ = 0;
    std::atomic<bool> requested_{false};
    int profileSeconds_ = 5;
    std::deque<std::string> profileActions_, nodeSelections_;
};
// Pure history operations also used by headless tests.
std::optional<double> monitorMemoryBytes(const nlohmann::json& health, MonitorSnapshot::MemoryKind& kind);
void appendMonitorPoint(MonitorSeries& series, double time, std::optional<double> value);
std::optional<double> recentAverage(const MonitorSeries& series, double seconds);
void appendMemoryHistory(MemoryHistory& history, double time, std::optional<double> value);
std::optional<MemoryGrowthAlert> monitorGrowthAlert(const MemoryHistory& history, double now);
std::optional<double> availablePhysicalMB();
}
