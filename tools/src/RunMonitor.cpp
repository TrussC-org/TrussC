#include "RunMonitor.h"
#include <impl/httplib.h>
#include <algorithm>
#include <cmath>

namespace projectOps {
using Json = nlohmann::json;
namespace {
std::optional<double> number(const Json& value, const char* key) {
    auto found = value.find(key);
    if (found == value.end() || !found->is_number()) return {};
    const double result = found->get<double>();
    return std::isfinite(result) ? std::optional<double>(result) : std::nullopt;
}
}
std::optional<double> monitorMemoryBytes(const Json& health, MonitorSnapshot::MemoryKind& kind) {
    auto positive = [&](const char* key) {
        auto value = number(health, key);
        return value && *value > 0 ? value : std::nullopt;
    };
    using Kind = MonitorSnapshot::MemoryKind;
    if (kind == Kind::Unknown) {
        if (auto value = positive("privateBytes")) { kind = Kind::Private; return value; }
        if (auto value = positive("rssBytes")) { kind = Kind::Rss; return value; }
        return {};
    }
    return positive(kind == Kind::Private ? "privateBytes" : "rssBytes");
}
void appendMonitorPoint(MonitorSeries& series, double time, std::optional<double> value) {
    series.push_back({time, value});
    while (!series.empty() && series.front().time < time - 120) series.pop_front();
}
std::optional<double> monitorGrowth(const MonitorSeries& series) {
    // A fact about sustained measured growth, not a leak diagnosis. Require
    // at least a minute of consecutive samples and rising 20-second averages.
    if (series.empty() || series.back().time - series.front().time < 60) return {};
    double sums[3] = {}, counts[3] = {};
    const double end = series.back().time;
    for (const auto& point : series) {
        if (point.time < end - 60) continue;
        if (!point.value) return {};
        const int bucket = (std::min)(2, int((point.time - (end - 60)) / 20));
        sums[bucket] += *point.value;
        counts[bucket]++;
    }
    for (int i = 0; i < 3; ++i) {
        if (counts[i] == 0) return {};
        sums[i] /= counts[i];
    }
    if (sums[1] <= sums[0] || sums[2] <= sums[1]) return {};
    return (sums[2] - sums[0]) * 1.5;
}
RunMonitor::~RunMonitor() { finish(); }
int RunMonitor::choosePort() {
    httplib::Server reservation;
    const int port = reservation.bind_to_any_port("127.0.0.1");
    reservation.stop();
    return port;
}
void RunMonitor::start(int64_t pid, int port, const std::string& token) {
    pid_ = pid;
    port_ = port;
    token_ = token;
    worker_ = std::thread([this] { poll(); });
}
void RunMonitor::finish() {
    done_ = true;
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
    std::lock_guard lock(dataMutex_);
    data_.state = MonitorSnapshot::State::Exited;
}
MonitorSnapshot RunMonitor::snapshot() const {
    std::lock_guard lock(dataMutex_);
    return data_;
}
Json RunMonitor::call(const char* name) {
    if (port_ <= 0) return {};
    httplib::Client client("127.0.0.1", port_);
    client.set_connection_timeout(0, 250000);
    client.set_read_timeout(0, 750000);
    client.set_write_timeout(0, 750000);
    client.set_max_timeout(1000);
    const Json request = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {{"name", name}, {"arguments", Json::object()}}}};
    auto response = client.Post("/mcp", {{"Authorization", "Bearer " + token_}}, request.dump(), "application/json");
    if (!response || response->status != 200) return {};
    try {
        const auto reply = Json::parse(response->body);
        if (reply.value("id", 0) != 1 || reply.contains("error")) return {};
        const auto& result = reply.at("result");
        if (result.value("isError", false)) return {};
        return Json::parse(result.at("content").at(0).at("text").get<std::string>());
    } catch (const Json::exception&) { return {}; }
}
bool RunMonitor::health(double time) {
    const auto result = call("tc_get_health");
    const auto pid = number(result, "pid");
    verified_ = pid && *pid == pid_;
    auto fps = verified_ ? number(result, "fps") : std::nullopt;
    std::lock_guard lock(dataMutex_);
    auto memory = verified_ ? monitorMemoryBytes(result, data_.memoryKind) : std::nullopt;
    if (memory) *memory /= 1024 * 1024;
    data_.elapsed = time;
    data_.state = verified_ && memory && fps ? MonitorSnapshot::State::Connected : MonitorSnapshot::State::Unavailable;
    appendMonitorPoint(data_.memory, time, memory);
    appendMonitorPoint(data_.fps, time, fps);
    data_.queue = verified_ ? number(result, "mainQueuePending") : std::nullopt;
    if (memory) {
        if (!data_.firstMemory) data_.firstMemory = memory;
        data_.lastMemory = memory;
    }
    if (fps) data_.lowestFps = data_.lowestFps ? (std::min)(*fps, *data_.lowestFps) : *fps;
    if (verified_ && memory && fps) data_.lastSample = time;
    return verified_;
}
bool RunMonitor::quit() {
    std::lock_guard lock(requestMutex_);
    // Recheck identity immediately before controlling the endpoint.
    if (done_ || !health(snapshot().elapsed)) return false;
    const auto result = call("tc_quit");
    return result.is_object() && !result.contains("error");
}
void RunMonitor::poll() {
    const auto started = std::chrono::steady_clock::now();
    auto nextHealth = started;
    while (!done_) {
        const auto now = std::chrono::steady_clock::now();
        const double time = std::chrono::duration<double>(now - started).count();
        {
            std::lock_guard requestLock(requestMutex_);
            if (done_) break;
            const bool connected = health(time);
            {
                const auto status = connected ? call("tc_get_status") : Json{};
                std::lock_guard dataLock(dataMutex_);
                data_.values = Json::array();
                std::map<std::string, double> samples;
                if (status.is_object() && status.contains("values") && status["values"].is_array()) {
                    for (const auto& entry : status["values"]) {
                        if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string()) continue;
                        if (!entry.contains("mode") || !entry["mode"].is_string()) continue;
                        if (entry["mode"] == "graph") {
                            if (auto value = number(entry, "value")) samples[entry["name"].get<std::string>()] = *value;
                        } else data_.values.push_back(entry);
                    }
                }
                for (const auto& [name, value] : samples) {
                    (void)value;
                    data_.graphs.try_emplace(name);
                }
                for (auto it = data_.graphs.begin(); it != data_.graphs.end();) {
                    auto found = samples.find(it->first);
                    auto& series = it->second;
                    appendMonitorPoint(series, time, found == samples.end() ? std::nullopt : std::optional<double>(found->second));
                    if (std::none_of(series.begin(), series.end(), [](const MonitorPoint& point) { return point.value.has_value(); }))
                        it = data_.graphs.erase(it);
                    else ++it;
                }
            }
        }
        nextHealth += std::chrono::seconds(1);
        if (nextHealth < std::chrono::steady_clock::now()) nextHealth = std::chrono::steady_clock::now();
        std::unique_lock waitLock(waitMutex_);
        wake_.wait_until(waitLock, nextHealth, [this] { return done_.load(); });
    }
}
}
