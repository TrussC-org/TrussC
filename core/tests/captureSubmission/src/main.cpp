#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
using namespace std;
using namespace tc;
namespace {
int failures = 0;
fs::path sandbox;
atomic<bool> exitWriteFailed{false};
EventListener exitLog;
bool exitRequested = false;
void check(const char* label, bool ok) {
    printf("%s: %s\n", label, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}
struct ScreenshotApp : App {
    EventListener listener;
    int saved = 0;
#ifndef __EMSCRIPTEN__
    std::future<mcp::internal::ReplyThunk> mcpSave;
#endif
    bool requested = false;
    void setup() override {
        listener = onScreenshotSave().listen([this](ScreenshotSaveEventArgs& args) {
            if (args.path == sandbox / "exit.png") {
                check("exit screenshot completion stays on main", isMainThread());
                if (!args.result) exitWriteFailed = true;
                return; // Exit may report cancellation before the run ends.
            }
            check("shot completes on main and makes a decodable file", isMainThread() && args.result && fs::exists(args.path));
            Pixels pixels;
            check("shot contains the presented frame", pixels.load(args.path) && pixels.getWidth() == getFramebufferWidth() && pixels.getHeight() == getFramebufferHeight() && pixels.getData()[0] == 255);
            if (args.path.filename() != "mcp.png") ++saved;
        });
    }
    void update() override {
        if (saved != 5) return;
#ifndef __EMSCRIPTEN__
        if (!mcpSave.valid() || mcpSave.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        check("real MCP save replies after file exists", fs::exists(sandbox / "mcp.png"));
        const auto response = Json::parse(std::async(std::launch::async, mcpSave.get()).get());
        check("real MCP save reports success", !response["result"].value("isError", false));
#endif
        exitRequested = true;
        saveScreenshot(sandbox / "exit.png");
        exitApp();
    }
    void draw() override {
        clear(1, 0, 0);
        if (!requested) {
            requested = true;
#ifndef __EMSCRIPTEN__
            mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
            const Json request = {{"jsonrpc", "2.0"}, {"id", 70}, {"method", "tools/call"},
                {"params", {{"name", "tc_save_screenshot"}, {"arguments", {{"path", (sandbox / "mcp.png").string()}}}}}};
            auto promise = std::make_shared<std::promise<mcp::internal::ReplyThunk>>();
            mcpSave = promise->get_future();
            mcp::internal::getHttpChannel().send(mcp::McpRequest{request.dump(), promise});
            mcp::processHttpQueue();
#endif
            // A small batch also exercises the writer queue without a four-shot ceiling.
            for (int i = 0; i < 4; ++i) check("saveScreenshot queues", saveScreenshot(sandbox / (to_string(i) + ".png")));
            // Exercise the deprecated alias while keeping the test build quiet.
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#endif
            saveScreenshotAsync(sandbox / "4.png");
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif
        }
    }
    void cleanup() override { check("five screenshot completions before exit", saved == 5); }
};
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc < 2) { printf("SKIP: use --gpu-check with a display (Xvfb supported)\n"); return 0; }
    sandbox = fs::absolute("screenshot-smoke");
    fs::remove_all(sandbox);
    fs::create_directories(sandbox);
    // After the run ends, teardown cancellation is reported by Warning instead
    // of delivering another screenshot completion to the app.
    exitLog = getLogger().onLog.listen([](LogEventArgs& args) {
        if (args.level == LogLevel::Warning &&
            args.message.find((sandbox / "exit.png").string()) != string::npos)
            exitWriteFailed = true;
    });
    // Register before runApp creates the resource host: atexit runs in reverse
    // order, so this checks after both app shutdown and process worker drain,
    // including on platforms where runApp never returns.
    atexit([] {
        const bool reportedFailure = exitWriteFailed.load();
        Pixels pixels;
        const bool written = fs::exists(sandbox / "exit.png") && pixels.load(sandbox / "exit.png") &&
            pixels.getWidth() == 32 && pixels.getHeight() == 32;
        printf("exit.png disposition: %s\n", written ? "written" : reportedFailure ? "reported failure" : "missing");
        check("exit drains screenshot work", exitRequested && (written || reportedFailure));
        fs::remove_all(sandbox);
        fflush(nullptr);
        if (failures) std::_Exit(1);
    });
    WindowSettings settings; settings.setSize(32, 32); settings.setHighDpi(false);
    if (argc > 2 && string(argv[2]) == "--msaa4") settings.sampleCount = 4;
    return tcCoreTest::runDisplayTest<ScreenshotApp>(settings, failures);
}
