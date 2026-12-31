"""Owned-child MCP client with an in-process loopback fake server."""
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class RunMonitorTest(unittest.TestCase):
    @unittest.skipUnless(os.name == "posix", "uses a POSIX case-insensitive wide-string shim")
    def test_windows_environment_preserves_unicode(self):
        production = (ROOT / "tools/trusscli/src/ProcessCapture.cpp").read_text(encoding="utf-8")
        block = production.split("    vector<wchar_t> environmentBlock;", 1)[1]
        block = "    vector<wchar_t> environmentBlock;" + block.split("    PROCESS_INFORMATION process", 1)[0]
        with tempfile.TemporaryDirectory(prefix="monitor-environment-") as temporary:
            source = Path(temporary) / "environment.cpp"
            source.write_text(r'''
#include "ProcessCapture.h"
#include "WindowsEnvironment.h"
#include <cassert>
#include <cwchar>
using namespace std;
using namespace projectOps;
constexpr unsigned CREATE_UNICODE_ENVIRONMENT = 0x400;
constexpr int TRUE = 1, CSTR_LESS_THAN = 1;
// ASCII keys suffice for this Linux merge fixture. Windows tests use the API.
int CompareStringOrdinal(const wchar_t* left, int, const wchar_t* right, int, int) {
    const int compared = wcscasecmp(left, right);
    return compared < 0 ? 1 : compared == 0 ? 2 : 3;
}
int _wcsicmp(const wchar_t* left, const wchar_t* right) { return wcscasecmp(left, right); }
wchar_t inherited[] = L"Path=original\0USERPROFILE=C:\\Users\\\u5149\0trussc_mcp_port=old\0=C:=C:\\work\0";
wchar_t* GetEnvironmentStringsW() { return inherited; }
void FreeEnvironmentStringsW(wchar_t*) {}
int main() {
    ProcessOptions options;
    assert(detail::windowsEnvironmentString("C:\\cache folder\\a=b") == L"C:\\cache folder\\a=b");
    assert(detail::windowsEnvironmentString("").empty());
    options.environment = {{"TRUSSC_MCP_PORT", "12345"}, {"TRUSSC_MCP_HOST", "127.0.0.1"}, {"EMPTY", ""}};
    unsigned flags = 0;
''' + block + r'''
    assert(flags & CREATE_UNICODE_ENVIRONMENT);
    assert(environmentBlock.back() == 0 && environmentBlock[environmentBlock.size()-2] == 0);
    map<wstring, wstring> values;
    int portEntries = 0;
    for (const wchar_t* entry = environmentBlock.data(); *entry; entry += wcslen(entry) + 1) {
        const wstring value = entry;
        const auto separator = value.find(L'=', value[0] == L'=' ? 1 : 0);
        const auto key = value.substr(0, separator);
        values[key] = value.substr(separator + 1);
        if (_wcsicmp(key.c_str(), L"TRUSSC_MCP_PORT") == 0) {
            ++portEntries;
            assert(value.substr(separator + 1) == L"12345");
        }
    }
    assert(portEntries == 1);
    assert(values.at(L"USERPROFILE") == L"C:\\Users\\\u5149");
    assert(values.at(L"Path") == L"original");
    assert(values.at(L"TRUSSC_MCP_HOST") == L"127.0.0.1");
    assert(values.at(L"=C:") == L"C:\\work");
    assert(values.at(L"EMPTY").empty());
    assert(values.size() == 6);
    const wchar_t* previous = nullptr;
    for (const wchar_t* entry = environmentBlock.data(); *entry; entry += wcslen(entry) + 1) {
        if (previous) assert(_wcsicmp(previous, entry) < 0);
        previous = entry;
    }
}
''', encoding="utf-8")
            driver = Path(temporary) / "environment"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread",
                            "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "tools/trusscli/src"),
                            str(source), "-o", str(driver)], check=True)
            subprocess.run([str(driver)], check=True)

    @unittest.skipIf(shutil.which(os.environ.get("CXX", "c++")) is None, "builds its driver with a GCC/Clang-style c++")
    def test_profile_threads_without_sockets(self):
        # Exercise the real polling worker even on runners that prohibit loopback bind.
        production = (ROOT / "tools/trusscli/src/RunMonitor.cpp").read_text(encoding="utf-8")
        begin = production.index("Json RunMonitor::call(")
        end = production.index("void RunMonitor::profileAction(", begin)
        transport = r'''Json fakeMonitorCall(const char*, const Json&);
Json RunMonitor::call(const char* name, const Json& arguments, bool* toolError, Json* errorBody) {
    if (toolError) *toolError = false;
    if (errorBody) *errorBody = Json{};
    return fakeMonitorCall(name, arguments);
}
'''
        with tempfile.TemporaryDirectory(prefix="monitor-threads-") as temporary:
            monitor_source = Path(temporary) / "RunMonitor.cpp"
            monitor_source.write_text(production[:begin] + transport + production[end:], encoding="utf-8")
            source = Path(temporary) / "test.cpp"
            source.write_text(r'''
#include "RunMonitor.h"
#include <cassert>
#include <functional>
using namespace projectOps;
using Json = nlohmann::json;
std::atomic<bool> sampling{false}, present{true}, legacy{false};
std::atomic<int> reads{0}, threadReads{0}, lifecycleReads{0};
namespace projectOps {
Json fakeMonitorCall(const char* tool, const Json& args) {
    const std::string name = tool;
    if (name == "tc_get_health") return {{"pid", 123}, {"rssBytes", 100}, {"fps", 60}};
    if (name != "tc_get_profile") return Json::object();
    if (args.value("lifecycle", false)) {
        assert(!args.contains("thread"));
        assert(args.at("action") == "read" || args.at("action") == "stop");
        ++lifecycleReads;
    }
    const auto action = args.at("action").get<std::string>();
    if (action == "start") {
        assert(args.at("sampleHz") == 1000 && args.at("windowSeconds") == 30);
        sampling = true;
    }
    if (action == "stop" || action == "reset") sampling = false;
    Json result = {{"supported", true}, {"running", sampling.load()}, {"samples", 100}};
    if (args.value("lifecycle", false)) result["lifecycleStacks"] = Json::array({
        {{"frames", Json::array({{{"name", "Renderer::render()"}}})}, {"byPhase", {0, 0, 32, 0, 0, 0}}}});
    if (!legacy) {
        result["threads"] = Json::array({{{"id", "1"}, {"name", ""}, {"entry", ""}, {"samples", 100}, {"main", true}}});
        if (present) result["threads"].push_back({{"id", "2"}, {"name", "Audio"}, {"entry", ""}, {"samples", 40}, {"main", false}});
    }
    if (args.contains("thread")) {
        assert(args.at("thread") == "2" && present && !legacy);
        assert(action == "read" && args.at("tree") == true);
        assert(args.at("seconds") == 10 && args.at("topN") == 200);
        result["samples"] = 40;
        result["callTree"] = Json::array({{{"name", "_Z7oscLoopv"}, {"samples", 40}, {"self", 40}}});
        ++threadReads;
    } else ++reads;
    return result;
}
}
bool until(const std::function<bool()>& condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}
int main() {
    RunMonitor monitor;
    const auto initial = monitor.snapshot();
    assert(initial == monitor.snapshot() && !monitor.profileRunning());
    monitor.profileVisible(true, 10);
    monitor.start(123, 1, "fake");
    assert(until([&] { return monitor.snapshot()->profileRevision > 0; }));
    assert(lifecycleReads == 0); // Profiler reads never request lifecycle stacks.
    monitor.structureVisible(true);
    monitor.profileVisible(true, 10, true); // Structure Classes and Files request stacks.
    monitor.profileAction("stop");
    assert(until([&] { return monitor.snapshot()->profile.hasLifecycleStacks; }));
    assert(lifecycleReads > 0 && monitor.snapshot()->profile.lifecycleStacks.size() == 1);
    const auto structureRevision = monitor.snapshot()->profileRevision;
    monitor.structureVisible(false);
    monitor.profileVisible(true, 10); // Profiler returns to the default.
    monitor.profileAction("stop");
    assert(until([&] { return monitor.snapshot()->profileRevision > structureRevision &&
        !monitor.snapshot()->profile.hasLifecycleStacks; }));
    const auto afterStructure = lifecycleReads.load();
    const auto revision = monitor.snapshot()->profileRevision;
    const auto mainReads = reads.load();
    monitor.profileThreadTrees({"2", "2", "999", "1"});
    assert(until([&] { return monitor.snapshot()->profileRevision > revision; }));
    auto view = monitor.snapshot();
    assert(view->profileRevision == revision + 1 && reads == mainReads + 1 && threadReads == 1);
    assert(view->profileThreadViews.size() == 1 && view->profileThreadViews.at("2").samples == 40);
#ifndef _WIN32
    assert(view->profileThreadViews.at("2").callTree[0].name == "oscLoop()");
#endif
    monitor.profileAction("stop");
    assert(until([&] { return monitor.snapshot()->profileRevision > revision + 1; }));
    assert(threadReads == 2 && !monitor.snapshot()->profileStoppedUnexpectedly);
    monitor.profileThreadTrees({});
    assert(until([&] { return monitor.snapshot()->profileThreadViews.empty(); }));
    monitor.profileThreadTrees({"2"});
    assert(until([&] { return monitor.snapshot()->profileThreadViews.count("2"); }));
    const auto frozen = monitor.snapshot();
    const auto frozenViews = frozen->profileThreadViews.size();
    const auto beforeReset = frozen->profileRevision;
    monitor.profileAction("reset");
    assert(monitor.snapshot()->profileThreadViews.empty());
    assert(frozen->profileThreadViews.size() == frozenViews);
    assert(monitor.snapshot() != frozen);
    assert(until([&] { return monitor.snapshot()->profileRevision > beforeReset; }));
    assert(monitor.snapshot()->profileThreadViews.empty());
    monitor.profileThreadTrees({});
    monitor.profileThreadTrees({"2"});
    assert(until([&] { return monitor.snapshot()->profileThreadViews.count("2"); }));
    present = false;
    monitor.profileTreeVisible(true);
    assert(until([&] { return monitor.snapshot()->profileThreadViews.empty(); }));
    monitor.profileAction("start");
    assert(until([&] { return monitor.profileRunning(); }));
    sampling = false;
    assert(until([&] { return monitor.snapshot()->profileStoppedUnexpectedly; }));
    monitor.profileAction("start");
    assert(!monitor.snapshot()->profileStoppedUnexpectedly);
    assert(until([&] { return monitor.snapshot()->profile.running == true; }));
    monitor.profileAction("stop");
    assert(until([&] { return monitor.snapshot()->profile.running == false; }));
    assert(!monitor.snapshot()->profileStoppedUnexpectedly);
    monitor.profileAction("start");
    assert(until([&] { return monitor.snapshot()->profile.running == true; }));
    sampling = false;
    assert(until([&] { return monitor.snapshot()->profileStoppedUnexpectedly; }));
    monitor.profileAction("reset");
    assert(!monitor.snapshot()->profileStoppedUnexpectedly);
    monitor.profileThreadTrees({});
    present = true;
    legacy = true;
    const auto previousReads = reads.load();
    const auto previousThreadReads = threadReads.load();
    monitor.profileThreadTrees({"2"});
    assert(until([&] { return reads > previousReads; }));
    monitor.finish();
    assert(lifecycleReads == afterStructure); // Profiler and worker trees stay opt-out.
    assert(monitor.snapshot()->profile.threads.empty());
    assert(monitor.snapshot()->profileThreadViews.empty() && threadReads == previousThreadReads);
}
''', encoding="utf-8")
            driver = Path(temporary) / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread",
                            "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "core/include"),
                            "-I", str(ROOT / "tools/trusscli/src"), str(source), str(monitor_source),
                            *[str(ROOT / ("tools/trusscli/src/" + name + ".cpp")) for name in
                              ("RunProfile", "ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout",
                               "AddressSymbolizer", "ProcessCapture")], "-o", str(driver)], check=True)
            subprocess.run([str(driver)], check=True)

    @unittest.skipIf(shutil.which(os.environ.get("CXX", "c++")) is None, "builds its driver with a GCC/Clang-style c++")
    def test_client_and_history(self):
        production = (ROOT / "tools/trusscli/src/ProjectRun.cpp").read_text(encoding="utf-8")
        setup = production.split("                    if (buildInput.mcp && input.session.empty()) {", 1)[1]
        setup = setup.split("                    auto launch =", 1)[0]
        # Exercise the unchanged Hub setup; CLI attachment publication has its own tests.
        prefix, branches = setup.split("                        if (input.monitor) {", 1)
        hub = branches.split("                        } else if (port > 0) {", 1)[0]
        environment = setup[setup.index("                        if (port > 0) {"):]
        setup = prefix + hub + environment
        with tempfile.TemporaryDirectory(prefix="run-monitor-") as temporary:
            source = Path(temporary) / "test.cpp"
            source.write_text(r'''
#include "RunMonitor.h"
#include "ProjectOps.h"
#include <impl/httplib.h>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <functional>
#include <iostream>
#include <random>
using namespace projectOps;
using Json = nlohmann::json;
ProcessOptions prepareMonitor(std::shared_ptr<RunMonitor> monitor) {
    using namespace std;
    RunInput input;
    input.monitor = monitor;
    BuildInput buildInput;
    buildInput.mcp = true;
    ProcessOptions options;
    if (input.monitor && buildInput.mcp && input.session.empty()) {
''' + setup + r'''
    return options;
}
bool until(const std::function<bool()>& condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}
int main() {
    using Kind = MonitorSnapshot::MemoryKind;
    Kind kind = Kind::Unknown;
    assert(monitorMemoryBytes({{"privateBytes", 120}, {"rssBytes", 200}}, kind) == 120 && kind == Kind::Private);
    assert(!monitorMemoryBytes({{"rssBytes", 200}}, kind) && kind == Kind::Private);
    kind = Kind::Unknown;
    assert(monitorMemoryBytes({{"rssBytes", 200}}, kind) == 200 && kind == Kind::Rss);
    for (const auto& invalid : {nlohmann::json(0), nlohmann::json(-1), nlohmann::json("bad")}) {
        kind = Kind::Unknown;
        assert(monitorMemoryBytes({{"privateBytes", invalid}, {"rssBytes", 200}}, kind) == 200 && kind == Kind::Rss);
    }
    MonitorSeries series;
    for (int i = 0; i <= 125; ++i) appendMonitorPoint(series, i, double(i));
    assert(series.front().time == 5);
    appendMonitorPoint(series, 126, std::nullopt);
    assert(!series.back().value);
    // Last 5 s (121..125, 126 has no value): mean 123; nothing for an empty series or range.
    assert(recentAverage(series, 5) == 123);
    assert(!recentAverage(MonitorSeries{}, 5) && !recentAverage(series, 0));
    auto history = [](int end, const std::function<std::optional<double>(int)>& sample) {
        MemoryHistory h;
        for (int i = 0; i <= end; ++i) appendMemoryHistory(h, i, sample(i));
        return h;
    };
    auto linear = [&](int end, double rate) {
        return history(end, [=](int i) -> std::optional<double> { return 1000 + rate * std::max(0, i - 60) / 60.; });
    };
    auto fast = linear(180, 120);
    fast.availableMB = 7200;
    auto alert = monitorGrowthAlert(fast, 180);
    assert(alert && alert->windowMinutes == 1 && std::abs(alert->riseMB - 120) < 1);
    assert(alert->hoursToExhaust && std::abs(*alert->hoursToExhaust - 1) < .01);
    auto step = history(180, [](int i) -> std::optional<double> { return i < 120 ? 1000 : 1150; });
    assert(!monitorGrowthAlert(step, 180));
    auto saw = history(180, [](int i) -> std::optional<double> { return 1000 + (i % 60 < 30 ? (i % 30) * 200. / 30 : (30 - i % 30) * 200. / 30); });
    assert(!monitorGrowthAlert(saw, 180));
    auto medium = linear(720, 45);
    alert = monitorGrowthAlert(medium, 720);
    assert(alert && alert->windowMinutes == 10 && std::abs(alert->riseMB - 450) < 2);
    auto slow = linear(3900, 20);
    alert = monitorGrowthAlert(slow, 3900);
    assert(alert && alert->windowMinutes == 60 && std::abs(alert->riseMB - 1200) < 2);
    assert(!monitorGrowthAlert(linear(3900, 10), 3900));
    auto warmup = history(180, [](int i) -> std::optional<double> { return 1000 + std::min(i, 60) * 3.; });
    assert(!monitorGrowthAlert(warmup, 180));
    auto gaps = history(180, [](int i) -> std::optional<double> { if (i >= 120 && i % 4 == 0) return {}; return 1000 + i * 2.; });
    assert(!monitorGrowthAlert(gaps, 180));
    {
        FpsAverage startupOnly;  // ended inside the startup window: no value
        startupOnly.add(0, 10, true);
        startupOnly.add(1.9, 60, true);
        assert(!startupOnly.value());
        FpsAverage run;
        run.add(5, 15, false);   // first sample starts the startup window
        run.add(6, 30, false);
        run.add(7, 60, true);    // first sample past startup
        run.add(8, 60, true);
        run.add(9, 4.2, true);   // drag outlier: the single lowest is dropped
        run.add(10, 60, false);  // minimized after maxFrameMs was seen: skipped
        run.add(11, std::nullopt, true);
        run.add(12, 62, true);
        assert(run.value() && std::abs(*run.value() - (60 + 60 + 62) / 3.) < 1e-9);
        FpsAverage legacy;       // TrussC without maxFrameMs: nothing is skipped
        for (int i = 0; i <= 6; ++i) legacy.add(i, 50, false);
        assert(legacy.value() == 50);
    }
    auto owned = std::make_shared<RunMonitor>();
    auto second = std::make_shared<RunMonitor>();
    const auto options = prepareMonitor(owned);
    const auto secondOptions = prepareMonitor(second);
    if (options.environment.empty() || secondOptions.environment.empty()) {
        std::cerr << "loopback bind unavailable\n";
        return 77;
    }
    for (const auto* settings : {&options, &secondOptions}) {
        const auto& token = settings->environment.at("TRUSSC_MCP_TOKEN");
        assert(token.size() == 32);
        assert(std::all_of(token.begin(), token.end(), [](char ch) {
            return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f');
        }));
        assert(settings->environment.at("TRUSSC_MCP_HOST") == "127.0.0.1");
        assert(settings->environment.at("TRUSSC_MCP") == "1");
    }
    assert(options.environment.at("TRUSSC_MCP_TOKEN") != secondOptions.environment.at("TRUSSC_MCP_TOKEN"));
    std::string expectedToken = options.environment.at("TRUSSC_MCP_TOKEN");
    httplib::Server server;
    std::atomic<bool> wrongPid{true}, failing{false}, hanging{false}, metrics{false};
    std::atomic<int> statuses{0}, quits{0}, active{0}, peak{0};
    std::atomic<int> rejected{0}, accepted{0}, classCalls{0};
    std::atomic<bool> oldClasses{false};
    std::atomic<int> profileCalls{0}, treeCalls{0}, profileRange{0};
    std::atomic<bool> emptyTree{false}, threadSupport{false}, samplerRunning{false};
    std::atomic<int> threadCalls{0};
    std::atomic<bool> threadPresent{true};
    server.Post("/mcp", [&](const httplib::Request& request, httplib::Response& response) {
        if (request.get_header_value("Authorization") != "Bearer " + expectedToken) {
            ++rejected;
            response.status = 401;
            return;
        }
        ++accepted;
        int count = ++active;
        peak.store((std::max)(peak.load(), count));
        const auto rpc = Json::parse(request.body);
        const auto name = rpc["params"]["name"].get<std::string>();
        Json value;
        if (name == "tc_get_health") {
            while (hanging) std::this_thread::sleep_for(std::chrono::milliseconds(10));
            if (failing) { response.status = 503; --active; return; }
            value = {{"pid", wrongPid ? 456 : 123}, {"rssBytes", 10485760},
                     {"fps", 42.5}, {"mainQueuePending", 7}};
            if (metrics) {
                // CPU time that runs at 125 % of wall time: one thread at 100 %, one at 25 %.
                assert(rpc["params"]["arguments"]["threads"] == true);
                const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
                value["cpuSeconds"] = wall * 1.25;
                value["threadCpuSeconds"] = Json::array({{{"id", 11}, {"cpuSeconds", wall}}, {{"id", 12}, {"cpuSeconds", wall * .25}}});
                value["maxFrameMs"] = 48;
            }
        } else if (name == "tc_get_status") {
            ++statuses;
            value = {{"values", Json::array({{{"name", "wave"}, {"value", -2}, {"mode", "graph"}},
                                             {{"name", "scene"}, {"value", "ready"}, {"mode", "status"}}})}};
        } else if (name == "tc_get_node_tree") {
            ++classCalls;
            const auto args = rpc["params"]["arguments"];
            assert(args["depth"] == -1 || (args["depth"] == 0 && args["includeClasses"] == true));
            value = oldClasses ? Json{{"status", "error"}, {"message", "Unknown argument includeClasses"}} :
                Json{{"classes", Json::array({{{"type", "User"}, {"instances", 2}, {"bases", Json::array()}, {"inheritanceAvailable", true}}})}};
        } else if (name == "tc_get_profile") {
            const auto args = rpc["params"]["arguments"];
            const auto action = args["action"].get<std::string>();
            const bool wantsTree = args.value("tree", false);
            assert(!wantsTree || action == "read" || action == "stop");
            if (action == "start") assert(args["sampleHz"] == 1000 && args["windowSeconds"] == 30);
            if (action == "start") samplerRunning = true;
            if (action == "stop" || action == "reset") samplerRunning = false;
            value = {{"supported", true}, {"running", samplerRunning.load()}, {"samples", 100}};
            if (threadSupport) {
                value["threads"] = Json::array({{{"id", "1"}, {"name", ""}, {"entry", ""}, {"samples", 100}, {"main", true}}});
                if (threadPresent) value["threads"].push_back({{"id", "2"}, {"name", "Audio"}, {"entry", "_Z7oscLoopv"}, {"samples", 40}, {"main", false}});
            }
            if (args.contains("thread")) {
                assert(threadSupport && threadPresent && args["thread"] == "2");
                assert(action == "read" && wantsTree && args["topN"] == 200 && args["seconds"] == 10);
                value["samples"] = 40;
                value["functions"] = Json::array({{{"name", "_Z7oscLoopv"}, {"samples", 40}}});
                ++threadCalls;
            }
            if (wantsTree) {
                value["callTree"] = emptyTree ? Json::array() : Json::array({
                    {{"name", "tcApp::update()"}, {"module", "App"}, {"address", "0x1"},
                     {"samples", 100}, {"self", 100}, {"children", Json::array()}}});
                ++treeCalls;
            }
            profileRange = args["seconds"].get<int>();
            ++profileCalls;
        } else if (name == "tc_quit") { ++quits; value = {{"status", "quitting"}}; }
        else assert(false);
        const Json result = {{"jsonrpc", "2.0"}, {"id", rpc["id"]},
            {"result", {{"content", Json::array({{{"type", "text"}, {"text", value.dump()}}})}}}};
        response.set_content(result.dump(), "application/json");
        --active;
    });
    const int port = std::stoi(options.environment.at("TRUSSC_MCP_PORT"));
    if (port <= 0) { std::cerr << "loopback bind unavailable\n"; return 77; }
    assert(server.bind_to_port("127.0.0.1", port));
    std::thread listener([&] { server.listen_after_bind(); });
    httplib::Client probe("127.0.0.1", port);
    const auto missing = probe.Post("/mcp", "{}", "application/json");
    assert(missing && missing->status == 401);
    const auto wrong = probe.Post("/mcp", {{"Authorization", "Bearer " + secondOptions.environment.at("TRUSSC_MCP_TOKEN")}},
                                  "{}", "application/json");
    assert(wrong && wrong->status == 401 && rejected == 2 && accepted == 0);
    auto& monitor = *owned;
    options.spawned(123);
    assert(until([&] { return monitor.snapshot()->state == MonitorSnapshot::State::Unavailable; }));
    assert(statuses == 0 && !monitor.quit() && quits == 0);
    wrongPid = false;
    assert(until([&] { return monitor.snapshot()->graphs.count("wave") != 0; }));
    auto snapshot = monitor.snapshot();
    assert(snapshot->state == MonitorSnapshot::State::Connected);
    assert(!snapshot->cpuSeen && !snapshot->cpu.empty() && !snapshot->cpu.back().value && !snapshot->maxFrameMs);
    metrics = true;
    assert(until([&] { return monitor.snapshot()->cpuSeen; }));
    snapshot = monitor.snapshot();
    // The percentages come from deltas over the monitor's own poll clock: near, not exact.
    const auto nearlyEqual = [](std::optional<double> value, double expected) { return value && std::abs(*value - expected) < expected * .2; };
    assert(nearlyEqual(snapshot->cpu.back().value, 125) && snapshot->maxFrameMs == 48);
    assert(snapshot->cpuThreads.size() == 2);
    assert(nearlyEqual(snapshot->cpuThreads.at(11).back().value, 100) && nearlyEqual(snapshot->cpuThreads.at(12).back().value, 25));
    metrics = false;
    assert(until([&] { return !monitor.snapshot()->cpu.back().value; }));
    snapshot = monitor.snapshot();
    assert(snapshot->cpuSeen && !snapshot->maxFrameMs);
    assert(snapshot->firstMemory == 10 && (!snapshot->averageFps || *snapshot->averageFps == 42.5) && snapshot->queue == 7);
    assert(snapshot->graphs.at("wave").back().value == -2);
    assert(snapshot->values.at(0)["name"] == "scene");
    assert(profileCalls == 0);
    monitor.profileVisible(true, 5);
    assert(until([&] { return monitor.snapshot()->profile.samples == 100; }));
    assert(!monitor.snapshot()->profile.hasCallTree && treeCalls == 0);
    monitor.profileTreeVisible(true);
    assert(until([&] { return monitor.snapshot()->profile.hasCallTree; }));
    assert(monitor.snapshot()->profile.callTree.size() == 1);
    const int rangeCalls = profileCalls;
    monitor.profileVisible(true, 10);
    assert(until([&] { return profileCalls > rangeCalls && profileRange == 10; }));
    assert(treeCalls == 2);
    monitor.profileTreeVisible(false);
    const int hiddenTreeCalls = treeCalls;
    const int beforeStop = profileCalls;
    monitor.profileAction("stop");
    assert(until([&] { return profileCalls > beforeStop; }));
    assert(treeCalls == hiddenTreeCalls && monitor.snapshot()->profile.hasCallTree);
    assert(monitor.snapshot()->profile.callTree.size() == 1);
    emptyTree = true;
    monitor.profileTreeVisible(true);
    assert(until([&] { return monitor.snapshot()->profile.callTree.empty(); }));
    assert(monitor.snapshot()->profile.hasCallTree);
    emptyTree = false;
    monitor.profileTreeVisible(false);
    monitor.profileTreeVisible(true);
    assert(until([&] { return monitor.snapshot()->profile.callTree.size() == 1; }));
    const int beforeReset = profileCalls;
    monitor.profileAction("reset");
    assert(until([&] { return profileCalls > beforeReset; }));
    assert(!monitor.snapshot()->profile.hasCallTree && monitor.snapshot()->profile.callTree.empty());
    monitor.profileTreeVisible(false);
    threadSupport = true;
    monitor.profileThreadTrees({"2", "999", "1", "2"});
    assert(until([&] { return monitor.snapshot()->profileThreadViews.count("2") == 1; }));
    snapshot = monitor.snapshot();
    assert(threadCalls == 1 && snapshot->profileThreadViews.size() == 1);
    assert(snapshot->profileThreadViews.at("2").samples == 40 && snapshot->profileThreadViews.at("2").hasCallTree);
#ifndef _WIN32
    assert(snapshot->profileThreadViews.at("2").functions[0].name == "oscLoop()");
#endif
    // Deselecting drops the view even when there is no main read scheduled.
    monitor.profileThreadTrees({});
    assert(until([&] { return monitor.snapshot()->profileThreadViews.empty(); }));
    monitor.profileThreadTrees({"2"});
    assert(until([&] { return monitor.snapshot()->profileThreadViews.count("2") == 1; }));
    const auto resetRevision = monitor.snapshot()->profileRevision;
    monitor.profileAction("reset");
    assert(monitor.snapshot()->profileThreadViews.empty());
    assert(until([&] { return monitor.snapshot()->profileRevision > resetRevision; }));
    assert(monitor.snapshot()->profileThreadViews.empty());
    // Newly requested stopped data is fetched, but disappears if the thread is gone.
    monitor.profileThreadTrees({});
    monitor.profileThreadTrees({"2"});
    assert(until([&] { return monitor.snapshot()->profileThreadViews.count("2") == 1; }));
    threadPresent = false;
    monitor.profileTreeVisible(true);
    assert(until([&] { return monitor.snapshot()->profileThreadViews.empty(); }));
    monitor.profileThreadTrees({});
    monitor.profileTreeVisible(false);
    monitor.profileAction("start");
    assert(until([&] { return monitor.snapshot()->profile.running == true; }));
    samplerRunning = false;
    assert(until([&] { return monitor.snapshot()->profileStoppedUnexpectedly; }));
    monitor.profileAction("start");
    assert(!monitor.snapshot()->profileStoppedUnexpectedly);
    assert(until([&] { return monitor.snapshot()->profile.running == true; }));
    monitor.profileAction("stop");
    assert(until([&] { return monitor.snapshot()->profile.running == false; }));
    assert(!monitor.snapshot()->profileStoppedUnexpectedly);
    // A subsequent run can still report an unexpected stop after a prior Hub stop.
    monitor.profileAction("start");
    assert(until([&] { return monitor.snapshot()->profile.running == true; }));
    samplerRunning = false;
    assert(until([&] { return monitor.snapshot()->profileStoppedUnexpectedly; }));
    monitor.profileAction("reset");
    assert(!monitor.snapshot()->profileStoppedUnexpectedly);
    monitor.profileVisible(false, 5);
    monitor.structureVisible(true);
    assert(until([&] { return monitor.snapshot()->classGraphRevision == 1; }));
    snapshot = monitor.snapshot();
    assert(snapshot->classGraphLive && !snapshot->classGraphUnsupported);
    assert(snapshot->classGraph.nodes.size() == 1 && snapshot->classGraph.nodes[0].instances == 2);
    const auto firstClassTime = std::chrono::steady_clock::now();
    assert(until([&] { return monitor.snapshot()->classGraphRevision >= 2; }));
    const auto classInterval = std::chrono::steady_clock::now() - firstClassTime;
    assert(classInterval >= std::chrono::milliseconds(2800) && classInterval < std::chrono::milliseconds(4500));
    monitor.structureVisible(false);
    const int hiddenClassCalls = classCalls;
    std::this_thread::sleep_for(std::chrono::milliseconds(1200));
    assert(classCalls == hiddenClassCalls);
    monitor.structureVisible(true);
    assert(until([&] { return classCalls > hiddenClassCalls; }));
    monitor.structureVisible(false);
    const auto statusStart = std::chrono::steady_clock::now();
    const int initialStatuses = statuses;
    assert(until([&] { return statuses >= initialStatuses + 3; }));
    assert(std::chrono::steady_clock::now() - statusStart < std::chrono::milliseconds(3800));
    snapshot = monitor.snapshot();
    const auto& wave = snapshot->graphs.at("wave");
    assert(wave.size() >= 4);
    assert(wave.back().time - wave[wave.size() - 2].time < 1.5);
    assert(options.gracefulStop() && quits == 1);
    failing = true;
    assert(until([&] { return !monitor.snapshot()->memory.back().value; }));
    assert(!monitor.quit() && quits == 1);
    failing = false;
    assert(until([&] { return monitor.snapshot()->state == MonitorSnapshot::State::Connected; }));
    assert(peak == 1);
    hanging = true;
    // The server deliberately withholds a response. The client must produce
    // an unavailable sample on its own request deadline, before we release it.
    assert(until([&] { return monitor.snapshot()->state == MonitorSnapshot::State::Unavailable; }));
    hanging = false;
    monitor.finish();
    snapshot = monitor.snapshot();
    assert(snapshot->state == MonitorSnapshot::State::Exited);
    assert(!snapshot->classGraphLive && snapshot->classGraph.nodes.size() == 1);
    assert(snapshot->firstMemory == 10 && snapshot->lastMemory == 10 && (!snapshot->averageFps || *snapshot->averageFps == 42.5));
    server.stop();
    listener.join();
    assert(rejected == 2 && accepted > 0);
    expectedToken = secondOptions.environment.at("TRUSSC_MCP_TOKEN");
    const int secondPort = std::stoi(secondOptions.environment.at("TRUSSC_MCP_PORT"));
    assert(secondPort > 0 && server.bind_to_port("127.0.0.1", secondPort));
    std::thread secondListener([&] { server.listen_after_bind(); });
    const int firstAccepted = accepted;
    oldClasses = true;
    second->structureVisible(true);
    secondOptions.spawned(123);
    assert(until([&] { return second->snapshot()->state == MonitorSnapshot::State::Connected; }));
    assert(until([&] { return second->snapshot()->classGraphUnsupported; }));
    assert(!second->snapshot()->classGraphLive);
    assert(secondOptions.gracefulStop() && quits == 2);
    second->finish();
    server.stop();
    secondListener.join();
    assert(rejected == 2 && accepted > firstAccepted);
}
''', encoding="utf-8")
            driver = Path(temporary) / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread",
                            "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "core/include"),
                            "-I", str(ROOT / "tools/trusscli/src"), str(source),
                            str(ROOT / "tools/trusscli/src/RunMonitor.cpp"), str(ROOT / "tools/trusscli/src/RunProfile.cpp"),
                            *[str(ROOT / ("tools/trusscli/src/" + name + ".cpp")) for name in
                              ("ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout", "AddressSymbolizer", "ProcessCapture")], "-o", str(driver)], check=True)
            result = subprocess.run([str(driver)], check=False)
            if result.returncode == 77:
                self.skipTest("sandbox blocks loopback listeners")
            self.assertEqual(result.returncode, 0)


if __name__ == "__main__":
    unittest.main()
