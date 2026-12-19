// Disk health counters through the in-process MCP server; no sockets or display.
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>

using namespace tc;

namespace {
int failures = 0;
void check(const char* name, bool passed) {
    std::printf("%s: %s\n", name, passed ? "PASS" : "FAIL");
    if (!passed) ++failures;
}
json health() {
    const auto reply = json::parse(mcp::internal::Server::instance().processMessage(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"tc_get_health","arguments":{}}})"));
    return json::parse(reply.at("result").at("content").at(0).at("text").get<std::string>());
}
struct DiskHealthApp : App {
    void setup() override {
#ifndef __EMSCRIPTEN__
        const auto originalRoot = getDataPathRoot();
        // Choose an existing directory explicitly: an app's data folder may not exist.
        setDataPathRoot(std::filesystem::temp_directory_path());
        std::error_code ec;
        const auto expected = std::filesystem::space(getDataPath(""), ec);
        const auto snapshot = health();
        check("native health succeeds", snapshot.value("status", "") == "ok");
        const bool hasDisk = snapshot.contains("diskFreeBytes") && snapshot.contains("diskTotalBytes");
        check("native health includes both disk counters", hasDisk);
        if (hasDisk) {
            const auto available = snapshot.at("diskFreeBytes").get<uintmax_t>();
            const auto capacity = snapshot.at("diskTotalBytes").get<uintmax_t>();
            check("disk total is positive", capacity > 0);
            check("available disk space does not exceed total", available <= capacity);
            check("disk total matches the data folder volume", !ec && capacity == expected.capacity);
        }
        // A data folder that does not exist yet reports its nearest existing parent's volume.
        setDataPathRoot(std::filesystem::temp_directory_path() / "tc-health-missing" / "data");
        const auto missing = health();
        check("missing data folder still reports disk counters",
              missing.contains("diskTotalBytes") && missing.at("diskTotalBytes").get<uintmax_t>() == expected.capacity);
        setDataPathRoot(originalRoot);
#else
        const auto snapshot = health();
        check("Web health succeeds", snapshot.value("status", "") == "ok");
        check("Web omits both disk counters",
              !snapshot.contains("diskFreeBytes") && !snapshot.contains("diskTotalBytes"));
#endif
        exitApp();
    }
};
} // namespace

TC_CORE_TEST_MAIN() {
#ifdef _WIN32
    _putenv_s("TRUSSC_MCP", "0");
#else
    setenv("TRUSSC_MCP", "0", 1);
#endif
    mcp::setToolLevel(mcp::ToolLevel::Public);
    runHeadlessApp<DiskHealthApp>();
    return failures ? 1 : 0;
}
