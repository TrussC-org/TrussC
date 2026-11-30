#pragma once
#include <nlohmann/json.hpp>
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
struct MonitorSnapshot {
    enum class State { Connecting, Connected, Unavailable, Exited };
    enum class MemoryKind { Unknown, Private, Rss };
    State state = State::Connecting;
    MemoryKind memoryKind = MemoryKind::Unknown;
    MonitorSeries memory, fps;
    std::map<std::string, MonitorSeries> graphs;
    nlohmann::json values = nlohmann::json::array();
    std::optional<double> queue, firstMemory, lastMemory, lowestFps, lastSample;
    double elapsed = 0;
};
class RunMonitor {
public:
    ~RunMonitor();
    static int choosePort();
    void start(int64_t pid, int port, const std::string& token);
    void finish();
    bool quit(); // Serialized with polling; bounded, worker-thread use only.
    MonitorSnapshot snapshot() const;
private:
    nlohmann::json call(const char* name);
    bool health(double time);
    void poll();
    mutable std::mutex dataMutex_;
    std::mutex requestMutex_, waitMutex_;
    std::condition_variable wake_;
    std::atomic<bool> done_{false};
    std::thread worker_;
    MonitorSnapshot data_;
    int64_t pid_ = 0;
    int port_ = 0;
    std::string token_;
    bool verified_ = false;
};
// Pure history operations also used by headless tests.
std::optional<double> monitorMemoryBytes(const nlohmann::json& health, MonitorSnapshot::MemoryKind& kind);
void appendMonitorPoint(MonitorSeries& series, double time, std::optional<double> value);
std::optional<double> monitorGrowth(const MonitorSeries& series);
}
