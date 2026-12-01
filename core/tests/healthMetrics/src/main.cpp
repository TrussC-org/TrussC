#include "../../common/tcWindowTest.h"
#include "../../common/tcCoreTest.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <limits>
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
void testFrameWindows(internal::WindowContext& ctx) {
    // Seed history in the past so public getters can exercise different windows
    // without sleeping. No frames follow the long interval.
    const auto now = steady_clock::now();
    internal::recordWindowFrame(ctx, now - 2250ms);
    internal::recordWindowFrame(ctx, now - 2s);
    const auto bucketStart = steady_clock::time_point(milliseconds(
        duration_cast<milliseconds>((now - 2s).time_since_epoch()).count() / 100 * 100));
    check("1 s window includes nine bucket steps", internal::maxWindowFrameMs(ctx, bucketStart + 999ms, 1.0) == 250.0);
    check("1 s window expires at tenth bucket step", internal::maxWindowFrameMs(ctx, bucketStart + 1s, 1.0) == -1.0);
    check("1 s window expires old hitch", getMaxFrameTime(1.0) == -1.0);
    check("3 s window retains old hitch", std::abs(getMaxFrameTime(3.0) - 0.25) < 0.000001);
    check("health keeps 1 s window", !health().contains("maxFrameMs"));
    check("zero window is invalid", getMaxFrameTime(0.0) == -1.0);
    check("negative window is invalid", getMaxFrameTime(-1.0) == -1.0);
    check("NaN window is invalid", getMaxFrameTime(std::numeric_limits<double>::quiet_NaN()) == -1.0);
    check("negative infinity window is invalid", getMaxFrameTime(-std::numeric_limits<double>::infinity()) == -1.0);
    check("positive subsecond window is accepted", internal::maxWindowFrameMs(ctx, now - 2s, 0.1) == 250.0);
    check("10 s window retains old hitch", internal::maxWindowFrameMs(ctx, now + 7s, 10.0) == 250.0);
    check("window above cap retains 10 s history", internal::maxWindowFrameMs(ctx, now + 7s, 30.0) == 250.0);
    check("window above cap expires at 10 s", internal::maxWindowFrameMs(ctx, now + 8s, 30.0) == -1.0);
    check("infinite window clamps to 10 s", internal::maxWindowFrameMs(ctx, now + 8s, std::numeric_limits<double>::infinity()) == -1.0);
    // Subsequent small intervals retain the hitch for 3 s, but not for 1 s.
    for (int i = 1; i <= 20; ++i) internal::recordWindowFrame(ctx, now - 2s + i * 100ms);
    check("active 1 s window drops hitch", std::abs(getMaxFrameTime(1.0) - 0.1) < 0.000001);
    check("active 3 s window retains hitch", std::abs(getMaxFrameTime(3.0) - 0.25) < 0.000001);
    check("public above cap matches 10 s", getMaxFrameTime(30.0) == getMaxFrameTime(10.0));
    // Wrap all 100 slots; no overwritten hitch can leak into a new epoch.
    for (int i = 1; i <= 101; ++i) internal::recordWindowFrame(ctx, now + i * 100ms);
    check("10 s ring rollover drops hitch", std::abs(internal::maxWindowFrameMs(ctx, now + 10100ms, 10.0) - 100.0) < 0.001);
    check("3 s idle window expires", internal::maxWindowFrameMs(ctx, now + 13100ms, 3.0) == -1.0);
    ctx.completedFrameSampled = false;
    for (auto& bucket : ctx.frameMaxBuckets) bucket = {};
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
    for (int i = 0; i < 10000; ++i) {
        if (i % 2 == 0) internal::resetWindowFrameInterval(ctx);
        internal::recordWindowFrame(ctx, steady_clock::now());
    }
    done.store(true);
    reader.join();
    check("concurrent public frame reads, resets and publication", valid.load());
    // No native presentation: neither an update nor a health poll creates a frame.
    internal::runWindowTick(steady_clock::now(), 0.25, false, &presentation, true);
    check("gated drawing drops pending interval", !ctx.completedFrameSampled);
}
void testIntentionalPauses() {
    tcCoreTest::WindowFixture fixture(303);
    auto& ctx = internal::currentWindowContext();
    const auto now = steady_clock::now();
    internal::recordWindowFrame(ctx, now - 12s);
    internal::resetWindowFrameInterval(ctx); // same hook used by hide/suspend
    check("suspension clears last completed frame", !ctx.completedFrameSampled && ctx.lastCompletedFrame == steady_clock::time_point{});
    internal::resetWindowFrameInterval(ctx); // visible/resume, even without paused ticks
    internal::recordWindowFrame(ctx, now);
    check("first resumed frame starts new interval", internal::maxWindowFrameMs(ctx, now) == -1.0);
    internal::recordWindowFrame(ctx, now + 16ms);
    check("hidden 12 s gap is excluded", internal::maxWindowFrameMs(ctx, now + 16ms) == 16.0);

    // Exercise native metadata transitions as well as the shared reset hook.
    auto metadata = internal::WindowRequestAccess::binding(*fixture.window).metadata;
    metadata.hidden = true;
    internal::publishWindowMetadata(*fixture.window, metadata);
    check("hidden metadata resets pending interval", !ctx.completedFrameSampled);
    metadata.hidden = false;
    internal::publishWindowMetadata(*fixture.window, metadata);
    check("visible metadata leaves new interval pending", !ctx.completedFrameSampled);
    internal::recordWindowFrame(ctx, now);
    metadata.trust_hidden_signals = true;
    metadata.iconified = true;
    internal::publishWindowMetadata(*fixture.window, metadata);
    check("minimized metadata resets pending interval", !ctx.completedFrameSampled);
    metadata.iconified = false;
    metadata.occluded = true;
    internal::publishWindowMetadata(*fixture.window, metadata);
    internal::recordWindowFrame(ctx, now);
    metadata.occluded = false;
    internal::publishWindowMetadata(*fixture.window, metadata);
    check("occlusion resume resets pending interval", !ctx.completedFrameSampled);
    internal::recordWindowFrame(ctx, now);
    internal::observeWindowVisibility(ctx, SAPP_EVENTTYPE_SUSPENDED);
    check("suspend event resets pending interval", !ctx.completedFrameSampled);
    internal::recordWindowFrame(ctx, now);
    internal::observeWindowVisibility(ctx, SAPP_EVENTTYPE_RESUMED);
    check("resume event resets pending interval", !ctx.completedFrameSampled);

    const internal::WindowTickPresentation presentation{[] {}, [] { return true; }, [] {}};
    setFps(EVENT_DRIVEN);
    internal::recordWindowFrame(ctx, steady_clock::now() - 12s);
    ctx.loop.redrawCount = 0;
    check("event-driven idle tick does not draw", !internal::runWindowTick(steady_clock::now(), 12.0, false, &presentation));
    redraw();
    const bool drawn = internal::runWindowTick(steady_clock::now(), 12.0, false, &presentation);
    const auto eventMs = health().value("maxFrameMs", -1.0);
    check("event-driven redraw excludes 12 s idle gap", drawn && eventMs >= 0.0 && eventMs < 1000.0);
    setIndependentFps(VSYNC, EVENT_DRIVEN);
    internal::recordWindowFrame(ctx, steady_clock::now() - 12s);
    redraw();
    const bool independentDrawn = internal::runWindowTick(steady_clock::now(), 12.0, false, &presentation);
    const auto independentMs = health().value("maxFrameMs", -1.0);
    check("independent event-driven draw excludes idle gap", independentDrawn && independentMs >= 0.0 && independentMs < 1000.0);
    // Work timing is deterministic at the sampling seam, even for the first frame.
    internal::recordWindowFrame(ctx, now + 20s, now + 18s);
    check("event-driven long work is retained", internal::maxWindowFrameMs(ctx, now + 20s) == 2000.0);

    setFps(VSYNC);
    check("leaving event-driven drops pending idle interval", !ctx.completedFrameSampled);
    // Real production callback stall while visible. No wall-time threshold filter.
    for (auto& bucket : ctx.frameMaxBuckets) bucket = {};
    internal::recordWindowFrame(ctx, steady_clock::now());
    auto stall = fixture.window->events().update.listen([] { sleepMillis(2000); });
    const bool stalled = internal::runWindowTick(steady_clock::now(), 0.016, false, &presentation);
    check("visible continuous update stall is counted", stalled && health().value("maxFrameMs", -1.0) >= 2000.0);
    setFps(EVENT_DRIVEN);
    for (auto& bucket : ctx.frameMaxBuckets) bucket = {};
    redraw();
    const bool eventStalled = internal::runWindowTick(steady_clock::now(), 12.0, false, &presentation);
    check("event-driven update stall is counted", eventStalled && health().value("maxFrameMs", -1.0) >= 2000.0);
}
void testProcess() {
    check("public CPU usage has no first interval", getCpuUsage() == -1.0);
    const auto first = health();
#ifdef __EMSCRIPTEN__
    check("Web public sentinels", getCpuTime() == -1.0 && getCpuUsage() == -1.0 && getThreadCount() == 0);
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
    const auto refreshedAt = steady_clock::now();
    const auto busy = health();
    check("public and MCP CPU baseline is shared", publicUsage == busy.value("cpuPercent", -1.0));
    std::printf("busy CPU percent=%.2f, iterations=%llu\n", busy.value("cpuPercent", -1.0), (unsigned long long)iterations);
    check("CPU time is positive and advances after work", busy.value("cpuSeconds", 0.0) > startCpu && busy.value("cpuSeconds", 0.0) > 0.0);
    check("one busy thread uses roughly a core", busy.value("cpuPercent", -1.0) > 50.0 && busy.value("cpuPercent", 1000.0) < 300.0);
    bool cached = true;
    double previousCpu = busy.value("cpuSeconds", 0.0);
    // Many logical clients polling inside one interval must see the same result.
    // Stay well inside the 0.5 s refresh interval even when health() is slow.
    for (int i = 0; i < 20 && steady_clock::now() - refreshedAt < 400ms; ++i) {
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
    {
        tcCoreTest::WindowFixture fixture;
        // Start with the process checks: the first health call has no CPU baseline.
        testProcess();
        testFrameWindows(internal::currentWindowContext());
        testFrames(internal::currentWindowContext());
    }
    testIntentionalPauses();
    return failures ? 1 : 0;
}
