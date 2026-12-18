#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcWindowTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstdio>

namespace {
using namespace tc;
using Clock = std::chrono::steady_clock;
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
#ifndef __EMSCRIPTEN__
using Future = std::future<mcp::internal::ReplyThunk>;
bool ready(Future& future) { return future.valid() && future.wait_for(std::chrono::seconds(0)) == std::future_status::ready; }
Future enqueue(int id, Json args, const char* tool = "tc_get_screenshot") {
    const Json request = {{"jsonrpc", "2.0"}, {"id", id}, {"method", "tools/call"},
        {"params", {{"name", tool}, {"arguments", std::move(args)}}}};
    auto promise = std::make_shared<std::promise<mcp::internal::ReplyThunk>>();
    auto future = promise->get_future();
    mcp::internal::getHttpChannel().send(mcp::McpRequest{request.dump(), promise});
    mcp::processHttpQueue();
    return future;
}
Json reply(Future& future) {
    check("reply completed", ready(future));
    if (!ready(future)) return Json::object();
    return Json::parse(std::async(std::launch::async, future.get()).get());
}
Pixels decode(const Json& result) {
    Pixels pixels;
    const auto& content = result.at("result").at("content").at(0);
    if (!content.contains("data")) {
        std::printf("unexpected image reply: %s\n", result.dump().c_str());
        check("reply contains image data", false);
        return pixels;
    }
    const auto bytes = fromBase64(content.at("data").get<std::string>());
    check("PNG decodes", bool(pixels.loadFromMemory(bytes.data(), int(bytes.size()))));
    return pixels;
}
void configureMcp() {
    auto& server = mcp::internal::Server::instance();
    if (!server.hasTool("tc_get_screenshot")) mcp::internal::registerStandardTools(server);
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
    mcp::stopHttpServer();
    mcp::internal::resetHttpChannel();
}
struct MockCapture : internal::WindowCaptureBackend {
    int starts = 0, width = 0;
    bool completed = false;
    const void* buffer = nullptr;
    std::weak_ptr<void> lease;
    std::shared_ptr<void> nativeLease;
    bool start(int requested, const std::shared_ptr<internal::WindowCaptureBuffer>& image,
               const std::shared_ptr<void>& credit) override {
        ++starts;
        width = requested > 0 ? (std::min)(320, requested) : 320;
        internal::allocateWindowCapture(*image, width, width*3/4);
        buffer = image->pixels->getData(); lease = credit; nativeLease = credit;
        std::memset(image->pixels->getData(), 127, image->pixels->getTotalBytes());
        return true;
    }
    PollState poll() override {
        if (completed) nativeLease.reset();
        return completed ? PollState::Complete : PollState::Pending;
    }
};
void saveChecks() {
    internal::appRunToken() = std::make_shared<std::atomic<bool>>(true);
    const auto directory = fs::temp_directory_path() / "tc-unified-capture";
    fs::remove_all(directory);
    fs::create_directories(directory);
    int completions = 0;
    auto listener = onScreenshotSave().listen([&](ScreenshotSaveEventArgs& e) {
        ++completions;
        check("save completion on main", isMainThread());
        if (e.result) check("successful save event follows file write", fs::exists(e.path));
    });
    auto pumpUntil = [](auto condition) {
        const auto deadline = Clock::now() + std::chrono::seconds(10);
        while (!condition() && Clock::now() < deadline) {
            mcp::internal::drainDeferredResponses(nullptr, false);
            internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
            std::this_thread::yield();
        }
        check("writer finishes before watchdog", condition());
    };
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        auto mock = std::make_shared<MockCapture>();
        ctx.windowCaptures.backend = mock;
        check("public save queues", saveScreenshot(directory / "public.png"));
        auto image = enqueue(30, {{"window", 101}, {"width", 80}});
        auto saved = enqueue(31, {{"window", 101}, {"path", (directory / "mcp.png").string()}}, "tc_save_screenshot");
        mcp::internal::drainDeferredResponses(&ctx);
        check("public save, MCP save and image share one full-size transfer", mock->starts == 1 && mock->width == 320);
        check("save does not reply while readback is pending", !ready(saved) && !fs::exists(directory / "mcp.png"));
        mock->completed = true;
        mcp::internal::drainDeferredResponses(&ctx);
        internal::captureScreenshots(ctx.asyncScreenshots);
        pumpUntil([&] { return ready(saved) && completions == 2; });
        const auto result = reply(saved);
        check("MCP success reply follows Writer and file exists", !result["result"].value("isError", false) && fs::exists(directory / "mcp.png"));
        Pixels file;
        check("saved file retains full resolution", file.load(directory / "mcp.png") && file.getWidth() == 320 && file.getHeight() == 240);
        check("image sharing full capture still returns requested width", decode(reply(image)).getWidth() == 80);
        auto failed = enqueue(32, {{"window", 101}, {"path", (directory / "write-error.png").string()}}, "tc_save_screenshot");
        fs::create_directory(directory / "write-error.png"); // change after call-time admission
        mcp::internal::drainDeferredResponses(&ctx);
        mcp::internal::drainDeferredResponses(&ctx);
        pumpUntil([&] { return ready(failed) && completions == 3; });
        check("MCP reports Writer failure", reply(failed)["result"].value("isError", false));
        mock->completed = false;
        auto expired = enqueue(33, {{"window", 101}, {"path", (directory / "expired.png").string()}}, "tc_save_screenshot");
        mcp::internal::drainDeferredResponses(&ctx);
        const auto deadline = mcp::internal::deferredResponses().front().deadline;
        mcp::internal::drainDeferredResponses(&ctx, false, deadline);
        check("MCP save keeps five-second expiry", reply(expired)["result"].value("isError", false));
        check("timed-out save retains native admission", !mock->lease.expired());
        mock->completed = true;
        internal::advanceWindowCaptures(&ctx);
        check("expired save does not start a late write", !fs::exists(directory / "expired.png") && mock->lease.expired());
    }
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        ctx.windowCaptures.backend = std::make_shared<MockCapture>();
        const int before = completions;
        check("hidden-window save queues", saveScreenshot(directory / "hidden.png"));
        internal::failWindowCaptures(ctx, false);
        check("hidden secondary keeps an unstarted app save", ctx.asyncScreenshots.pending.size() == 1 && completions == before);
        internal::advanceWindowCaptures(&ctx);
        internal::failWindowCaptures(ctx, false);
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        check("hide during native capture reports failure", completions == before + 1 && !fs::exists(directory / "hidden.png"));
    }
    const int beforeClose = completions;
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        ctx.windowCaptures.backend = std::make_shared<MockCapture>();
        check("pending close save queues", saveScreenshot(directory / "closed.png"));
        internal::advanceWindowCaptures(&ctx);
    }
    internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
    check("close during native readback delivers one failure", completions == beforeClose + 1 && !fs::exists(directory / "closed.png"));
    {
        tcCoreTest::WindowFixture fixture;
        sapp_tc_window_metadata metadata{};
        metadata.trust_hidden_signals = true; metadata.occluded = true;
        internal::publishWindowMetadata(*fixture.window, metadata);
        auto hidden = enqueue(34, Json::object());
        const auto result = reply(hidden).dump();
        check("omitted hidden window error names resolved id", result.find("window 101 is not visible") != std::string::npos);
    }
    fs::remove_all(directory);
}
void unitChecks() {
    getMainThreadId();
    configureMcp();
    saveChecks();
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        auto mock = std::make_shared<MockCapture>();
        ctx.windowCaptures.backend = mock;
        auto first = enqueue(1, {{"window", 101}, {"width", 80}});
        auto second = enqueue(2, {{"window", 101}, {"width", 160}});
        mcp::internal::drainDeferredResponses(&ctx);
        check("two same-frame requests issue one capture at largest width", mock->starts == 1 && mock->width == 160);
        check("native pending does not answer either reply", !ready(first) && !ready(second));
        mcp::internal::drainDeferredResponses(&ctx);
        check("pending poll issues no second readback", mock->starts == 1 && !ready(first));
        mock->completed = true;
        mcp::internal::drainDeferredResponses(&ctx);
        auto a = decode(reply(first)), b = decode(reply(second));
        check("requested image dimensions", a.getWidth() == 80 && a.getHeight() == 60 && b.getWidth() == 160 && b.getHeight() == 120);
        const void* previous = mock->buffer;
        auto third = enqueue(3, {{"window", 101}, {"width", 160}});
        mcp::internal::drainDeferredResponses(&ctx);
        check("pixel storage reused after workers release it", mock->buffer == previous && ctx.windowCaptures.buffers.size() == 1);
        mcp::internal::drainDeferredResponses(&ctx);
        reply(third);
        auto held = internal::queueWindowCapture(ctx, 160);
        internal::advanceWindowCaptures(&ctx);
        internal::advanceWindowCaptures(&ctx);
        auto concurrent = internal::queueWindowCapture(ctx, 160);
        internal::advanceWindowCaptures(&ctx);
        check("an encoder's pixel buffer is not overwritten by the next capture", mock->buffer != held->image->pixels->getData());
        internal::advanceWindowCaptures(&ctx);
        held.reset(); concurrent.reset();
        auto thumbnail = enqueue(4, {{"window", 101}, {"width", 32}});
        auto full = enqueue(5, {{"window", 101}});
        mcp::internal::drainDeferredResponses(&ctx);
        check("omitted width coalesces at full resolution", mock->width == 320);
        mcp::internal::drainDeferredResponses(&ctx);
        check("coalesced full-size reply", decode(reply(full)).getWidth() == 320);
        reply(thumbnail);
        mock->completed = false;
        auto expiring = enqueue(6, {{"window", 101}});
        mcp::internal::drainDeferredResponses(&ctx);
        auto deadline = mcp::internal::deferredResponses().front().deadline;
        mcp::internal::drainDeferredResponses(&ctx, true, deadline);
        check("five-second expiry also covers an in-flight capture", reply(expiring)["result"].value("isError", false));
        check("native transfer retains admission after timeout", !mock->lease.expired());
        mock->completed = true;
        internal::advanceWindowCaptures(&ctx);
        check("native completion releases its retained admission", mock->lease.expired());
        auto hidden = enqueue(7, {{"window", 101}});
        mcp::internal::drainDeferredResponses(&ctx);
        internal::failWindowCaptures(ctx);
        mcp::internal::drainDeferredResponses(&ctx, false);
        check("hidden in-flight capture answers an error without another frame", reply(hidden)["result"].value("isError", false));
    }
    Future closed;
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        ctx.windowCaptures.backend = std::make_shared<MockCapture>();
        closed = enqueue(8, {{"window", 101}});
        mcp::internal::drainDeferredResponses(&ctx);
        check("capture pending at window teardown", !ready(closed));
    }
    check("close with capture in flight answers an error", reply(closed)["result"].value("isError", false));
    {
        tcCoreTest::WindowFixture fixture;
        fixture.window->setApp<App>();
        internal::applyPendingAppForTests(*fixture.window);
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        ctx.windowCaptures.backend = std::make_shared<MockCapture>();
        auto reloading = enqueue(9, {{"window", 101}});
        mcp::internal::drainDeferredResponses(&ctx);
        internal::WindowRequestAccess::endApp(*fixture.window);
        mcp::internal::drainDeferredResponses(nullptr, false);
        check("App unload with capture in flight answers an error", reply(reloading)["result"].value("isError", false));
    }
    check("mip selection never reads less than requested width", internal::windowCaptureMip(1920, 512) == 1 &&
        internal::windowCaptureMip(1920, 0) == 0 && internal::windowCaptureMip(100, 1000000) == 0);
}

