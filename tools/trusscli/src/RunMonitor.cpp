#include "RunMonitor.h"
#include <string_view>
#include <impl/httplib.h>
#include <algorithm>
#include <cmath>
#include <array>
#include <fstream>
#include <functional>
#if defined(__APPLE__)
#include <mach/mach.h>
#elif defined(_WIN32)
#include <windows.h>
#endif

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
void FpsAverage::add(double time, std::optional<double> fps, bool hasMaxFrame) {
    if (!fps) return;
    if (hasMaxFrame) frameTimeSeen = true;
    if (!firstSampleTime) firstSampleTime = time;
    if (time - *firstSampleTime < startupSeconds) return;
    if (frameTimeSeen && !hasMaxFrame) return;
    lowest = count ? (std::min)(lowest, *fps) : *fps;
    sum += *fps;
    ++count;
}
std::optional<double> FpsAverage::value() const {
    // Dropping the lowest needs enough samples left to stay an average.
    if (count >= 3) return (sum - lowest) / (count - 1);
    if (count > 0) return sum / count;
    return std::nullopt;
}
void appendMonitorPoint(MonitorSeries& series, double time, std::optional<double> value) {
    series.push_back({time, value});
    while (!series.empty() && series.front().time < time - 120) series.pop_front();
}
std::optional<double> recentAverage(const MonitorSeries& series, double seconds) {
    if (series.empty() || !(seconds > 0)) return {};
    const double from = series.back().time - seconds;
    double sum = 0;
    int count = 0;
    for (auto it = series.rbegin(); it != series.rend() && it->time >= from; ++it)
        if (it->value && std::isfinite(*it->value)) { sum += *it->value; ++count; }
    if (!count) return {};
    return sum / count;
}
void appendMemoryHistory(MemoryHistory& history, double time, std::optional<double> value) {
    if (!history.firstSample) history.firstSample = time;
    appendMonitorPoint(history.raw, time, value);
    const double start = std::floor(time / 10) * 10;
    if (history.buckets.empty() || history.buckets.back().start != start)
        history.buckets.push_back({start, 0, 0, 0, 0});
    auto& bucket = history.buckets.back();
    if (value && std::isfinite(*value)) {
        if (!bucket.count) bucket.first = time;
        bucket.sum += *value; bucket.timeSum += time; ++bucket.count;
    }
    while (!history.buckets.empty() && history.buckets.front().start < time - 3910)
        history.buckets.pop_front();
}
std::optional<MemoryGrowthAlert> monitorGrowthAlert(const MemoryHistory& history, double now) {
    struct Rule { double seconds, minimumRise; };
    constexpr Rule rules[] = {{60, 100}, {600, 400}, {3600, 1024}};
    if (!history.firstSample) return {};
    for (const auto& rule : rules) {
        const double start = now - rule.seconds;
        if (start < *history.firstSample + 60) continue;
        double sx = 0, sy = 0, sxx = 0, syy = 0, sxy = 0, weight = 0;
        double first = now + 1;
        std::array<double, 12> sums{}, counts{};
        auto add = [&](double t, double v, double n, double earliest) {
            if (t < start || t > now) return;
            first = (std::min)(first, earliest);
            const double x = t - start;
            sx += n*x; sy += n*v; sxx += n*x*x; syy += n*v*v; sxy += n*x*v; weight += n;
            const int i = (std::min)(11, int(x * 12 / rule.seconds));
            sums[i] += n*v; counts[i] += n;
        };
        if (rule.seconds == 60) {
            for (const auto& p : history.raw) if (p.value) add(p.time, *p.value, 1, p.time);
        } else {
            // Only complete, wholly contained buckets participate; no gap is interpolated.
            for (const auto& b : history.buckets) {
                if (b.count && b.start >= start && b.start + 10 <= now)
                    add(b.timeSum / b.count, b.sum / b.count, b.count, b.first);
            }
        }
        if (first > start + rule.seconds * .05 || weight < rule.seconds * .8) continue;
        int increasing = 0; bool complete = true;
        for (int i = 0; i < 12; ++i) {
            if (!counts[i]) { complete = false; break; }
            if (i && sums[i]/counts[i] > sums[i-1]/counts[i-1]) ++increasing;
        }
        if (!complete || increasing < 8) continue;
        const double xx = sxx - sx*sx/weight, yy = syy - sy*sy/weight, xy = sxy - sx*sy/weight;
        if (xx <= 0 || yy <= 0 || xy <= 0 || xy*xy/(xx*yy) < .8) continue;
        const double rise = xy/xx * rule.seconds;
        if (rise < rule.minimumRise) continue;
        MemoryGrowthAlert result{rule.seconds/60, rise, rise*60/rule.seconds, {}};
        if (history.availableMB && *history.availableMB >= 0)
            result.hoursToExhaust = *history.availableMB / (result.mbPerMinute * 60);
        return result;
    }
    return {};
}
std::optional<double> availablePhysicalMB() {
#if defined(__APPLE__)
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_statistics64_data_t stats{};
    const host_t host = mach_host_self();
    vm_size_t pageSize = 0;
    const auto pageResult = host_page_size(host, &pageSize);
    const auto result = host_statistics64(host, HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&stats), &count);
    mach_port_deallocate(mach_task_self(), host);
    if (pageResult != KERN_SUCCESS || result != KERN_SUCCESS) return {};
    return (double(stats.free_count) + stats.inactive_count + stats.purgeable_count) * pageSize / (1024.0 * 1024.0);
