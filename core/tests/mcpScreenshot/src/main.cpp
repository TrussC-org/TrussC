#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcWindowTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstdio>
#include <random>

namespace {
using namespace tc;
using Clock = std::chrono::steady_clock;
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
void referenceDownscaleImage(const unsigned char* src, int srcW, int srcH, int channels,
                    std::vector<unsigned char>& dst, int dstW, int dstH) {
    if (dstW <= 0 || dstH <= 0 || channels <= 0) throw std::runtime_error("invalid image dimensions");
    dst.resize(size_t(dstW) * dstH * channels);
    for (int y = 0; y < dstH; ++y) {
        int sy0 = int(size_t(y) * srcH / dstH);
        int sy1 = std::max(int(size_t(y + 1) * srcH / dstH), sy0 + 1);
        for (int x = 0; x < dstW; ++x) {
            int sx0 = int(size_t(x) * srcW / dstW);
            int sx1 = std::max(int(size_t(x + 1) * srcW / dstW), sx0 + 1);
            uint64_t acc[4] = {0, 0, 0, 0};
            for (int sy = sy0; sy < sy1; ++sy) {
                const unsigned char* p = src + (size_t(sy) * srcW + sx0) * channels;
                for (int sx = sx0; sx < sx1; ++sx, p += channels)
                    for (int c = 0; c < channels; ++c) acc[c] += p[c];
            }
            uint64_t n = uint64_t(sy1 - sy0) * (sx1 - sx0);
            unsigned char* o = &dst[(size_t(y) * dstW + x) * channels];
            for (int c = 0; c < channels; ++c) o[c] = (unsigned char)(acc[c] / n);
        }
    }
}

void downscaleChecks() {
    std::mt19937 random(2017);
    bool exact = true;
    int cases = 0;
    auto compare = [&](int width, int height, int channels, int outWidth, int outHeight, int pattern) {
        std::vector<unsigned char> source(size_t(width) * height * channels);
        for (auto& value : source) value = pattern < 0 ? static_cast<unsigned char>(random())
                                                      : static_cast<unsigned char>(pattern);
        std::vector<unsigned char> expected, actual;
        referenceDownscaleImage(source.data(), width, height, channels, expected, outWidth, outHeight);
        mcp::internal::downscaleImage(source.data(), width, height, channels, actual, outWidth, outHeight);
        if (expected != actual) {
            std::printf("box mismatch: %dx%d/%d -> %dx%d pattern=%d\n",
                        width, height, channels, outWidth, outHeight, pattern);
            exact = false;
        }
        ++cases;
    };
    for (int i = 0; i < 600; ++i) {
        const int width = 1 + random() % 4000;
        const int height = i % 5 == 0 ? 1 : 1 + random() % (i % 11 == 0 ? 4000 : 129);
        const double ratio = i % 7 == 0 ? 1.0 : i % 7 == 1 ? 20.0 : 1.0 + (random() % 19001) / 1000.0;
        compare(width, height, 1 + i % 4, std::max(1, int(width / ratio)),
                std::max(1, int(height / ratio)), -1);
    }
    for (int channels = 1; channels <= 4; ++channels) {
        for (int pattern : {-1, 0, 1, 127, 254, 255}) {
            compare(1, 1, channels, 1, 1, pattern);
            compare(1, 4000, channels, 1, 201, pattern);
            compare(4000, 1, channels, 4000, 1, pattern);
            compare(4000, 1, channels, 201, 1, pattern);
            compare(257, 257, channels, 1, 1, pattern); // division fallback
            compare(64, 64, channels, 1, 1, pattern); // reciprocal bound
            compare(65, 65, channels, 1, 1, pattern); // just beyond bound
            compare(19, 11, channels, 38, 22, pattern); // existing upscaling boundaries
        }
    }
    // All quotient boundaries and their neighbors for every reciprocal divisor.
    bool quotientsExact = true;
    for (uint64_t n = 1; n <= 4096; ++n) {
        const uint64_t multiplier = ((uint64_t(1) << 32) + n - 1) / n;
        for (uint64_t quotient = 0; quotient <= 255; ++quotient) {
            const uint64_t value = quotient * n;
            for (uint64_t sum : {value, value > 0 ? value - 1 : 0, std::min(value + 1, 255 * n)})
                quotientsExact = quotientsExact && ((sum * multiplier) >> 32) == sum / n;
        }
    }
    check("box reciprocal is exact at every byte quotient boundary for n <= 4096", quotientsExact);
    std::printf("box reference comparisons: %d cases, seed 2017\n", cases);
    check("optimized box filter is byte-identical to old filter", exact);
    bool invalid = true;
    for (const auto dimensions : {std::array<int, 3>{0, 1, 4}, {1, 0, 4}, {1, 1, 0}, {-1, 1, 4}}) {
        std::vector<unsigned char> output;
        try {
            const unsigned char pixel[4] = {};
            mcp::internal::downscaleImage(pixel, 1, 1, dimensions[2], output, dimensions[0], dimensions[1]);
            invalid = false;
        } catch (const std::runtime_error&) {}
    }
    check("invalid destination dimensions/channels retain runtime_error", invalid);
}

void downscaleBenchmark() {
    std::mt19937 random(2017);
    for (const auto dimensions : {std::array<int, 3>{1924, 1125, 1723}, {1924, 1125, 1280},
                                 {1924, 1125, 963}, {1600, 900, 960}}) {
        const int width = dimensions[0], height = dimensions[1], outWidth = dimensions[2];
        const int outHeight = std::max(1, int(std::lround(double(height) * outWidth / width)));
        std::vector<unsigned char> source(size_t(width) * height * 4), expected, actual;
        for (auto& value : source) value = static_cast<unsigned char>(random());
        std::vector<double> before, after;
        auto measure = [&](auto filter, std::vector<unsigned char>& output) {
            const auto start = Clock::now();
            filter(source.data(), width, height, 4, output, outWidth, outHeight);
            return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        };
        measure(referenceDownscaleImage, expected);
        measure(mcp::internal::downscaleImage, actual);
        for (int sample = 0; sample < 30; ++sample) {
            // Alternate order to reduce cache/order bias; no timing assertion.
            if (sample % 2 == 0) before.push_back(measure(referenceDownscaleImage, expected));
            after.push_back(measure(mcp::internal::downscaleImage, actual));
            if (sample % 2 != 0) before.push_back(measure(referenceDownscaleImage, expected));
        }
        std::sort(before.begin(), before.end()); std::sort(after.begin(), after.end());
        const double oldMs = (before[14] + before[15]) / 2, newMs = (after[14] + after[15]) / 2;
        std::printf("box benchmark %dx%d -> %dx%d RGBA median of 30: old=%.3f ms new=%.3f ms speedup=%.2fx\n",
                    width, height, outWidth, outHeight, oldMs, newMs, oldMs / newMs);
        check("benchmark output matches old box filter", expected == actual);
    }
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
Pixels decode(const Json& result, size_t index = 0) {
    Pixels pixels;
    const auto& content = result.at("result").at("content").at(index);
    if (!content.contains("data")) {
        std::printf("unexpected image reply: %s\n", result.dump().c_str());
        check("reply contains image data", false);
        return pixels;
    }
    const auto bytes = fromBase64(content.at("data").get<std::string>());
    check("PNG decodes", bool(pixels.loadFromMemory(bytes.data(), int(bytes.size()))));
    return pixels;
}
void checkWholeMetadata(const Json& result, int width, int height, double dpiScale) {
    check("whole metadata preserves existing keys and adds captured framebuffer size",
        Json::parse(result["result"]["content"][1]["text"].get<std::string>()) ==
            Json{{"width", width}, {"height", height}, {"dpiScale", dpiScale},
                {"sourceWidth", 320}, {"sourceHeight", 240}});
}
void configureMcp() {
    auto& server = mcp::internal::Server::instance();
    if (!server.hasTool("tc_get_screenshot")) mcp::internal::registerStandardTools(server);
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
    mcp::stopHttpServer();
    mcp::internal::resetHttpChannel();
}
struct MockCapture : internal::WindowCaptureBackend {
    int starts = 0, width = 0, polls = 0;
    size_t cropCount = 0;
    bool completed = false;
    const void* buffer = nullptr;
    std::weak_ptr<void> lease;
    std::shared_ptr<void> nativeLease;
    bool start(int requested, const std::shared_ptr<internal::WindowCaptureBuffer>& image,
               const std::vector<internal::WindowCaptureCrop>& crops,
               const std::shared_ptr<void>& credit) override {
        ++starts;
        width = requested > 0 ? (std::min)(320, requested) : 320;
        internal::allocateWindowCapture(*image, width, width*3/4);
        buffer = image->pixels->getData(); lease = credit; nativeLease = credit;
        cropCount = crops.size();
        internal::WindowCaptureBuffer source;
        source.pixels = std::make_shared<Pixels>();
        internal::allocateWindowCapture(source, 320, 240);
        for (int y = 0; y < 240; ++y) for (int x = 0; x < 320; ++x) {
            auto* pixel = source.pixels->getData() + (size_t(y)*320+x)*4;
            pixel[0] = x % 256; pixel[1] = y; pixel[2] = (starts*47) % 256; pixel[3] = 255;
        }
        std::vector<unsigned char> scaled;
        mcp::internal::downscaleImage(source.pixels->getData(), 320, 240, 4, scaled, width, width*3/4);
        std::memcpy(image->pixels->getData(), scaled.data(), scaled.size());
        internal::cropWindowCapture(source, crops);
        return true;
    }
    PollState poll() override {
        ++polls;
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
        check("active public/MCP saves and image do not request another frame",
            !internal::windowCaptureNeedsFrame(ctx) && !mcp::internal::hasDeferredResponsesForTarget(&ctx));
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
void activeTickChecks() {
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        fixture.window->setFps(VSYNC);
        auto pending = internal::queueWindowCapture(ctx, 80);
        check("VSYNC pending capture needs no draw override", !internal::windowCaptureNeedsFrame(ctx));
    }
    for (int mode = 0; mode < 4; ++mode) {
        const float fps = mode == 0 ? float(EVENT_DRIVEN) : (mode == 3 ? 1.0f : 30.0f);
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        if (mode == 2) fixture.window->setIndependentFps(120, fps);
        else fixture.window->setFps(fps);
        ctx.fbWidth = 320; ctx.fbHeight = 240;
        auto mock = std::make_shared<MockCapture>();
        ctx.windowCaptures.backend = mock;
        auto pending = enqueue(2100, {{"width", 80}});
        const internal::WindowTickPresentation presentation{[] {}, [] { return true; }, [&] {
            mcp::internal::drainDeferredResponses(&ctx);
        }};
        const auto now = Clock::now();
        const auto handle = internal::WindowRequestAccess::binding(*fixture.window).handle;
        auto tick = [&](int index) {
            return internal::enterWindowTick(*fixture.window, handle, now + std::chrono::milliseconds(index), .001, &presentation);
        };
        // Start between scheduled frames, without a startup/redraw allowance.
        ctx.loop.lastDrawTimeInitialized = true;
        ctx.loop.lastDrawTime = now;
        ctx.loop.drawAccumulator = 0;
        ctx.loop.redrawCount = 0;
        const bool eventDriven = fps == EVENT_DRIVEN;
        check("only EVENT_DRIVEN pending capture requests a frame",
            internal::windowCaptureNeedsFrame(ctx) == eventDriven);
        if (!eventDriven)
            check("fixed-rate pending capture waits without drawing", !tick(0) && mock->starts == 0 && !ready(pending));
        const int start = eventDriven ? 0 : (mode == 3 ? 1000 : 34);
        check("pending capture starts on its admitted frame", tick(start) && mock->starts == 1 && !ready(pending));
        const auto drawn = ctx.drawCount;
        const auto polls = mock->polls;
        check("active capture does not force a draw", !tick(start + 1) && ctx.drawCount == drawn);
        check("skipped tick polls active transfer", mock->polls == polls + 1);
        mock->completed = true;
        check("completion tick also skips draw", !tick(start + 2) && ctx.drawCount == drawn);
        check("reply arrives with no later draw", ready(pending) && ctx.windowCaptures.active.empty());
        check("no-draw completion returns an image", reply(pending)["result"]["content"][0].contains("data"));
        auto next = enqueue(2101, {{"width", 80}});
        mcp::internal::drainDeferredResponses(&ctx, false);
        check("poll-only drain leaves pending capture unstarted", mock->starts == 1 && !ready(next));
        if (!eventDriven)
            check("later pending capture also waits for schedule", !tick(start + 3) && mock->starts == 1);
        const int nextFrame = eventDriven ? 3 : start + (mode == 3 ? 1000 : 34);
        check("later capture starts on its admitted frame", tick(nextFrame) && mock->starts == 2);
        // Finish via a non-presenting tick rather than a frame drain.
        tick(nextFrame + 1);
        check("second reply arrives", ready(next));
        reply(next);
    }
    for (int gate = 0; gate < 3; ++gate) {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        auto mock = std::make_shared<MockCapture>();
        ctx.windowCaptures.backend = mock;
        auto pending = enqueue(2200 + gate, {{"width", 80}});
        mcp::internal::drainDeferredResponses(&ctx);
        auto metadata = internal::WindowRequestAccess::binding(*fixture.window).metadata;
        if (gate == 0) metadata.hidden = true;
        if (gate == 1) { metadata.trust_hidden_signals = true; metadata.occluded = true; }
        fixture.window->setDrawWhileHidden(false);
        internal::publishWindowMetadata(*fixture.window, metadata);
        if (gate == 2) ctx.fbWidth = 0;
        const auto polls = mock->polls;
        const auto draws = ctx.drawCount;
        const auto handle = internal::WindowRequestAccess::binding(*fixture.window).handle;
        const internal::WindowTickPresentation presentation{[] {}, [] { return true; }, [] {}};
        internal::enterWindowTick(*fixture.window, handle, Clock::now(), .001, &presentation);
        check("hidden/occluded/native-gated tick polls without drawing", ctx.drawCount == draws && mock->polls == polls + 1);
        check("gated request receives cancellation without drawing", ready(pending));
        check("gated capture reply reports failure", reply(pending)["result"].value("isError", false));
        mock->completed = true;
        internal::enterWindowTick(*fixture.window, handle, Clock::now(), .001, &presentation);
        check("gated completion retires active transfer and admission", ctx.windowCaptures.active.empty() && mock->lease.expired());
    }
}
// Status images are process-wide; window selection is only a scheduling detail.
void statusImageChecks() {
    tcCoreTest::WindowFixture first(101);
    auto& ctx = internal::WindowRequestAccess::context(*first.window);
    int getters = 0;
    mcp::statusImage("multi-window", [&] {
        check("status image getter stays on the main thread", isMainThread());
        ++getters;
        Pixels pixels; pixels.allocate(32, 16, 3);
        std::fill_n(pixels.getData(), pixels.getTotalBytes(), 127);
        return pixels;
    });
    auto sole = enqueue(1887, {{"name", "multi-window"}}, "tc_get_status_image");
    check("sole-window status getter is deferred", getters == 0 && !ready(sole));
    mcp::internal::drainDeferredResponses(&ctx);
    const auto soleReply = reply(sole);
    const auto solePixels = decode(soleReply);
    check("sole-window status image dimensions", solePixels.getWidth() == 32 && solePixels.getHeight() == 16);
    {
        tcCoreTest::WindowFixture second(202);
        auto multiple = enqueue(1888, {{"name", "multi-window"}}, "tc_get_status_image");
        check("two-window status getter is deferred without a window argument", getters == 1 && !ready(multiple));
        mcp::internal::drainDeferredResponses(&ctx);
        const auto multipleReply = reply(multiple);
        check("two-window status image matches sole-window JPEG byte for byte",
              getters == 2 && multipleReply["result"] == soleReply["result"]);
    }
    const auto listed = Json::parse(mcp::internal::Server::instance().processMessage(
        Json{{"jsonrpc", "2.0"}, {"id", 1889}, {"method", "tools/list"}}.dump()));
    for (const auto& tool : listed["result"]["tools"]) if (tool["name"] == "tc_get_status_image") {
        const auto& schema = tool["inputSchema"];
        check("status image schema keeps name, width and quality only",
              schema["properties"].size() == 3 && !schema["properties"].contains("window") &&
              schema["properties"].contains("name") && schema["properties"].contains("width") &&
              schema["properties"].contains("quality"));
    }
    mcp::internal::statusImageRegistry().clear();
}
void unitChecks() {
    downscaleChecks();
    getMainThreadId();
    configureMcp();
    activeTickChecks();
    statusImageChecks();
    const auto listed = Json::parse(mcp::internal::Server::instance().processMessage(
        Json{{"jsonrpc", "2.0"}, {"id", 100}, {"method", "tools/list"}}.dump()));
    bool cropSchema = false, cropQualitySchema = false;
    for (const auto& tool : listed["result"]["tools"]) if (tool["name"] == "tc_get_screenshot") {
        const auto& schema = tool["inputSchema"];
        cropQualitySchema = schema["properties"]["cropQuality"]["type"] == "integer" &&
            std::find(schema["required"].begin(), schema["required"].end(), "cropQuality") == schema["required"].end();
        cropSchema = schema["properties"]["crop"]["type"] == "array" &&
            schema["properties"]["crop"]["items"]["type"] == "number" &&
            std::find(schema["required"].begin(), schema["required"].end(), "crop") == schema["required"].end();
    }
    check("ReadOnly screenshot schema advertises optional numeric crop array", cropSchema);
    check("ReadOnly screenshot schema advertises optional integer cropQuality", cropQualitySchema);
    saveChecks();
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        ctx.fbWidth = 320; ctx.fbHeight = 240; ctx.dpiScale = 1;
        auto mock = std::make_shared<MockCapture>();
        mock->completed = true;
        ctx.windowCaptures.backend = mock;
        Pixels* whole = nullptr;
        Pixels* cropped = nullptr;
        for (int i = 0; i < 4; ++i) {
            auto request = internal::queueWindowCapture(ctx, 0);
            if (i % 2) request->crop = std::array<double, 4>{2, 3, 24, 16};
            internal::advanceWindowCaptures(&ctx);
            internal::advanceWindowCaptures(&ctx);
            if (!whole) whole = request->image->pixels.get();
            check("alternating plain/crop calls preserve whole buffer and dimensions",
                request->image->pixels.get() == whole && whole->getWidth() == 320 && whole->getHeight() == 240);
            if (i % 2) {
                if (!cropped) cropped = request->cropped.image->pixels.get();
                check("crop pool reuses crop storage independently",
                    request->cropped.image->pixels.get() == cropped && cropped != whole);
            }
            check("whole and crop buffers stay in separate pools",
                ctx.windowCaptures.buffers.size() == 1 && ctx.windowCaptures.cropBuffers.size() == size_t(i > 0));
        }
        internal::cancelWindowCaptures(ctx);
        check("cancellation clears both buffer pools", ctx.windowCaptures.buffers.empty() && ctx.windowCaptures.cropBuffers.empty());
    }
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        ctx.fbWidth = 320; ctx.fbHeight = 240; ctx.dpiScale = 2;
        auto mock = std::make_shared<MockCapture>();
        mock->completed = true;
        ctx.windowCaptures.backend = mock;
        auto clipped = enqueue(40, {{"width", 80}, {"crop", {-10, 20, 50, 40}}});
        auto identical = enqueue(41, {{"width", 160}, {"crop", {0, 20, 40, 40}}});
        auto different = enqueue(42, {{"width", 80}, {"crop", {100, 90, 20, 20}}});
        auto plain = enqueue(43, {{"width", 80}});
        mcp::internal::drainDeferredResponses(&ctx);
        check("cropped calls preserve largest whole-image width and deduplicate clipped pixel regions",
            mock->starts == 1 && mock->width == 160 && mock->cropCount == 2);
        check("crop and whole wait for native completion", !ready(clipped));
        mcp::internal::drainDeferredResponses(&ctx);
        auto result = reply(clipped);
        check("cropped reply retains four content blocks", result["result"]["content"].size() == 4);
        checkWholeMetadata(result, 80, 60, 2);
        auto whole = decode(result), crop = decode(result, 2);
        const auto meta = Json::parse(result["result"]["content"][3]["text"].get<std::string>());
        check("crop metadata describes clipped pixels and full source",
            meta == Json{{"x", 0}, {"y", 40}, {"width", 80}, {"height", 80},
                {"sourceWidth", 320}, {"sourceHeight", 240}, {"dpiScale", 2}});
        check("width affects only whole image", whole.getWidth() == 80 && crop.getWidth() == 80 && crop.getHeight() == 80);
        bool pixelsMatch = crop.isAllocated();
        for (int y = 0; pixelsMatch && y < crop.getHeight(); ++y) for (int x = 0; x < crop.getWidth(); ++x) {
            const auto* pixel = crop.getData() + (size_t(y)*crop.getWidth()+x)*4;
            if (pixel[0] != x || pixel[1] != y+40 || pixel[2] != 47 || pixel[3] != 255) pixelsMatch = false;
        }
        check("CPU fallback crop matches source pixels exactly", pixelsMatch);
        auto same = reply(identical);
        checkWholeMetadata(same, 160, 120, 2);
        check("identical crops share encoded pixels", same["result"]["content"][2]["data"] == result["result"]["content"][2]["data"]);
        auto differentReply = reply(different);
        checkWholeMetadata(differentReply, 80, 60, 2);
        auto other = decode(differentReply, 2);
        check("distinct crop remains full resolution", other.getWidth() == 40 && other.getHeight() == 40);
        auto uncut = reply(plain);
        check("without crop content and metadata retain the original shape",
            uncut["result"]["content"].size() == 2 && Json::parse(uncut["result"]["content"][1]["text"].get<std::string>()) ==
                Json{{"width", 80}, {"height", 60}, {"dpiScale", 2},
                    {"sourceWidth", 320}, {"sourceHeight", 240}});

        for (const auto& invalid : std::vector<Json>{nullptr, "bad", Json::object(), Json::array(),
                 {0, 0, 1}, {0, 0, 1, 1, 1}, {0, 0, "1", 1}, {false, 0, 1, 1},
                 {0, 0, 0, 1}, {0, 0, 1, 0}, {0, 0, -1, 1}, {0, 0, 1, -1}, {nullptr, 0, 1, 1}}) {
            auto bad = enqueue(44, {{"crop", invalid}});
            check("invalid crop returns error before capture", reply(bad)["result"].value("isError", false));
        }
        for (const auto& outside : std::vector<Json>{{160, 0, 1, 1}, {-20, 0, 1, 1}, {0, 120, 1, 1},
                 {1e308, 1e308, 1e308, 1e308}, {-1e308, -1e308, 1, 1}}) {
            auto bad = enqueue(45, {{"crop", outside}});
            mcp::internal::drainDeferredResponses(&ctx);
            check("fully outside and huge outside regions return error", reply(bad)["result"].value("isError", false));
        }
        const int before = mock->starts;
        auto huge = enqueue(46, {{"width", 80}, {"crop", {0, 0, 1e308, 1e308}}});
        mcp::internal::drainDeferredResponses(&ctx);
        mcp::internal::drainDeferredResponses(&ctx);
        check("huge intersecting size saturates safely to the window", decode(reply(huge), 2).getWidth() == 320 && mock->starts == before+1);
        auto jpegArgs = Json{{"width", 80}, {"format", "jpg"}, {"quality", 45}, {"crop", {2, 3, 24, 16}}};
        auto jpeg = enqueue(47, jpegArgs);
        jpegArgs["cropQuality"] = 80;
        auto sharpJpeg = enqueue(50, jpegArgs);
        jpegArgs["cropQuality"] = 100;
        auto maxJpeg = enqueue(51, jpegArgs);
        jpegArgs["cropQuality"] = 150;
        auto clampedMaxJpeg = enqueue(52, jpegArgs);
        jpegArgs["cropQuality"] = 1;
        auto minJpeg = enqueue(53, jpegArgs);
        jpegArgs["cropQuality"] = -10;
        auto clampedMinJpeg = enqueue(54, jpegArgs);
        jpegArgs["format"] = "png";
        jpegArgs.erase("cropQuality");
        auto png = enqueue(55, jpegArgs);
        jpegArgs["cropQuality"] = 80;
        auto sharpPng = enqueue(56, jpegArgs);
        mcp::internal::drainDeferredResponses(&ctx);
        mcp::internal::drainDeferredResponses(&ctx);
        auto jpg = reply(jpeg);
        check("format applies to both images", jpg["result"]["content"][0]["mimeType"] == "image/jpeg" &&
            jpg["result"]["content"][2]["mimeType"] == "image/jpeg" && decode(jpg, 2).getWidth() == 48);
        const auto sharp = reply(sharpJpeg);
        check("cropQuality changes only crop JPEG encoding on the same frame",
            jpg["result"]["content"][0] == sharp["result"]["content"][0] &&
            jpg["result"]["content"][1] == sharp["result"]["content"][1] &&
            jpg["result"]["content"][2]["data"] != sharp["result"]["content"][2]["data"]);
        check("cropQuality clamps to 1-100",
            reply(maxJpeg)["result"]["content"] == reply(clampedMaxJpeg)["result"]["content"] &&
            reply(minJpeg)["result"]["content"] == reply(clampedMinJpeg)["result"]["content"]);
        check("cropQuality is ignored for PNG", reply(png)["result"]["content"] == reply(sharpPng)["result"]["content"]);
        auto again = enqueue(48, {{"width", 80}});
        mcp::internal::drainDeferredResponses(&ctx);
        mcp::internal::drainDeferredResponses(&ctx);
        check("plain calls after cropped calls have no stale crop", reply(again)["result"]["content"].size() == 2 && mock->cropCount == 0);
        const auto fractional = internal::clipWindowCaptureCrop({1.25, 2.25, 3.5, 4.5}, 320, 240, 2);
        check("fractional edges cover framebuffer pixels", fractional == internal::WindowCaptureRegion{2, 4, 8, 10});
        check("nonfinite values rejected before integer conversion",
            internal::clipWindowCaptureCrop({0, 0, std::numeric_limits<double>::infinity(), 1}, 320, 240, 2).width == 0 &&
            internal::clipWindowCaptureCrop({std::numeric_limits<double>::quiet_NaN(), 0, 1, 1}, 320, 240, 2).width == 0);
        ctx.fbWidth = 640; // Published size differs from the mock's actual drawable.
        auto resized = enqueue(49, {{"crop", {200, 0, 20, 20}}});
        mcp::internal::drainDeferredResponses(&ctx);
        check("drawable size mismatch fails instead of copying outside captured pixels", reply(resized)["result"].value("isError", false));
    }
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        ctx.fbWidth = 320; ctx.fbHeight = 240;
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
        ctx.fbWidth = 640; ctx.fbHeight = 480; // Resize after capture, before encoding.
        auto firstReply = reply(first), secondReply = reply(second);
        checkWholeMetadata(firstReply, 80, 60, ctx.dpiScale);
        checkWholeMetadata(secondReply, 160, 120, ctx.dpiScale);
        ctx.fbWidth = 320; ctx.fbHeight = 240;
        auto a = decode(firstReply), b = decode(secondReply);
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
        auto fullReply = reply(full);
        checkWholeMetadata(fullReply, 320, 240, ctx.dpiScale);
        check("coalesced full-size reply", decode(fullReply).getWidth() == 320);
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
    check("capture mip boundaries include exact halves and leave larger requests at zero",
        internal::windowCaptureMip(1600, 1280) == 0 && internal::windowCaptureMip(1600, 960) == 0 &&
        internal::windowCaptureMip(1600, 801) == 0 && internal::windowCaptureMip(1600, 800) == 1 &&
        internal::windowCaptureMip(1600, 640) == 1 && internal::windowCaptureMip(1600, 320) == 2 &&
        internal::windowCaptureMip(1601, 800) == 1);
    check("capture mip encoder finishes the requested size with the CPU box filter", [] {
        Pixels source; source.allocate(800, 450, 4);
        for (size_t i = 0; i < source.getTotalBytes(); ++i) source.getData()[i] = i % 251;
        const auto encoded = mcp::internal::pixelsToImageJson(source, "png", 640, 0);
        const auto bytes = fromBase64(encoded["data"].get<std::string>());
        Pixels decoded; if (!decoded.loadFromMemory(bytes.data(), int(bytes.size()))) return false;
        std::vector<unsigned char> expected;
        mcp::internal::downscaleImage(source.getData(), 800, 450, 4, expected, 640, 360);
        return decoded.getWidth() == 640 && decoded.getHeight() == 360 &&
            decoded.getTotalBytes() == expected.size() && std::memcmp(decoded.getData(), expected.data(), expected.size()) == 0;
    }());
    check("mip selection never reads less than requested width", internal::windowCaptureMip(1920, 512) == 1 &&
        internal::windowCaptureMip(1920, 0) == 0 && internal::windowCaptureMip(100, 1000000) == 0);
}

// Hold delivery, while submitting the real native readback, so close testing
// does not depend on how quickly a software or hardware GPU finishes.
struct HeldNativeCapture : internal::WindowCaptureBackend {
    std::shared_ptr<internal::WindowCaptureBackend> native = internal::makeWindowCaptureBackend();
    bool started = false;
    bool start(int width, const std::shared_ptr<internal::WindowCaptureBuffer>& image,
               const std::vector<internal::WindowCaptureCrop>& crops,
               const std::shared_ptr<void>& lease) override {
        started = native && native->start(width, image, crops, lease);
        return started;
    }
    PollState poll() override { return PollState::Pending; }
};

// Keep a real transfer in flight for multiple window ticks even on llvmpipe.
// Delay by poll count, never by a sleep or an assumed GPU completion time.
struct RateCapture : internal::WindowCaptureBackend {
    std::shared_ptr<internal::WindowCaptureBackend> native = internal::makeWindowCaptureBackend();
    PollState status = PollState::Pending;
    int remaining = 0;
    bool start(int width, const std::shared_ptr<internal::WindowCaptureBuffer>& image,
               const std::vector<internal::WindowCaptureCrop>& crops,
               const std::shared_ptr<void>& lease) override {
        remaining = 12;
        status = PollState::Pending;
        return native && native->start(width, image, crops, lease);
    }
    PollState poll() override {
        if (status == PollState::Pending) status = native->poll();
        return --remaining > 0 ? PollState::Pending : status;
    }
};
bool continuousRate = false;
struct CaptureRateApp : App {
    struct Request { Future future; Clock::time_point sent; };
    std::vector<Request> requests;
    std::vector<double> latencies;
    Clock::time_point launched, begin, nextBatch;
    int drawn = 0, submitted = 0, completed = 0;
    bool started = false, measuring = true, stoppedDrawing = false;
    int beforeFinalCapture = 0;
    void setup() override {
        configureMcp();
        setFps(30);
        internal::currentWindowContext().windowCaptures.backend = std::make_shared<RateCapture>();
        launched = Clock::now();
    }
    void draw() override { ++drawn; clear(0.125f, 0.25f, 0.5f); }
    void update() override {
        const auto now = Clock::now();
        if (now - launched > std::chrono::seconds(15)) {
            check("continuous capture watchdog", false);
            exitApp(1);
            return;
        }
        // macOS reports a new window occluded until its first frame is shown;
        // captures before that are rejected as "not visible". Start after it.
        if (!started) {
            const auto* window = internal::currentWindowContext().hostWindow;
            if (drawn == 0 || (window && window->isOccluded())) return;
            started = true;
            begin = nextBatch = now;
            drawn = 0;
        }
        for (auto it = requests.begin(); it != requests.end();) {
            if (!ready(it->future)) { ++it; continue; }
            const auto result = reply(it->future);
            check("continuous capture returns an image", result["result"]["content"][0].contains("data"));
            latencies.push_back(std::chrono::duration<double, std::milli>(Clock::now() - it->sent).count());
            ++completed;
            it = requests.erase(it);
        }
        if (measuring && now - begin >= std::chrono::seconds(4)) {
            measuring = false;
            const double seconds = std::chrono::duration<double>(now-begin).count();
            std::printf("CAPTURE RATE seconds=%.3f drawn=%d fps=%.3f requests=%d completed=%d\n",
                seconds, drawn, drawn/seconds, submitted, completed);
            // Captures must fit the scheduled frame budget; allow startup rounding.
            check("captures respect scheduled frame budget",
                drawn <= int(std::ceil(seconds*30)) + 2);
        }
        if (measuring && requests.empty() && (continuousRate || now >= nextBatch)) {
            for (int i = 0; i < 3; ++i) requests.push_back({enqueue(2000 + ++submitted, {{"width", 80}}), Clock::now()});
            nextBatch = now + std::chrono::milliseconds(400);
        }
        if (!measuring && requests.empty()) {
            check("all continuous capture replies arrive", completed == submitted && submitted >= 3);
            if (!stoppedDrawing) {
                auto sorted = latencies;
                std::sort(sorted.begin(), sorted.end());
                std::printf("CAPTURE LATENCY replies=%zu p50=%.3f max=%.3f ms\n",
                    sorted.size(), sorted[sorted.size()/2], sorted.back());
                // Real GL fence/PBO completion must also work when this
                // capture's pending frame is the last draw the app requests.
                stoppedDrawing = true;
                setIndependentFps(30, EVENT_DRIVEN);
                beforeFinalCapture = drawn;
                requests.push_back({enqueue(2000 + ++submitted, {{"width", 80}}), Clock::now()});
            } else {
                check("event-driven native completion needs only its pending frame", drawn == beforeFinalCapture + 1);
                exitApp();
            }
        }
    }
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
// Exercise the production MCP encoder as well as native readback. The baseline
// switch records the same cases before the fix without asserting its quality.
bool captureBaseline = false, continuousCapture = false;
fs::path captureEvidence;
struct TimedCapture : internal::WindowCaptureBackend {
    std::shared_ptr<internal::WindowCaptureBackend> native = internal::makeWindowCaptureBackend();
    std::vector<double> starts;
    bool start(int width, const std::shared_ptr<internal::WindowCaptureBuffer>& image,
               const std::vector<internal::WindowCaptureCrop>& crops,
               const std::shared_ptr<void>& lease) override {
        const auto begin = Clock::now();
        const bool ok = native->start(width, image, crops, lease);
        starts.push_back(std::chrono::duration<double, std::milli>(Clock::now()-begin).count());
        return ok;
    }
    PollState poll() override { return native->poll(); }
};
struct QualityCaptureApp : App {
    EventListener after;
    std::shared_ptr<TimedCapture> timed;
    Future pending;
    Pixels reference;
    int scene = 0, sizeIndex = -1, repetitions = 0;
    const std::array<int, 4> widths{1280, 960, 640, 320};
    const std::array<const char*, 3> scenes{"grid", "text", "gradient"};
    std::vector<double> latencies;
    Clock::time_point issued, deadline;
    static double median(std::vector<double> values) {
        std::sort(values.begin(), values.end());
        return values[values.size()/2];
    }
    void setup() override {
        configureMcp();
        timed = std::make_shared<TimedCapture>();
        internal::currentWindowContext().windowCaptures.backend = timed;
        deadline = Clock::now() + std::chrono::seconds(120);
        if (!captureEvidence.empty()) fs::create_directories(captureEvidence);
        if (continuousCapture) sizeIndex = 0;
        after = events().afterFrame.listen([this] {
            if (!pending.valid()) {
                issued = Clock::now();
                Json args = {{"format", "png"}};
                if (sizeIndex >= 0) args["width"] = widths[sizeIndex];
                pending = enqueue(500, std::move(args));
                return;
            }
            if (!ready(pending)) return;
            auto pixels = decode(reply(pending));
            const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now()-issued).count();
            if (!pixels.isAllocated()) { exitApp(1); return; }
            if (continuousCapture) {
                latencies.push_back(elapsed);
                if (++repetitions < 30) return;
                std::printf("RATE width=%d n=%d capture-start-p50=%.4f reply-p50=%.4f ms\n",
                    widths[sizeIndex], repetitions, median(timed->starts), median(latencies));
                repetitions = 0; latencies.clear(); timed->starts.clear();
                // Only 1280, 960 and 320 are requested for the cost comparison.
                sizeIndex = sizeIndex == 0 ? 1 : sizeIndex == 1 ? 3 : 4;
                if (sizeIndex == 4) exitApp();
                return;
            }
            if (sizeIndex < 0) {
                reference = std::move(pixels);
                if (!captureEvidence.empty()) check("save full reference", bool(reference.save(captureEvidence / (std::string(scenes[scene])+"-full.png"))));
                sizeIndex = 0;
                return;
            }
            const int width = widths[sizeIndex];
            const int height = (std::max)(1, int(std::lround(double(reference.getHeight())*width/reference.getWidth())));
            check("quality capture dimensions", pixels.getWidth() == width && pixels.getHeight() == height);
            Pixels expected; expected.allocate(width, height, 4);
            std::vector<unsigned char> box;
            mcp::internal::downscaleImage(reference.getData(), reference.getWidth(), reference.getHeight(), 4, box, width, height);
            std::memcpy(expected.getData(), box.data(), box.size());
            uint64_t sum = 0; int peak = 0;
            for (size_t i = 0; i < box.size(); ++i) {
                const int delta = std::abs(int(box[i])-pixels.getData()[i]);
                sum += delta; peak = (std::max)(peak, delta);
            }
            const double mean = double(sum)/box.size();
            std::printf("QUALITY %s width=%d mean=%.6f max=%d (RGBA byte error)\n", scenes[scene], width, mean, peak);
            if (!captureBaseline) {
                const unsigned mip = internal::windowCaptureMip(reference.getWidth(), width);
                if (!mip) {
                    check("mip-zero capture equals CPU box reference", peak == 0);
                } else {
                    // The production CPU filter uses integer boxes. Its one-pass
                    // boxes can differ by a pixel from mip + CPU boxes (notably
                    // 1600 -> 800 -> 640), so also check the specified two stages.
                    std::vector<unsigned char> mipPixels, staged;
                    const int mipWidth = reference.getWidth() >> mip;
                    const int mipHeight = (std::max)(1, reference.getHeight() >> mip);
                    mcp::internal::downscaleImage(reference.getData(), reference.getWidth(), reference.getHeight(), 4,
                        mipPixels, mipWidth, mipHeight);
                    mcp::internal::downscaleImage(mipPixels.data(), mipWidth, mipHeight, 4, staged, width, height);
                    int stagedPeak = 0;
                    for (size_t i = 0; i < staged.size(); ++i)
                        stagedPeak = (std::max)(stagedPeak, std::abs(int(staged[i])-pixels.getData()[i]));
                    std::printf("QUALITY staged %s width=%d max=%d\n", scenes[scene], width, stagedPeak);
                    check("GPU mip plus CPU filter matches two CPU box stages", stagedPeak <= 2);
                    // Record the one-pass discrepancy too; these bounds cover
                    // the shifted high-contrast edges, not missing grid lines.
                    check("one-pass reference error remains bounded", mean <= 26 && peak <= 192);
                }
                if (scene == 0 && width == 320)
                    check("thin grid survives instead of nearest decimation", mean < 26);
            }
            if (!captureEvidence.empty()) {
                const auto stem = std::string(scenes[scene])+"-"+std::to_string(width);
                check("save captured PNG", bool(pixels.save(captureEvidence / (stem+".png"))));
                check("save CPU box reference", bool(expected.save(captureEvidence / (stem+"-cpu.png"))));
            }
            if (++sizeIndex == int(widths.size())) {
                sizeIndex = -1;
                if (++scene == int(scenes.size())) exitApp();
            }
        });
    }
    void draw() override {
        clear(0, 0, 0);
        setColor(1, 1, 1);
        if (scene == 0) {
            for (int x = 0; x < getWindowWidth(); x += 7) drawRect(x, 0, 1, getWindowHeight());
            for (int y = 0; y < getWindowHeight(); y += 7) drawRect(0, y, getWindowWidth(), 1);
        } else if (scene == 1) {
            for (int y = 7; y < getWindowHeight(); y += 21)
                drawBitmapString("384 334 Small default font Aa0123456789", 7, y);
        } else {
            for (int x = 0; x < getWindowWidth(); ++x) {
                const float shade = float(x)/(getWindowWidth()-1);
                setColor(shade, shade*0.5f, 1-shade);
                drawRect(x, 0, 1, getWindowHeight());
            }
        }
    }
    void update() override {
        if (Clock::now() > deadline) { check("quality capture watchdog", false); exitApp(1); }
    }
    void cleanup() override { timed.reset(); }
};
struct StatusImageApp : App {
    std::shared_ptr<Window> secondary;
    Future pending;
    Json soleResult;
    int phase = 0, getters = 0;
    Clock::time_point deadline;
    void setup() override {
        configureMcp();
        deadline = Clock::now() + std::chrono::seconds(30);
        mcp::statusImage("display-status", [this] {
            check("display status getter runs on main thread", isMainThread());
            ++getters;
            Pixels pixels; pixels.allocate(32, 16, 3);
            std::fill_n(pixels.getData(), pixels.getTotalBytes(), 127);
            return pixels;
        });
        pending = enqueue(1890, {{"name", "display-status"}}, "tc_get_status_image");
    }
    void update() override {
        if (Clock::now() >= deadline) { check("status image display watchdog", false); exitApp(1); return; }
        if (!ready(pending)) return;
        const auto result = reply(pending);
        check("display status call succeeds without window argument", !result["result"].value("isError", false) &&
              result["result"]["content"][0]["type"] == "image");
        if (phase == 0) {
            soleResult = result["result"];
            WindowSettings settings; settings.setSize(64, 64);
            secondary = createWindow(settings);
            check("status image test has two live windows", internal::openWindows().size() == 2);
            pending = enqueue(1891, {{"name", "display-status"}}, "tc_get_status_image");
            phase = 1;
        } else {
            check("display one- and two-window status images are byte-identical", getters == 2 && result["result"] == soleResult);
            exitApp();
        }
    }
    void cleanup() override { secondary.reset(); }
};
bool benchmark = false, synchronous = false;
std::vector<double> samples;
struct CaptureApp : App {
    EventListener after;
    Future first, second, partial, oversized, closing;
    std::shared_ptr<Window> secondary;
    EventListener secondaryDraw, secondaryAfter;
    std::shared_ptr<internal::WindowCaptureRequest> a, b;
    Pixels reference;
    int phase = 0;
    int drawn = 0;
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
                        inFlight = native->start(512, benchmarkImage, {}, {});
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
                first = enqueue(11, {{"width", 80}, {"crop", {40, 20, 100, 160}}});
                second = enqueue(12, {{"width", 160}, {"crop", {40, 20, 100, 160}}});
                partial = enqueue(14, {{"width", 80}, {"crop", {-10, 190, 80, 80}}});
                a = internal::queueWindowCapture(ctx, 80);
                b = internal::queueWindowCapture(ctx, 160);
                a->crop = b->crop = std::array<double, 4>{40, 20, 100, 160};
                phase = 1;
            }
        });
    }
    void cleanup() override { native.reset(); }
    void draw() override {
        const float shade = float((++drawn % 8)+1)/16;
        clear(shade, 0.25f, 0.5f);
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
            const auto fullReply = reply(oversized);
            checkWholeMetadata(fullReply, 320, 240, 1);
            const auto full = decode(fullReply);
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
        if (phase != 1 || !ready(first) || !ready(second) || !ready(partial)) return;
        const auto firstReply = reply(first), secondReply = reply(second);
        checkWholeMetadata(firstReply, 80, 60, 1);
        checkWholeMetadata(secondReply, 160, 120, 1);
        const auto pixels = decode(firstReply);
        const auto larger = decode(secondReply);
        const auto crop = decode(firstReply, 2);
        const auto otherCrop = decode(secondReply, 2);
        const auto partialReply = reply(partial);
        const auto clipped = decode(partialReply, 2);
        bool exactClipped = clipped.getWidth() == 70 && clipped.getHeight() == 50;
        for (int y = 0; exactClipped && y < clipped.getHeight(); ++y)
            exactClipped = std::memcmp(clipped.getData()+size_t(y)*70*4,
                reference.getData()+size_t(y+190)*reference.getWidth()*4, 70*4) == 0;
        const auto clippedMeta = Json::parse(partialReply["result"]["content"][3]["text"].get<std::string>());
        check("distinct real region clips on two edges and matches full-frame pixels", exactClipped &&
            clippedMeta == Json{{"x", 0}, {"y", 190}, {"width", 70}, {"height", 50},
                {"sourceWidth", 320}, {"sourceHeight", 240}, {"dpiScale", 1}});
        check("real MCP requested dimensions", pixels.getWidth() == 80 && pixels.getHeight() == 60 && larger.getWidth() == 160 && larger.getHeight() == 120);
        check("same-frame requests share the same readback buffer", a->done && b->done && a->image && a->image == b->image);
        check("identical real crop regions share one output", a->cropped.image && a->cropped.image == b->cropped.image &&
            crop.getTotalBytes() == otherCrop.getTotalBytes() && std::memcmp(crop.getData(), otherCrop.getData(), crop.getTotalBytes()) == 0);
        bool exactCrop = crop.getWidth() == 100 && crop.getHeight() == 160;
        for (int y = 0; exactCrop && y < crop.getHeight(); ++y)
            exactCrop = std::memcmp(crop.getData()+size_t(y)*100*4,
                reference.getData()+(size_t(y+20)*reference.getWidth()+40)*4, 100*4) == 0;
        check("real crop exactly matches the same-frame full-resolution reference", exactCrop);
        check("changing-frame whole image and crop have identical background color",
            pixels.isAllocated() && crop.isAllocated() && std::memcmp(pixels.getData()+(size_t(40)*80+30)*4,
                crop.getData()+(size_t(140)*100+80)*4, 4) == 0);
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
    if (argc > 1 && std::string(argv[1]) == "--status-image") {
        WindowSettings settings; settings.setSize(64, 64);
        return tcCoreTest::runDisplayTest<StatusImageApp>(settings, failures);
    }
    if (argc > 1 && std::string(argv[1]) == "--benchmark-box") {
        downscaleBenchmark();
        return failures ? 1 : 0;
    }
    if (argc > 1 && (std::string(argv[1]) == "--rate" || std::string(argv[1]) == "--rate-continuous")) {
        continuousRate = std::string(argv[1]) == "--rate-continuous";
        WindowSettings settings;
        settings.setSize(320, 240).setHighDpi(false);
        if (argc > 2 && std::string(argv[2]) == "--msaa4") settings.sampleCount = 4;
        return tcCoreTest::runDisplayTest<CaptureRateApp>(settings, failures);
    }
    if (argc > 1 && (std::string(argv[1]) == "--screen-quality" || std::string(argv[1]) == "--capture-cost")) {
        continuousCapture = std::string(argv[1]) == "--capture-cost";
        WindowSettings settings; settings.setSize(1600, 900).setHighDpi(false);
        for (int i = 2; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--baseline") captureBaseline = true;
            else if (arg == "--msaa4") settings.sampleCount = 4;
            else captureEvidence = fs::absolute(arg);
        }
        return tcCoreTest::runDisplayTest<QualityCaptureApp>(settings, failures);
    }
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
