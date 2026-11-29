"""Owned-child MCP client with an in-process loopback fake server."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class RunMonitorTest(unittest.TestCase):
    @unittest.skipUnless(os.name == "posix", "uses a POSIX case-insensitive wide-string shim")
    def test_windows_environment_preserves_unicode(self):
        production = (ROOT / "tools/src/ProcessCapture.cpp").read_text(encoding="utf-8")
        block = production.split("    vector<wchar_t> environmentBlock;", 1)[1]
        block = "    vector<wchar_t> environmentBlock;" + block.split("    PROCESS_INFORMATION process", 1)[0]
        with tempfile.TemporaryDirectory(prefix="monitor-environment-") as temporary:
            source = Path(temporary) / "environment.cpp"
            source.write_text(r'''
#include "ProcessCapture.h"
#include <cassert>
#include <cwchar>
using namespace std;
using namespace projectOps;
constexpr unsigned CREATE_UNICODE_ENVIRONMENT = 0x400;
int _wcsicmp(const wchar_t* left, const wchar_t* right) { return wcscasecmp(left, right); }
wchar_t inherited[] = L"Path=original\0USERPROFILE=C:\\Users\\\u5149\0trussc_mcp_port=old\0";
wchar_t* GetEnvironmentStringsW() { return inherited; }
void FreeEnvironmentStringsW(wchar_t*) {}
int main() {
    ProcessOptions options;
    options.environment = {{"TRUSSC_MCP_PORT", "12345"}, {"TRUSSC_MCP_HOST", "127.0.0.1"}};
    unsigned flags = 0;
''' + block + r'''
    assert(flags & CREATE_UNICODE_ENVIRONMENT);
    assert(environmentBlock.back() == 0 && environmentBlock[environmentBlock.size()-2] == 0);
    map<wstring, wstring> values;
    int portEntries = 0;
    for (const wchar_t* entry = environmentBlock.data(); *entry; entry += wcslen(entry) + 1) {
        const wstring value = entry;
        const auto separator = value.find(L'=');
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
}
''', encoding="utf-8")
            driver = Path(temporary) / "environment"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread",
                            "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "tools/src"),
                            str(source), "-o", str(driver)], check=True)
            subprocess.run([str(driver)], check=True)

    def test_client_and_history(self):
        with tempfile.TemporaryDirectory(prefix="run-monitor-") as temporary:
            source = Path(temporary) / "test.cpp"
            source.write_text(r'''
#include "RunMonitor.h"
#include <impl/httplib.h>
#include <cassert>
#include <chrono>
#include <functional>
#include <iostream>
using namespace projectOps;
using Json = nlohmann::json;
bool until(const std::function<bool()>& condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return true;
}
int main() {
    MonitorSeries series;
    for (int i = 0; i <= 125; ++i) appendMonitorPoint(series, i, double(i));
    assert(series.front().time == 5);
    assert(monitorGrowth(series));
    appendMonitorPoint(series, 126, std::nullopt);
    assert(!monitorGrowth(series));
    assert(!series.back().value);
    MonitorSeries flat, brief;
    for (int i = 0; i <= 90; ++i) appendMonitorPoint(flat, i, 42.0);
    for (int i = 0; i <= 20; ++i) appendMonitorPoint(brief, i, double(i));
    assert(!monitorGrowth(flat) && !monitorGrowth(brief));
    httplib::Server server;
    std::atomic<bool> wrongPid{true}, failing{false}, hanging{false};
    std::atomic<int> statuses{0}, quits{0}, active{0}, peak{0};
    server.Post("/mcp", [&](const httplib::Request& request, httplib::Response& response) {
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
        } else if (name == "tc_get_status") {
            ++statuses;
            value = {{"values", Json::array({{{"name", "wave"}, {"value", -2}, {"mode", "graph"}},
                                             {{"name", "scene"}, {"value", "ready"}, {"mode", "status"}}})}};
        } else if (name == "tc_quit") { ++quits; value = {{"status", "quitting"}}; }
        else assert(false);
        const Json result = {{"jsonrpc", "2.0"}, {"id", rpc["id"]},
            {"result", {{"content", Json::array({{{"type", "text"}, {"text", value.dump()}}})}}}};
        response.set_content(result.dump(), "application/json");
        --active;
    });
    const int port = RunMonitor::choosePort();
    if (port <= 0) { std::cerr << "loopback bind unavailable\n"; return 77; }
    assert(server.bind_to_port("127.0.0.1", port));
    std::thread listener([&] { server.listen_after_bind(); });
    RunMonitor monitor;
    monitor.start(123, port);
    assert(until([&] { return monitor.snapshot().state == MonitorSnapshot::State::Unavailable; }));
    assert(statuses == 0 && !monitor.quit() && quits == 0);
    wrongPid = false;
    assert(until([&] { return monitor.snapshot().graphs.count("wave") != 0; }));
    auto snapshot = monitor.snapshot();
    assert(snapshot.state == MonitorSnapshot::State::Connected);
    assert(snapshot.firstMemory == 10 && snapshot.lowestFps == 42.5 && snapshot.queue == 7);
    assert(snapshot.graphs.at("wave").back().value == -2);
    assert(snapshot.values.at(0)["name"] == "scene");
    assert(monitor.quit() && quits == 1);
    failing = true;
    assert(until([&] { return !monitor.snapshot().memory.back().value; }));
    assert(!monitor.quit() && quits == 1);
    failing = false;
    assert(until([&] { return monitor.snapshot().state == MonitorSnapshot::State::Connected; }));
    assert(peak == 1);
    hanging = true;
    // The server deliberately withholds a response. The client must produce
    // an unavailable sample on its own request deadline, before we release it.
    assert(until([&] { return monitor.snapshot().state == MonitorSnapshot::State::Unavailable; }));
    hanging = false;
    monitor.finish();
    snapshot = monitor.snapshot();
    assert(snapshot.state == MonitorSnapshot::State::Exited);
    assert(snapshot.firstMemory == 10 && snapshot.lastMemory == 10 && snapshot.lowestFps == 42.5);
    server.stop();
    listener.join();
}
''', encoding="utf-8")
            driver = Path(temporary) / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread",
                            "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "core/include"),
                            "-I", str(ROOT / "tools/src"), str(source),
                            str(ROOT / "tools/src/RunMonitor.cpp"), "-o", str(driver)], check=True)
            result = subprocess.run([str(driver)], check=False)
            if result.returncode == 77:
                self.skipTest("sandbox blocks loopback listeners")
            self.assertEqual(result.returncode, 0)


if __name__ == "__main__":
    unittest.main()
