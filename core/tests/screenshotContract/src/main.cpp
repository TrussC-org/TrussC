#include "../../common/tcWindowTest.h"
#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cstdio>
using namespace tc;
namespace {
int failures = 0;
#ifndef __EMSCRIPTEN__
struct CaptureBackend : internal::WindowCaptureBackend {
    int starts = 0;
    bool start(int, const std::shared_ptr<internal::WindowCaptureBuffer>&,
               const std::vector<internal::WindowCaptureCrop>&, const std::shared_ptr<void>&) override {
        ++starts; return true;
    }
    PollState poll() override { return PollState::Complete; }
};
void checkMinimizedScreenshots() {
    int results = 0;
    auto listener = onScreenshotSave().listen([&](ScreenshotSaveEventArgs& event) {
        ++results;
        if (event.result.error != SaveError::WindowMinimized ||
            event.result.message != "Window is minimized before screenshot capture" || !isMainThread()) ++failures;
    });
    // The native metadata contract is shared by Win32, macOS and X11/Xwayland.
    // No display or GPU is needed to test both sides of the deferred boundary.
    for (bool deferred : {false, true}) for (bool admitted : {false, true}) {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        auto& metadata = internal::WindowRequestAccess::binding(*fixture.window).metadata;
        metadata.trust_hidden_signals = true;
        metadata.hidden = metadata.occluded = metadata.iconified = false;
        std::shared_ptr<internal::ScreenshotWriteResult> save;
        auto admission = admitted ? std::make_shared<int>(1) : nullptr;
        if (deferred) save = internal::submitScreenshot(&ctx, "minimized.png", admission);
        metadata.iconified = true;
        if (!deferred) save = internal::submitScreenshot(&ctx, "minimized.png", admission);
        else internal::advanceWindowCaptures(&ctx, false);
        if (!save->done.load() || save->queued != deferred ||
            save->result.error != SaveError::WindowMinimized ||
            !ctx.windowCaptures.pending.empty()) ++failures;
        const int before = results;
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        if (results != before + 1) ++failures;
        metadata.iconified = false;
        internal::advanceWindowCaptures(&ctx, false);
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        if (results != before + 1) ++failures; // no automatic retry after restore
    }
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        auto& metadata = internal::WindowRequestAccess::binding(*fixture.window).metadata;
        metadata.trust_hidden_signals = true;
        auto save = internal::submitScreenshot(&ctx, "active-minimized.png");
        auto request = ctx.windowCaptures.pending.front().lock();
        ctx.windowCaptures.pending.clear();
        ctx.windowCaptures.active.push_back(request);
        auto backend = std::make_shared<CaptureBackend>();
        ctx.windowCaptures.backend = backend;
        metadata.iconified = true;
        internal::advanceWindowCaptures(&ctx, false);
        if (!save->done.load() || save->result.error != SaveError::WindowMinimized ||
            !request->done || backend->starts != 0 || !ctx.windowCaptures.active.empty()) ++failures;
        const int before = results;
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        internal::advanceWindowCaptures(&ctx, false);
        internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
        if (results != before + 1) ++failures;
    }
    {
        tcCoreTest::WindowFixture fixture;
        auto& ctx = internal::WindowRequestAccess::context(*fixture.window);
        auto& metadata = internal::WindowRequestAccess::binding(*fixture.window).metadata;
        metadata.trust_hidden_signals = true;
        metadata.hidden = true;
        auto save = internal::submitScreenshot(&ctx, "hidden.png");
        internal::advanceWindowCaptures(&ctx, false);
        if (!save->queued || save->done.load() || ctx.windowCaptures.pending.size() != 1) ++failures;
        // Hidden and covered are not minimized; untrusted native observations
        // also retain their existing visibility policy.
        metadata.hidden = false; metadata.occluded = true;
        if (internal::windowCaptureMinimized(ctx)) ++failures;
        metadata.iconified = true; metadata.trust_hidden_signals = false;
        if (internal::windowCaptureMinimized(ctx)) ++failures;
        listener.disconnect(); // teardown still reports the existing close failure
    }
    internal::deliverResourceLoadBatch(internal::takeResourceLoadBatch());
    std::printf("minimized screenshots fail without waiting or retry; hidden saves wait: %s\n", failures ? "FAIL" : "PASS");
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
