#include "../../common/tcWindowTest.h"
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cstdio>
using namespace tc;
namespace {
int failures = 0;
#ifndef __EMSCRIPTEN__
struct CaptureBackend : internal::WindowCaptureBackend {
    int starts = 0, polls = 0;
    bool ready = false;
    bool start(int, const std::shared_ptr<internal::WindowCaptureBuffer>& image,
               const std::vector<internal::WindowCaptureCrop>&, const std::shared_ptr<void>&) override {
        ++starts;
        internal::allocateWindowCapture(*image, 2, 2);
        std::fill_n(image->pixels->getData(), image->pixels->getTotalBytes(), uint8_t(255));
        return true;
    }
    PollState poll() override {
        ++polls;
        return ready ? PollState::Complete : PollState::Pending;
    }
};
void checkMinimizedScreenshots() {
    const auto directory = fs::temp_directory_path() /
        ("trussc-minimized-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    int results = 0;
    auto listener = onScreenshotSave().listen([&](ScreenshotSaveEventArgs& event) {
        ++results;
        Pixels pixels;
        if (!event.result || !isMainThread() || !pixels.load(event.path) ||
            pixels.getWidth() != 2 || pixels.getHeight() != 2 || pixels.getData()[0] != 255) ++failures;
    });
    // Xvfb has no window manager here. Exercise the production visibility
    // decision with addressed native metadata and an independently held transfer.
    // Cover already iconified, queued before iconification, and active readback.
    for (int timing = 0; timing < 3; ++timing) for (bool admitted : {false, true}) {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        auto& metadata = internal::WindowRequestAccess::binding(*fixture.window).metadata;
        metadata.trust_hidden_signals = true;
        metadata.hidden = metadata.occluded = false;
        metadata.iconified = timing == 0;
        auto backend = std::make_shared<CaptureBackend>();
        ctx.windowCaptures.backend = backend;
        const auto path = directory / (std::to_string(timing) + (admitted ? "-admitted.png" : "-app.png"));
        auto save = internal::submitScreenshot(&ctx, path, admitted ? std::make_shared<int>(1) : nullptr);
        if (!save->queued || save->done.load()) ++failures;
        if (timing == 2) {
            internal::advanceWindowCaptures(&ctx, true);
            internal::advanceWindowCaptures(&ctx, false);
            if (backend->starts != 1 || backend->polls != 1 || ctx.windowCaptures.active.size() != 1) ++failures;
        }
        metadata.iconified = true;
        backend->ready = true; // even a completed native transfer waits for restore
        const int polls = backend->polls;
        const int before = results;
        for (int tick = 0; tick < 32; ++tick) {
            internal::failWindowCaptures(ctx, false); // scheduler's gated path
            internal::advanceWindowCaptures(&ctx, true); // also with drawWhileHidden
            internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        }
        if (save->done.load() || fs::exists(path) || results != before ||
            backend->polls != polls || backend->starts != (timing == 2 ? 1 : 0)) ++failures;
        metadata.iconified = false;
        // A gated restored turn can poll an active readback, but cannot start one.
        internal::advanceWindowCaptures(&ctx, false);
        if (timing != 2 && backend->starts != 0) ++failures;
        internal::advanceWindowCaptures(&ctx, true);
        internal::advanceWindowCaptures(&ctx, false);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (results == before && std::chrono::steady_clock::now() < deadline) {
            internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
            std::this_thread::yield();
        }
        if (!save->done.load() || !save->result || results != before + 1 || backend->starts != 1) ++failures;
        internal::advanceWindowCaptures(&ctx, true);
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        if (results != before + 1) ++failures;
    }
    // Restore/minimize from update(), after the tick sampled visibility.
    // Keep a Pending readback active so a false cancellation cannot be hidden
    // by a backend that already completed before the transition.
    for (bool restore : {true, false}) for (bool admitted : {false, true}) {
        const int beforeFailures = failures;
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        auto& metadata = internal::WindowRequestAccess::binding(*fixture.window).metadata;
        metadata.trust_hidden_signals = true;
        metadata.hidden = metadata.occluded = metadata.iconified = false;
        fixture.window->setUpdateWhileHidden(true);
        auto backend = std::make_shared<CaptureBackend>();
        ctx.windowCaptures.backend = backend;
        const auto path = directory / (std::string(restore ? "update-restore" : "update-minimize") +
            (admitted ? "-admitted.png" : "-app.png"));
        auto save = internal::submitScreenshot(&ctx, path, admitted ? std::make_shared<int>(1) : nullptr);
        internal::advanceWindowCaptures(&ctx, true);
        internal::advanceWindowCaptures(&ctx, false);
        if (backend->starts != 1 || backend->polls != 1 || ctx.windowCaptures.active.size() != 1) ++failures;
        metadata.iconified = restore;
        int updates = 0;
        auto update = ctx.coreEvents->update.listen([&] {
            ++updates;
            metadata.iconified = !restore;
        });
        const int before = results;
        // A newly minimized window has no drawable; both paths exit without presenting.
        const internal::WindowTickPresentation presentation{[] {}, [] { return false; }, [] {}};
        if (internal::runWindowTick(std::chrono::steady_clock::now(), .016, false, &presentation, restore)) ++failures;
        update.disconnect();
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        if (updates != 1 || save->done.load() || results != before || fs::exists(path) ||
            backend->starts != 1 || ctx.windowCaptures.active.size() != 1) ++failures;
        // Service must also leave a newly minimized transfer untouched.
        const int polls = backend->polls;
        internal::advanceWindowCaptures(&ctx, false);
        if (!restore && backend->polls != polls) ++failures;
        if (save->done.load()) ++failures;
        metadata.iconified = false;
        backend->ready = true;
        internal::advanceWindowCaptures(&ctx, false);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (results == before && std::chrono::steady_clock::now() < deadline) {
            internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
            std::this_thread::yield();
        }
        if (!save->done.load() || !save->result || results != before + 1 || backend->starts != 1) ++failures;
        internal::advanceWindowCaptures(&ctx, false);
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        if (results != before + 1) ++failures;
        std::printf("active capture %s inside update (%s): %s\n", restore ? "restored" : "minimized",
            admitted ? "admitted" : "app", failures == beforeFailures ? "PASS" : "FAIL");
    }
    listener.disconnect();
    // Closing a minimized window still fails every accepted request once, with
    // the closed reason and one warning, whether queued or already active.
    for (bool active : {false, true}) {
        int completions = 0, warnings = 0;
        auto completed = onScreenshotSave().listen([&](ScreenshotSaveEventArgs& event) {
            ++completions;
            if (event.result.error != SaveError::WriteFailed ||
                event.result.message != "Window closed before screenshot capture" || !isMainThread()) ++failures;
        });
        auto logs = getLogger().onLog.listen([&](LogEventArgs& event) {
            if (event.level == LogLevel::Warning && event.message.find("minimized-closed.png") != std::string::npos &&
                event.message.find("Window closed before screenshot capture") != std::string::npos) ++warnings;
        });
        {
            tcCoreTest::WindowFixture fixture;
            auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
            auto& metadata = internal::WindowRequestAccess::binding(*fixture.window).metadata;
            metadata.trust_hidden_signals = true;
            ctx.windowCaptures.backend = std::make_shared<CaptureBackend>();
            auto save = internal::submitScreenshot(&ctx, directory / "minimized-closed.png");
            if (active) internal::advanceWindowCaptures(&ctx, true);
            metadata.iconified = true;
            internal::WindowRequestAccess::acceptCodeQuit(*fixture.window);
            internal::failWindowCaptures(ctx, false, true);
            if (!save->done.load()) ++failures;
        }
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        if (completions != 1 || warnings != 1) ++failures;
    }
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        auto& metadata = internal::WindowRequestAccess::binding(*fixture.window).metadata;
        metadata.trust_hidden_signals = true;
        metadata.hidden = true;
        auto save = internal::submitScreenshot(&ctx, directory / "hidden.png");
        internal::advanceWindowCaptures(&ctx, false);
        if (!save->queued || save->done.load() || ctx.windowCaptures.pending.size() != 1) ++failures;
        metadata.hidden = false;
        metadata.occluded = true;
        if (internal::windowCaptureMinimized(ctx)) ++failures;
        metadata.iconified = true;
        metadata.trust_hidden_signals = false;
        if (internal::windowCaptureMinimized(ctx)) ++failures;
    }
    internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
    fs::remove_all(directory);
    std::printf("minimized pending/active screenshots save once after restore; close warns once: %s\n", failures ? "FAIL" : "PASS");
}
#endif
struct HeadlessScreenshotApp : App {
    EventListener listener;
    bool called = false, delivered = false;
    std::chrono::steady_clock::time_point deadline;
    void setup() override {
        deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        listener = onScreenshotSave().listen([this](ScreenshotSaveEventArgs& e) {
            delivered = true;
            if (!called || e.result || !isMainThread()) ++failures;
            exitApp();
        });
        if (saveScreenshot(fs::temp_directory_path() / "headless-screenshot.png")) ++failures;
        if (delivered) ++failures;
        called = true;
    }
    void update() override {
        if (std::chrono::steady_clock::now() > deadline) { ++failures; exitApp(1); }
    }
    void cleanup() override {
        if (!delivered) ++failures;
        std::printf("headless save reports deferred failure: %s\n", delivered ? "PASS" : "FAIL");
    }
};
struct ScreenshotOwner : App {
    EventListener completion;
    explicit ScreenshotOwner(int& calls) {
        completion = onScreenshotSave().listen([&calls](ScreenshotSaveEventArgs&) { ++calls; });
    }
};
}
TC_CORE_TEST_MAIN() {
    getMainThreadId();
    internal::appRunToken() = std::make_shared<std::atomic<bool>>(true);
#ifndef __EMSCRIPTEN__
    checkMinimizedScreenshots();
#endif
    int completions = 0;
    auto listener = onScreenshotSave().listen([&](ScreenshotSaveEventArgs& args) {
        ++completions;
        if (args.result || !isMainThread()) ++failures;
    });
    {
        tcCoreTest::WindowFixture closing;
        internal::submitScreenshot(&trussc::internal::WindowRequestAccess::context(*closing.window), "closed.png");
    }
    internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
    if (completions != 1) ++failures;
    int retiredCalls = 0;
    std::weak_ptr<App> lifetime;
    {
        tcCoreTest::WindowFixture closing;
        closing.window->setApp<ScreenshotOwner>(retiredCalls);
        internal::applyPendingAppForTests(*closing.window);
        auto app = closing.window->getApp();
        lifetime = app;
        internal::AppOwnerScope owner(internal::appOwner(*app));
        internal::submitScreenshot(&trussc::internal::WindowRequestAccess::context(*closing.window), "owned-closed.png");
    }
    internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
    if (!lifetime.expired() || retiredCalls != 0 || completions != 1) ++failures;
    std::printf("retired App receives no completion and is not retained: %s\n", failures ? "FAIL" : "PASS");
    std::printf("window close completes with failure: %s\n", failures ? "FAIL" : "PASS");
    int endedRunErrors = 0;
    auto logs = getLogger().onLog.listen([&](LogEventArgs& args) {
        if (args.level == LogLevel::Error &&
            args.message.find("ended-run.png") != std::string::npos &&
            args.message.find("Window closed before screenshot capture (the App that requested it has ended)") != std::string::npos)
            ++endedRunErrors;
    });
    for (int pass = 0; pass < 2; ++pass) {
        internal::appRunToken() = std::make_shared<std::atomic<bool>>(true);
        {
            tcCoreTest::WindowFixture closing;
            internal::submitScreenshot(&internal::WindowRequestAccess::context(*closing.window), "ended-run.png");
            *internal::appRunToken() = false;
        }
        if (endedRunErrors != pass + 1) ++failures; // synchronous, before mailbox drain
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
    }
    const bool endedRunReported = endedRunErrors == 2 && completions == 1;
    if (!endedRunReported) ++failures;
    std::printf("ended run reports every canceled screenshot without completion: %s\n", endedRunReported ? "PASS" : "FAIL");
    listener.disconnect();
    logs.disconnect();
    const auto headlessResult = runHeadlessApp<HeadlessScreenshotApp>();
    return failures || headlessResult ? 1 : 0;
}
