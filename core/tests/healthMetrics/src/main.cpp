#include "../../common/tcWindowTest.h"
#include "../../common/tcCoreTest.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

using namespace tc;
using namespace std::chrono;

namespace {
int failures = 0;
void check(const char* name, bool ok) {
    std::printf("%s: %s\n", name, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}
json health(int window = 0) {
    json request = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
                    {"params", {{"name", "tc_get_health"}, {"arguments", json::object()}}}};
    if (window) request["params"]["arguments"]["window"] = window;
    const auto reply = json::parse(mcp::internal::Server::instance().processMessage(request.dump()));
    return json::parse(reply.at("result").at("content").at(0).at("text").get<std::string>());
}
void testFrames(internal::WindowContext& ctx) {
    const auto now = steady_clock::now();
    check("public no frame interval sentinel", getMaxFrameTime() == -1.0);
    check("no completed frame interval is omitted", !health().contains("maxFrameMs"));
    internal::recordWindowFrame(ctx, now - 250ms);
    internal::recordWindowFrame(ctx, now);
    check("health reports injected 250 ms hitch", std::abs(health().value("maxFrameMs", -1.0) - 250.0) < 0.001);
    check("public frame time uses seconds", std::abs(getMaxFrameTime() - 0.25) < 0.000001);
    {
        tcCoreTest::WindowFixture second(202);
        check("MCP selects addressed window for public max", std::abs(health(101).value("maxFrameMs", -1.0) - 250.0) < 0.001);
        check("MCP omits unsampled second window", !health(202).contains("maxFrameMs"));
        auto owner = std::make_shared<internal::AppOwner>();
        owner->context = &ctx;
        internal::AppOwnerScope selected(owner);
        check("public max resolves callback owner among multiple windows", std::abs(getMaxFrameTime() - 0.25) < 0.000001);
    }
    internal::recordWindowFrame(ctx, now + 16ms);
    check("short frame preserves recent hitch", internal::maxWindowFrameMs(ctx, now + 16ms) == 250.0);
    // Keep drawing past the window so the hitch expires while new intervals remain.
    for (int i = 2; i <= 70; ++i) internal::recordWindowFrame(ctx, now + i * 16ms);
    check("hitch expires from rolling window", std::abs(internal::maxWindowFrameMs(ctx, now + 1120ms) - 16.0) < 0.001);
    check("idle window omits stale value", internal::maxWindowFrameMs(ctx, now + 2120ms) < 0.0);
    check("another window has independent frame history", internal::maxWindowFrameMs(internal::nonWindowContext(), now) < 0.0);
    ctx.completedFrameSampled = false;
    for (auto& bucket : ctx.frameMaxBuckets) bucket = {};
    internal::recordWindowFrame(ctx, steady_clock::now() - 2s);
    check("public idle frame sentinel", getMaxFrameTime() == -1.0);
    check("health omits idle window", !health().contains("maxFrameMs"));
    ctx.lastCompletedFrame = steady_clock::now() - 250ms;
    setFps(VSYNC);
    const internal::WindowTickPresentation presentation{[] {}, [] { return true; }, [] {}};
    const bool drawn = internal::runWindowTick(steady_clock::now(), 0.25, false, &presentation);
    const auto completed = health();
    check("production frame completion records hitch", drawn && completed.value("maxFrameMs", -1.0) >= 250.0);
    std::atomic<bool> reading{false}, done{false};
    std::atomic<bool> valid{true};
    std::thread reader([&] {
        reading.store(true);
        while (!done.load()) {
            const double seconds = getMaxFrameTime();
            if (!(seconds == -1.0 || (std::isfinite(seconds) && seconds >= 0.0))) valid.store(false);
        }
    });
    while (!reading.load()) std::this_thread::yield();
    for (int i = 0; i < 10000; ++i) internal::recordWindowFrame(ctx, steady_clock::now());
    done.store(true);
    reader.join();
    check("concurrent public frame reads and publication", valid.load());
    // No native presentation: neither an update nor a health poll creates a frame.
    const auto lastFrame = ctx.lastCompletedFrame;
    internal::runWindowTick(steady_clock::now(), 0.25, false, &presentation, true);
    check("gated drawing leaves frame sample unchanged", ctx.lastCompletedFrame == lastFrame);
}
void testProcess() {
    check("public CPU usage has no first interval", getCpuUsage() == -1.0);
    const auto first = health();
#ifdef __EMSCRIPTEN__
    check("Web public sentinels", getCpuTime() == 0.0 && getCpuUsage() == -1.0 && getThreadCount() == 0);
    check("Web omits process metrics", !first.contains("cpuSeconds") && !first.contains("cpuPercent") && !first.contains("threads"));
#else
    check("first CPU interval is omitted", !first.contains("cpuPercent"));
    check("CPU seconds and thread count are available", first.contains("cpuSeconds") && first.value("threads", 0) > 0);
    if (!first.contains("cpuSeconds")) return;
    const double startCpu = first.at("cpuSeconds");
    check("public CPU seconds and threads", getCpuTime() >= startCpu && getThreadCount() == first.at("threads"));
    // No health polling during the busy interval: the baseline must survive it.
    const auto start = steady_clock::now();
    uint64_t iterations = 0;
    while (steady_clock::now() - start < 1200ms) ++iterations;
    const double publicUsage = getCpuUsage();
    const auto busy = health();
    check("public and MCP CPU baseline is shared", publicUsage == busy.value("cpuPercent", -1.0));
    std::printf("busy CPU percent=%.2f, iterations=%llu\n", busy.value("cpuPercent", -1.0), (unsigned long long)iterations);
    check("CPU time is positive and advances after work", busy.value("cpuSeconds", 0.0) > startCpu && busy.value("cpuSeconds", 0.0) > 0.0);
    check("one busy thread uses roughly a core", busy.value("cpuPercent", -1.0) > 50.0 && busy.value("cpuPercent", 1000.0) < 300.0);
    bool cached = true;
    double previousCpu = busy.value("cpuSeconds", 0.0);
    // Many logical clients polling inside one interval must see the same result.
    for (int i = 0; i < 20; ++i) {
        const auto sample = health();
        cached &= sample.at("cpuPercent") == busy.at("cpuPercent");
        cached &= getCpuUsage() == publicUsage;
        cached &= sample.value("cpuSeconds", 0.0) >= previousCpu;
        previousCpu = sample.value("cpuSeconds", 0.0);
    }
    check("rapid clients share cached percent and monotonic CPU", cached);
    std::this_thread::sleep_for(1100ms);
    const auto idle = health();
    check("public idle CPU usage", getCpuUsage() == idle.value("cpuPercent", -1.0) && getCpuUsage() < 40.0);
    check("unpolled idle interval dilutes CPU usage", idle.value("cpuPercent", 1000.0) < 40.0);
    const auto beforeThread = health();
    std::atomic<bool> ready{false}, stop{false};
    std::thread worker([&] {
        ready.store(true);
        while (!stop.load()) std::this_thread::sleep_for(1ms);
    });
    while (!ready.load()) std::this_thread::yield();
    const auto duringThread = health();
    check("public thread count increases", getThreadCount() > beforeThread.value("threads", 0));
    check("thread count increases while worker lives", duringThread.value("threads", 0) > beforeThread.value("threads", 0));
    stop.store(true);
    worker.join();
#endif
}
}

TC_CORE_TEST_MAIN() {
    tcCoreTest::WindowFixture fixture;
    // Start with the process checks: the first health call has no CPU baseline.
    testProcess();
    testFrames(internal::currentWindowContext());
    return failures ? 1 : 0;
}