#elif defined(_WIN32)
    MEMORYSTATUSEX status{}; status.dwLength = sizeof(status);
    if (!GlobalMemoryStatusEx(&status)) return {};
    return double(status.ullAvailPhys) / (1024.0 * 1024.0);
#elif defined(__linux__)
    std::ifstream file("/proc/meminfo");
    std::string key, unit; double value;
    while (file >> key >> value >> unit) if (key == "MemAvailable:") return value / 1024.0;
    return {};
#else
    return {};
#endif
}
RunMonitor::~RunMonitor() { finish(); }
int RunMonitor::choosePort() {
    httplib::Server reservation;
    const int port = reservation.bind_to_any_port("127.0.0.1");
    reservation.stop();
    return port;
}
void RunMonitor::start(int64_t pid, int port, const std::string& token) {
    {
        std::lock_guard lock(dataMutex_);
        auto profile = std::move(data_.profile);
        auto profileTree = std::move(data_.profileTree);
        const auto profileRevision = data_.profileRevision;
        data_ = MonitorSnapshot{};
        data_.pid = pid;
        data_.profile = std::move(profile);
        data_.profileTree = std::move(profileTree);
        data_.profileRevision = profileRevision;
        data_.profileLastRun = data_.profile.samples.value_or(0) > 0;
        memoryHistory_ = MemoryHistory{};
        lastCpu_.reset();
        lastThreadCpu_.clear();
        publishLocked();
    }
    done_ = false;
    verified_ = false;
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
    data_.classGraphLive = false;
    publishLocked();
}
void RunMonitor::publishLocked() {
    // One owning copy per completed poll; UI readers only copy the shared pointer.
    published_ = std::make_shared<const MonitorSnapshot>(data_);
}
std::shared_ptr<const MonitorSnapshot> RunMonitor::snapshot() const {
    std::lock_guard lock(dataMutex_);
    return published_;
}
bool RunMonitor::profileRunning() const {
    std::lock_guard lock(dataMutex_);
    return published_->profile.running.value_or(false);
}
Json RunMonitor::call(const char* name, const Json& arguments, bool* toolError, Json* errorBody) {
    if (toolError) *toolError = false;
    if (errorBody) *errorBody = Json{};
    if (port_ <= 0) return {};
    httplib::Client client("127.0.0.1", port_);
    client.set_connection_timeout(0, 250000);
    client.set_write_timeout(0, 750000);
    // Profile reads aggregate off the app's main thread and can take seconds on large
    // windows (call trees); everything else answers within a frame.
    if (std::string_view(name) == "tc_get_profile") {
        client.set_read_timeout(6, 0);
        client.set_max_timeout(6000);
    } else {
        client.set_read_timeout(0, 750000);
        client.set_max_timeout(1000);
    }
    const Json request = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {{"name", name}, {"arguments", arguments}}}};
    // A token-less dev build (not launched by trusscli, see `profile --port`) gets no header:
    // httplib refuses the trailing space of an empty "Bearer " value.
    httplib::Headers headers;
    if (!token_.empty()) headers.emplace("Authorization", "Bearer " + token_);
    auto response = client.Post("/mcp", headers, request.dump(), "application/json");
    if (!response || response->status != 200) return {};
    try {
        const auto reply = Json::parse(response->body);
        if (reply.value("id", 0) != 1) return {};
        if (reply.contains("error")) {
            if (toolError) *toolError = true;
            return {};
        }
        const auto& result = reply.at("result");
        if (result.value("isError", false)) {
            if (toolError) *toolError = true;
            // Errors carry {status, message, ...} in the same text content.
            if (errorBody) {
                try { *errorBody = Json::parse(result.at("content").at(0).at("text").get<std::string>()); }
                catch (const Json::exception&) {}
            }
            return {};
        }
        return Json::parse(result.at("content").at(0).at("text").get<std::string>());
    } catch (const Json::exception&) { return {}; }
}
Json RunMonitor::callTool(const char* name, const Json& arguments, bool* toolError, Json* errorBody) {
    std::lock_guard lock(requestMutex_);
    return call(name, arguments, toolError, errorBody);
}
void RunMonitor::profileAction(const std::string& action) {
    if (action != "start" && action != "stop" && action != "reset") return;
    std::lock_guard lock(dataMutex_);
    if (action == "start" || action == "stop") {
        // Starting the profiler loads symbols and sample buffers (about 100 MB on
        // Windows), and stopping frees them: a step, not a leak. Growth is judged
        // again from here on, so the step never reads as steady growth.
        memoryHistory_ = MemoryHistory{{}, {}, {}, memoryHistory_.availableMB};
        data_.memoryGrowth.reset();
    }
    if (action == "start" || action == "reset") {
        data_.profileStoppedUnexpectedly = false;
        data_.profileThreadViews.clear();
    }
    if (action == "start") {
        data_.profile = {};
        data_.profileTree.clear();
        data_.profileLastRun = false;
    }
    if (action == "reset") {
        data_.profile.callTree.clear();
        data_.profile.hasCallTree = false;
    }
    publishLocked();
    profileActions_.push_back(action);
    wake_.notify_all();
}
void RunMonitor::profileVisible(bool visible, int seconds, bool lifecycle) {
    std::lock_guard lock(dataMutex_);
    profileVisible_ = visible;
    profileLifecycle_ = visible && lifecycle;
    const int range = seconds == 0 ? 30 : seconds;
    if ((profileTreeVisible_ || !profileThreadIds_.empty()) && profileSeconds_ != range) {
        profileActions_.push_back("read");
        requested_ = true;
        wake_.notify_all();
    }
    profileSeconds_ = range;
}
void RunMonitor::profileTreeVisible(bool visible) {
    std::lock_guard lock(dataMutex_);
    if (visible && !profileTreeVisible_) {
        profileActions_.push_back("read");
        requested_ = true;
        wake_.notify_all();
    }
    profileTreeVisible_ = visible;
}
void RunMonitor::profileThreadTrees(std::vector<std::string> ids) {
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    std::lock_guard lock(dataMutex_);
    if (ids == profileThreadIds_) return;
    if (std::any_of(ids.begin(), ids.end(), [&](const auto& id) {
        return std::find(profileThreadIds_.begin(), profileThreadIds_.end(), id) == profileThreadIds_.end();
    })) profileActions_.push_back("read");
    profileThreadIds_ = std::move(ids);
    requested_ = true;
    wake_.notify_all();
}
void RunMonitor::structureVisible(bool visible) {
    std::lock_guard lock(dataMutex_);
    if (structureVisible_ == visible) return;
    structureVisible_ = visible;
    ++structureVisibilityRevision_;
    requested_ = true;
    wake_.notify_all();
}
void RunMonitor::selectProfileNode(const std::string& id) {
    std::lock_guard lock(dataMutex_);
    nodeSelections_.push_back(id);
    wake_.notify_all();
}
bool RunMonitor::health(double time) {
    // threads: per-thread CPU times (apps before it ignore the argument).
    const auto result = call("tc_get_health", {{"threads", true}});
    const auto pid = number(result, "pid");
    verified_ = pid && *pid == pid_;
    auto fps = verified_ ? number(result, "fps") : std::nullopt;
    std::lock_guard lock(dataMutex_);
    auto memory = verified_ ? monitorMemoryBytes(result, data_.memoryKind) : std::nullopt;
    if (memory) *memory /= 1024 * 1024;
    data_.elapsed = time;
    data_.state = verified_ && memory && fps ? MonitorSnapshot::State::Connected : MonitorSnapshot::State::Unavailable;
    // A freshly started app needs a moment for MCP to come up (and a second frame for fps).
    // Until the first full sample, no answer yet or our own app's partial answer reads as
    // connecting within the grace period; another process answering is unavailable at once.
    constexpr double connectGraceSeconds = 10.0;
    if (data_.state == MonitorSnapshot::State::Unavailable && !data_.lastSample && time < connectGraceSeconds &&
        (result.is_null() || verified_))
        data_.state = MonitorSnapshot::State::Connecting;
    appendMonitorPoint(data_.memory, time, memory);
    appendMemoryHistory(memoryHistory_, time, memory);
    data_.memoryGrowth = monitorGrowthAlert(memoryHistory_, time);
    appendMonitorPoint(data_.fps, time, fps);
    // The app reports its total CPU time; the change since the last poll over the
    // time between them is the CPU percentage (100 per busy core).
    std::optional<double> cpu;
    std::map<uint64_t, double> threadPercent;
    if (const auto cpuSeconds = verified_ ? number(result, "cpuSeconds") : std::nullopt) {
        const bool interval = lastCpu_ && time > lastCpu_->time;
        if (interval && *cpuSeconds >= lastCpu_->seconds)
            cpu = (*cpuSeconds - lastCpu_->seconds) / (time - lastCpu_->time) * 100;
        std::map<uint64_t, double> threadSeconds;
        if (result.contains("threadCpuSeconds") && result["threadCpuSeconds"].is_array()) {
            for (const auto& thread : result["threadCpuSeconds"]) {
                if (!thread.is_object() || !thread.contains("id") || !thread["id"].is_number_unsigned()) continue;
                const auto seconds = number(thread, "cpuSeconds");
                if (!seconds) continue;
                const auto id = thread["id"].get<uint64_t>();
                threadSeconds[id] = *seconds;
                // A thread first seen in this poll has no interval yet.
                const auto last = lastThreadCpu_.find(id);
                if (interval && last != lastThreadCpu_.end() && *seconds >= last->second)
                    threadPercent[id] = (*seconds - last->second) / (time - lastCpu_->time) * 100;
            }
        }
        lastThreadCpu_ = std::move(threadSeconds);
        lastCpu_ = CpuReading{time, *cpuSeconds};
    } else {
        lastCpu_.reset();
        lastThreadCpu_.clear();
    }
    appendMonitorPoint(data_.cpu, time, cpu);
    for (const auto& [id, percent] : threadPercent) data_.cpuThreads.try_emplace(id);
    for (auto it = data_.cpuThreads.begin(); it != data_.cpuThreads.end();) {
        const auto found = threadPercent.find(it->first);
        appendMonitorPoint(it->second, time, found == threadPercent.end() ? std::nullopt : std::optional<double>(found->second));
        // A thread gone for the whole visible window drops out.
        if (std::none_of(it->second.begin(), it->second.end(), [](const MonitorPoint& point) { return point.value.has_value(); }))
            it = data_.cpuThreads.erase(it);
        else ++it;
    }
    if (cpu) data_.cpuSeen = true;
    data_.maxFrameMs = verified_ ? number(result, "maxFrameMs") : std::nullopt;
    data_.queue = verified_ ? number(result, "mainQueuePending") : std::nullopt;
    if (memory) {
        if (!data_.firstMemory) data_.firstMemory = memory;
        data_.lastMemory = memory;
    }
    fpsAverage_.add(time, fps, data_.maxFrameMs.has_value());
    data_.averageFps = fpsAverage_.value();
    data_.profileFps = recentAverage(data_.fps, data_.profile.seconds.value_or(5));
    if (verified_ && memory && fps) data_.lastSample = time;
    return verified_;
}
bool RunMonitor::quit() {
    std::lock_guard lock(requestMutex_);
    // Recheck identity immediately before controlling the endpoint.
    if (done_ || !health(snapshot()->elapsed)) return false;
    const auto result = call("tc_quit");
    return result.is_object() && !result.contains("error");
}
void RunMonitor::poll() {
    const auto started = std::chrono::steady_clock::now();
    auto nextHealth = started;
    auto nextMemoryRead = started;
    auto lastTree = started - std::chrono::seconds(5);
    std::vector<ProfileRow> tree;
    bool profileChecked = false;
    auto nextClasses = started;
    unsigned visibilityRevision = 0;
    bool observedRunning = false;
    std::string lastHubAction;
    while (!done_) {
        requested_ = false;
        const auto now = std::chrono::steady_clock::now();
        const double time = std::chrono::duration<double>(now - started).count();
        // Resolve pending names even after sampling stops. File checks and lookups
        // happen outside dataMutex_ so snapshot() on the UI thread stays quick.
        bool profileChanged = false;
        ProfileView pendingProfile;
        std::map<std::string, ProfileView> pendingThreadViews;
        unsigned pendingRevision;
        {
            std::lock_guard dataLock(dataMutex_);
            pendingProfile = data_.profile;
            pendingThreadViews = data_.profileThreadViews;
            pendingRevision = data_.profileRevision;
        }
        bool symbolsChanged = symbolizeProfile(pendingProfile, symbolizer_);
        for (auto& [id, view] : pendingThreadViews) {
            (void)id;
            symbolsChanged = symbolizeProfile(view, symbolizer_) || symbolsChanged;
        }
        if (symbolsChanged) {
            prepareLifecycleWeights(pendingProfile);
            std::lock_guard dataLock(dataMutex_);
            if (data_.profileRevision == pendingRevision) {
                data_.profile = std::move(pendingProfile);
                data_.profileThreadViews = std::move(pendingThreadViews);
                profileChanged = true;
            }
        }
        if (now >= nextMemoryRead) {
            auto available = availablePhysicalMB();
            std::lock_guard lock(dataMutex_);
            memoryHistory_.availableMB = available;
            nextMemoryRead = now + std::chrono::seconds(10);
        }
        {
            std::lock_guard requestLock(requestMutex_);
            if (done_) break;
            const bool connected = health(time);
            std::deque<std::string> actions, selections;
            bool visible = false;
            bool treeVisible = false;
            bool lifecycle = false;
            bool running = false;
            bool profileHasSamples = false;
            bool structure = false;
            bool unsupported = false;
            int seconds = 5;
            std::vector<std::string> threadIds;
            {
                std::lock_guard dataLock(dataMutex_);
                actions.swap(profileActions_);
                selections.swap(nodeSelections_);
                visible = profileVisible_;
                treeVisible = profileTreeVisible_;
                lifecycle = profileLifecycle_;
                threadIds = profileThreadIds_;
                profileChanged = std::erase_if(data_.profileThreadViews, [&](const auto& entry) {
                    return std::find(threadIds.begin(), threadIds.end(), entry.first) == threadIds.end();
                }) > 0 || profileChanged;
                structure = structureVisible_;
                unsupported = data_.classGraphUnsupported;
                data_.classGraphLive = connected && data_.classGraphLive;
                if (visibilityRevision != structureVisibilityRevision_) {
                    visibilityRevision = structureVisibilityRevision_;
                    nextClasses = now;
                }
                seconds = profileSeconds_;
                running = data_.profile.running.value_or(false);
                profileHasSamples = data_.profile.samples.value_or(0) > 0;
            }
            if (connected) {
                if (structure && !unsupported && now >= nextClasses) {
                    bool toolError = false;
                    // Read nesting as well as the catalog for live class containment.
                    const auto response = call("tc_get_node_tree", {{"depth", -1}, {"includeClasses", true}}, &toolError);
                    const bool missing = response.is_object() && (!response.contains("classes") || !response["classes"].is_array());
                    const bool rejected = response.is_object() && response.contains("status") && response["status"] == "error";
                    // Prepare replacements before taking the UI snapshot mutex.
                    ClassGraph graph, frameworkGraph;
                    std::shared_ptr<const StructureTree> tree;
                    if (!toolError && !missing && !rejected && response.is_object()) {
                        graph = parseClassGraph(response);
                        frameworkGraph = parseClassGraph(response, {true});
                        tree = parseStructureTree(response);
                    }
                    std::lock_guard dataLock(dataMutex_);
                    if (toolError || missing || rejected) {
                        data_.classGraphUnsupported = true;
                        data_.classGraphLive = false;
                        ++data_.classGraphRevision;
                    } else if (response.is_object()) {
                        data_.classGraph = std::move(graph);
                        data_.classGraphFramework = std::move(frameworkGraph);
                        data_.structureTree = std::move(tree);
                        data_.classGraphLive = true;
                        ++data_.classGraphRevision;
                    }
                    nextClasses = now + std::chrono::seconds(3);
                }
                for (const auto& selected : selections) {
                    try {
                        size_t used = 0;
                        const auto nodeId = std::stoull(selected, &used);
                        if (used == selected.size()) call("tc_select_node", {{"id", nodeId}});
                    } catch (const std::exception&) {}
                }
                if (visible && !profileChecked && actions.empty() && !profileHasSamples) actions.push_back("read");
                if (visible && running && profileChecked && actions.empty()) actions.push_back("read");
                for (const auto& action : actions) {
                    Json args = {{"action", action}, {"seconds", seconds}, {"topN", 200}};
                    if (action == "start") {
                        args["sampleHz"] = 1000;
                        // The Hub reads at most 30 s; a shorter retained window halves memory and read cost.
                        args["windowSeconds"] = 30;
                    }
                    if (lifecycle && (action == "read" || action == "stop")) args["lifecycle"] = true;
                    if (treeVisible && (action == "read" || action == "stop")) args["tree"] = true;
                    bool toolError = false;
                    Json errorBody;
                    if (action == "start" || action == "stop" || action == "reset") lastHubAction = action;
                    auto response = call("tc_get_profile", args, &toolError, &errorBody);
                    // Apps built before call trees reject the field; read again without it.
                    if (toolError && args.contains("tree") && errorBody.value("supported", true)) {
                        args.erase("tree");
                        response = call("tc_get_profile", args, &toolError, &errorBody);
                    }
                    auto profile = parseProfile(response);
                    symbolizeProfile(profile, symbolizer_);
                    prepareLifecycleWeights(profile);
                    if (action == "start" && response.is_object()) {
                        tree = parseNodeTree(call("tc_get_node_tree", {{"depth", -1}}));
                        lastTree = now;
                    }
                    if (!tree.empty() && now - lastTree >= std::chrono::seconds(5)) {
                        auto joined = joinProfileTree(tree, profile);
                        size_t count = 0;
                        std::function<void(const ProfileRow&)> visit = [&](const ProfileRow& row) {
                            for (const auto& node : profile.nodes) if (node.id == row.id) ++count;
                            for (const auto& child : row.children) visit(child);
                        };
                        for (const auto& root : joined) visit(root);
                        if (count < profile.nodes.size()) {
                            tree = parseNodeTree(call("tc_get_node_tree", {{"depth", -1}}));
                            lastTree = now;
                        }
                    }
                    std::map<std::string, ProfileView> threadViews;
                    if (response.is_object() && (action == "read" || action == "stop")) {
                        for (const auto& id : threadIds) {
                            const auto found = std::find_if(profile.threads.begin(), profile.threads.end(), [&](const auto& thread) {
                                return thread.id == id && !thread.main;
                            });
                            if (found == profile.threads.end()) continue;
                            auto view = parseProfile(call("tc_get_profile", {{"action", "read"}, {"seconds", seconds},
                                {"topN", 200}, {"tree", true}, {"thread", id}}));
                            symbolizeProfile(view, symbolizer_);
                            threadViews.emplace(id, std::move(view));
                        }
                    }
                    if (response.is_object() || toolError) {
                        profileChecked = true;
                        std::lock_guard dataLock(dataMutex_);
                        data_.profileUnsupported = toolError || (profile.supported && !*profile.supported);
                        data_.profileMessage = data_.profileUnsupported ? errorBody.value("message", std::string{}) : std::string{};
                        if (response.is_object()) {
                            if (profile.running) {
                                if (observedRunning && !*profile.running && lastHubAction != "stop" && lastHubAction != "reset")
                                    data_.profileStoppedUnexpectedly = true;
                                observedRunning = *profile.running;
                            }
                            if (action == "start" || action == "reset") data_.profileStoppedUnexpectedly = false;
                            // UI requests can change while the HTTP calls are in flight.
                            std::erase_if(threadViews, [&](const auto& entry) {
                                return std::find(profileThreadIds_.begin(), profileThreadIds_.end(), entry.first) == profileThreadIds_.end();
                            });
                            data_.profileThreadViews = std::move(threadViews);
                            if (!profile.hasCallTree && action != "reset") {
                                profile.callTree = std::move(data_.profile.callTree);
                                profile.hasCallTree = data_.profile.hasCallTree;
                            }
                            if (action == "reset") {
                                profile.callTree.clear();
                                profile.hasCallTree = false;
                            }
                            data_.profile = std::move(profile);
                        }
                        data_.profileTree = joinProfileTree(tree, data_.profile);
                        profileChanged = true;
                    }
                }
            }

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
        {
            std::lock_guard dataLock(dataMutex_);
            if (profileChanged) ++data_.profileRevision;
            publishLocked();
        }
        if (now >= nextHealth) nextHealth += std::chrono::seconds(1);
        if (nextHealth < std::chrono::steady_clock::now()) nextHealth = std::chrono::steady_clock::now();
        std::unique_lock waitLock(waitMutex_);
        wake_.wait_until(waitLock, nextHealth, [this] { return done_.load() || requested_.load(); });
    }
}
}
