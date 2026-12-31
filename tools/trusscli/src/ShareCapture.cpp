#include "TrussC.h"
#include "Share.h"
#include "ProcessCapture.h"
#include "impl/httplib.h"
#include <atomic>
#include <chrono>
#include <charconv>
#include <fstream>
#include <thread>
#ifdef _WIN32
#include <shellapi.h>
#endif

namespace share {
bool captureNative(const fs::path& project, const fs::path& binary,
                   const fs::path& destination, std::string& error) {
    using namespace std::chrono_literals;
    fs::path executable = binary;
    if (const char* fixture = std::getenv("TRUSSC_INTERNAL_SHARE_NATIVE_BIN")) executable = fixture;
    std::atomic<int> port{0};
    projectOps::CancelHandle cancel;
    projectOps::ProcessOptions options;
    options.cancel = &cancel;
    options.workingDirectory = project.string();
    options.environment = {{"TRUSSC_MCP", "1"}, {"TRUSSC_MCP_HOST", "127.0.0.1"},
                           {"TRUSSC_MCP_PORT", "0"}, {"TRUSSC_MCP_TOKEN", ""}};
    std::atomic<bool> running{true};
    auto readLine = [&](const std::string& line) {
        // Reuse the MCP server's actual OS-assigned port, announced after bind.
        const std::string prefix = "HTTP server listening on http://127.0.0.1:";
        const auto address = line.find(prefix);
        if (address != std::string::npos) {
            const auto start = address + prefix.size();
            const auto end = line.find("/mcp", start);
            if (end == std::string::npos) return;
            const char* first = line.data() + start;
            const char* last = line.data() + end;
            int value = 0;
            const auto parsed = std::from_chars(first, last, value);
            // Bound (port): MCP announcements must name a TCP port in 1–65535.
            if (parsed.ec == std::errc() && parsed.ptr == last && value >= 1 && value <= 65535)
                port.store(value);
        }
    };
    std::thread app([&] {
        std::string pending;
        projectOps::runProcess({executable.string()}, [&](const char* data, size_t size) {
            pending.append(data, size);
            size_t end;
            while ((end = pending.find('\n')) != std::string::npos) {
                readLine(pending.substr(0, end));
                pending.erase(0, end + 1);
            }
        }, options);
        running.store(false);
    });
    struct Reap {
        projectOps::CancelHandle& cancel;
        std::thread& app;
        ~Reap() { cancel.forceStop(); app.join(); }
    } reap{cancel, app};
    const auto deadline = std::chrono::steady_clock::now() + 15s;
    while (!port.load() && running.load() && std::chrono::steady_clock::now() < deadline)
        std::this_thread::sleep_for(50ms);
    bool captured = false;
    if (port.load()) {
        httplib::Client client("127.0.0.1", port.load());
        client.set_connection_timeout(2, 0);
        client.set_read_timeout(10, 0);
        client.set_write_timeout(2, 0);
        auto call = [&](const std::string& tool) {
            nlohmann::json request{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
                                   {"params", {{"name", tool}, {"arguments", nlohmann::json::object()}}}};
            return client.Post("/mcp", request.dump(), "application/json");
        };
        std::this_thread::sleep_for(3s); // Allow the app's opening animation to settle.
        try {
            auto response = call("tc_get_screenshot");
            if (!response || response->status != 200) throw std::runtime_error("MCP screenshot request failed or timed out");
            const auto reply = nlohmann::json::parse(response->body);
            if (reply.contains("error"))
                throw std::runtime_error(reply["error"].value("message", "MCP screenshot request failed"));
            if (!reply.contains("result") || !reply["result"].contains("content"))
                throw std::runtime_error("MCP screenshot unavailable (native build needs --mcp)");
            for (const auto& item : reply["result"]["content"]) {
                if (item.value("type", "") == "text") {
                    const auto detail = nlohmann::json::parse(item.value("text", ""), nullptr, false);
                    if (detail.is_object() && detail.contains("message") && detail["message"].is_string())
                        error = detail["message"].get<std::string>();
                }
                if (item.value("type", "") != "image" || item.value("mimeType", "") != "image/png") continue;
                const auto bytes = tc::fromBase64(item.at("data").get<std::string>());
                if (bytes.size() < 8 || std::string(bytes.begin(), bytes.begin() + 8) != std::string("\x89PNG\r\n\x1a\n", 8))
                    throw std::runtime_error("MCP returned an invalid PNG");
                std::ofstream file(destination, std::ios::binary);
                file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
                if (!file) throw std::runtime_error("cannot save screenshot");
                captured = true;
                break;
            }
            if (!captured && error.empty()) error = "MCP did not return a screenshot";
        } catch (const std::exception& failure) { error = failure.what(); }
        call("tc_quit");
    } else error = "native app exited or MCP startup timed out (permission dialog may be open)";
    const auto quitDeadline = std::chrono::steady_clock::now() + 3s;
    while (running.load() && std::chrono::steady_clock::now() < quitDeadline)
        std::this_thread::sleep_for(50ms);
    // Reap stops only this launch's process group/job and joins the reader.
    return captured;
}
void viewScreenshot(const fs::path& path) {
#ifdef _WIN32
    // Use the desktop association, equivalent to start, without cmd quoting.
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
#ifdef __APPLE__
    std::vector<std::string> args{"open", path.string()};
#else
    std::vector<std::string> args{"xdg-open", path.string()};
#endif
    projectOps::launchDetached(args);
#endif
}
} // namespace share