// Hold delivery, while submitting the real native readback, so close testing
// does not depend on how quickly a software or hardware GPU finishes.
struct HeldNativeCapture : internal::WindowCaptureBackend {
    std::shared_ptr<internal::WindowCaptureBackend> native = internal::makeWindowCaptureBackend();
    bool started = false;
    bool start(int width, const std::shared_ptr<internal::WindowCaptureBuffer>& image,
               const std::shared_ptr<void>& lease) override {
        started = native && native->start(width, image, lease);
        return started;
    }
    PollState poll() override { return PollState::Pending; }
};

// Descriptive before/after harness: no timing thresholds affect the verdict.
// The sync variant reproduces the old main-thread capture + file encoder.
bool synchronousSaveBenchmark = false;
struct SaveBenchmarkApp : App {
    EventListener after;
    Future pending;
    fs::path destination;
    int completed = 0;
    std::vector<double> mainCosts, intervals;
    Clock::time_point previous, deadline;
    static void print(const char* label, std::vector<double> values) {
        if (values.empty()) return;
        std::sort(values.begin(), values.end());
        double sum = 0; for (double value : values) sum += value;
        std::printf("SAVE BENCH %s %s n=%zu mean=%.3f p50=%.3f p99=%.3f max=%.3f ms\n",
            synchronousSaveBenchmark ? "sync-before" : "async-after", label, values.size(),
            sum/values.size(), values[values.size()/2], values[(values.size()-1)*99/100], values.back());
    }
    void setup() override {
        configureMcp();
        destination = fs::temp_directory_path() / "tc-save-benchmark.png";
        deadline = Clock::now() + std::chrono::seconds(60);
        after = events().afterFrame.listen([this] {
            const auto begin = Clock::now();
            if (synchronousSaveBenchmark) {
                Pixels pixels;
                check("baseline capture", captureWindow(pixels));
                check("baseline write", bool(internal::writeScreenshotPixels(pixels, destination)));
                ++completed;
            } else {
                if (!pending.valid()) pending = enqueue(100 + completed,
                    {{"path", destination.string()}}, "tc_save_screenshot");
                mcp::internal::drainDeferredResponses(&internal::currentWindowContext());
                if (ready(pending)) {
                    check("benchmark save reply after file", fs::exists(destination));
                    const auto result = reply(pending);
                    check("benchmark save success", !result["result"].value("isError", false));
                    ++completed;
                }
            }
            mainCosts.push_back(std::chrono::duration<double, std::milli>(Clock::now()-begin).count());
            if (completed == 40) { print("main-thread", mainCosts); print("frame-interval", intervals); exitApp(); }
        });
    }
    void update() override {
        const auto now = Clock::now();
        if (previous != Clock::time_point{}) intervals.push_back(std::chrono::duration<double, std::milli>(now-previous).count());
        previous = now;
        if (now > deadline) { check("save benchmark watchdog", false); exitApp(1); }
    }
    void draw() override {
        clear(0.125f, 0.25f, 0.5f);
        setColor(1, 0.25f, 0.125f); drawRect(0, 0, getWindowWidth()/2, getWindowHeight()/2);
        setColor(0.125f, 0.875f, 0.25f); drawRect(getWindowWidth()/2, getWindowHeight()/2, getWindowWidth()/2, getWindowHeight()/2);
    }
    void cleanup() override { fs::remove(destination); }
};
bool benchmark = false, synchronous = false;
std::vector<double> samples;
struct CaptureApp : App {
    EventListener after;
    Future first, second, oversized, closing;
    std::shared_ptr<Window> secondary;
    EventListener secondaryDraw, secondaryAfter;
    std::shared_ptr<internal::WindowCaptureRequest> a, b;
    Pixels reference;
    int phase = 0;
    std::shared_ptr<internal::WindowCaptureBackend> native;
    std::shared_ptr<internal::WindowCaptureBuffer> benchmarkImage;
    bool inFlight = false;
    Clock::time_point limit;
    void setup() override {
        configureMcp();
        limit = Clock::now() + std::chrono::seconds(30);
        after = events().afterFrame.listen([this] {
            auto& ctx = internal::currentWindowContext();
            if (benchmark) {
                if (synchronous) {
                    Pixels pixels;
                    const auto begin = Clock::now();
                    captureWindow(pixels);
                    samples.push_back(std::chrono::duration<double, std::milli>(Clock::now()-begin).count());
                } else {
                    if (!native) {
                        native = internal::makeWindowCaptureBackend();
                        benchmarkImage = std::make_shared<internal::WindowCaptureBuffer>();
                        benchmarkImage->pixels = std::make_shared<Pixels>();
                    }
                    if (inFlight) {
                        const auto begin = Clock::now();
                        const auto status = native->poll();
                        samples.back() += std::chrono::duration<double, std::milli>(Clock::now()-begin).count();
                        if (status == internal::WindowCaptureBackend::PollState::Failed) { check("benchmark readback", false); exitApp(1); return; }
                        inFlight = status == internal::WindowCaptureBackend::PollState::Pending;
                    } else {
                        const auto begin = Clock::now();
                        inFlight = native->start(512, benchmarkImage, {});
                        samples.push_back(std::chrono::duration<double, std::milli>(Clock::now()-begin).count());
                        if (!inFlight) { check("benchmark issue", false); exitApp(1); return; }
                    }
                }
                if (samples.size() >= 101) {
                    samples.pop_back();
                    std::sort(samples.begin(), samples.end());
                    double total = 0; for (double value : samples) total += value;
                    std::printf("BENCH %s n=%zu mean=%.4f p50=%.4f p99=%.4f max=%.4f ms (issue + polls + CPU copy)\n",
                        synchronous ? "sync-full" : "async-512", samples.size(), total/samples.size(), samples[50], samples[98], samples.back());
                    exitApp();
                }
                return;
            }
            if (phase == 0) {
                check("reference full-resolution synchronous capture", grabScreen(reference));
                // Queue the production MCP handlers, plus observable shared
                // buffer requests; the framework drain follows this listener.
                first = enqueue(11, {{"width", 80}});
                second = enqueue(12, {{"width", 160}});
                a = internal::queueWindowCapture(ctx, 80);
                b = internal::queueWindowCapture(ctx, 160);
                phase = 1;
            }
        });
    }
    void cleanup() override { native.reset(); }
    void draw() override {
        clear(0.125f, 0.25f, 0.5f);
        setColor(1, 0.25f, 0.125f); drawRect(0, 0, getWindowWidth()/2, getWindowHeight()/2);
        setColor(0.125f, 0.875f, 0.25f); drawRect(getWindowWidth()/2, getWindowHeight()/2, getWindowWidth()/2, getWindowHeight()/2);
    }
    void update() override {
        if (Clock::now() >= limit) { check("capture completes before watchdog", false); exitApp(1); return; }
        if (benchmark) return;
        if (phase == 4) {
            if (!ready(closing)) return;
            check("real native capture closed in flight answers an error", reply(closing)["result"].value("isError", false));
            phase = 5;
            exitApp();
            return;
        }
        if (phase == 2) {
            if (!ready(oversized)) return;
            const auto full = decode(reply(oversized));
            check("external width cannot upscale or exceed window size", full.getWidth() == reference.getWidth() && full.getHeight() == reference.getHeight());
            phase = 3;
            secondary = createWindow(WindowSettings().setSize(320, 240).setHighDpi(false));
            check("secondary window created", bool(secondary));
            if (!secondary) { exitApp(1); return; }
            secondaryDraw = secondary->events().draw.listen([] { clear(1, 0, 0); });
            secondaryAfter = secondary->events().afterFrame.listen([this] {
                if (phase != 3) return;
                auto& ctx = internal::WindowRequestAccess::context(*secondary);
                auto held = std::make_shared<HeldNativeCapture>();
                ctx.windowCaptures.backend = held;
                closing = enqueue(21, {{"window", internal::WindowRequestAccess::creationId(*secondary)}, {"width", 80}});
                mcp::internal::drainDeferredResponses(&ctx);
                check("real native capture issued before close", held->started && !ready(closing));
                phase = 4;
                secondary->close();
            });
            return;
        }
        if (phase != 1 || !ready(first) || !ready(second)) return;
        const auto pixels = decode(reply(first));
        const auto larger = decode(reply(second));
        check("real MCP requested dimensions", pixels.getWidth() == 80 && pixels.getHeight() == 60 && larger.getWidth() == 160 && larger.getHeight() == 120);
        check("same-frame requests share the same readback buffer", a->done && b->done && a->image && a->image == b->image);
        std::vector<unsigned char> expected;
        mcp::internal::downscaleImage(reference.getData(), reference.getWidth(), reference.getHeight(), 4, expected, 80, 60);
        uint64_t difference = 0;
        if (pixels.getTotalBytes() == expected.size()) {
            for (size_t i = 0; i < expected.size(); ++i) difference += std::abs(int(expected[i])-pixels.getData()[i]);
        } else difference = expected.size()*255;
        check("GPU thumbnail matches full capture downscaled (loose tolerance)", difference <= expected.size()*8);
        oversized = enqueue(13, {{"width", 2147483647}});
        phase = 2;
    }
};
#endif
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
#ifndef __EMSCRIPTEN__
    if (argc > 1 && (std::string(argv[1]) == "--benchmark-save-sync" || std::string(argv[1]) == "--benchmark-save-async")) {
        synchronousSaveBenchmark = std::string(argv[1]) == "--benchmark-save-sync";
        WindowSettings settings;
        settings.setSize(1920, 1080).setHighDpi(false);
        return tcCoreTest::runDisplayTest<SaveBenchmarkApp>(settings, failures);
    }
    if (argc > 1 && std::string(argv[1]) != "--unit") {
        benchmark = std::string(argv[1]) == "--benchmark-sync" || std::string(argv[1]) == "--benchmark-async";
        synchronous = std::string(argv[1]) == "--benchmark-sync";
        WindowSettings settings;
        settings.setSize(benchmark ? 1920 : 320, benchmark ? 1080 : 240).setHighDpi(false);
        if (argc > 2 && std::string(argv[2]) == "--msaa4") settings.sampleCount = 4;
        return tcCoreTest::runDisplayTest<CaptureApp>(settings, failures);
    }
    unitChecks();
#else
    (void)argc; (void)argv;
#endif
    return failures ? 1 : 0;
}
