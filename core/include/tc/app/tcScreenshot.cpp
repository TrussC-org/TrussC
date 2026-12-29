#include <TrussC.h>

namespace trussc {
Event<ScreenshotSaveEventArgs>& onScreenshotSave() {
    static auto* event = new Event<ScreenshotSaveEventArgs>;
    return *event;
}
namespace internal {
std::FILE* openScreenshotTemporary(const fs::path& path, fs::path& temporary) {
    static std::atomic<uint64_t> next{0};
    for (;;) {
        temporary = path;
        temporary += "." + std::to_string(next.fetch_add(1)) + ".tmp";
        // Exclusive creation also prevents collisions with other processes or
        // stale temporaries. Never truncate somebody else's in-flight encoder.
        auto* file = openFile(temporary, "wbx");
        if (file || errno != EEXIST) return file;
    }
}
struct ScreenshotState : ScreenshotWriteResult {
    std::weak_ptr<std::atomic<bool>> run = appRunToken();
    std::weak_ptr<AppOwner> owner = currentAppOwner();
    std::shared_ptr<WindowCaptureBuffer> image;
    std::shared_ptr<WindowCaptureRequest> capture;
    bool captured = false;
};
namespace {
struct Writer {
    std::mutex mutex;
    // A nonempty queue includes the job currently being written. Only the
    // transition from empty to nonempty launches a G1-retired worker.
    std::deque<std::shared_ptr<ScreenshotState>> jobs;
};
Writer& writer() { static auto* value = new Writer; return *value; }
// The App that requested the save has ended, so its onScreenshotSave() listeners
// are gone. A written file needs no report; a failure is still logged.
void reportUndeliverable(const ScreenshotState& state, const SaveResult& result) {
    if (result) return;
    logError("Screenshot") << pathToDisplayUtf8(state.path) << ": " << result.message
        << " (the App that requested it has ended)";
}
void complete(const std::shared_ptr<ScreenshotState>& state, SaveResult result, bool reported = false) {
    // Release the captured pixels before posting completion.
    state->image.reset();
    state->result = result;
    state->done.store(true, std::memory_order_release);
    if (!appRunIsAlive(state->run)) {
        if (!reported) reportUndeliverable(*state, result);
        return;
    }
    enqueueResourceLoad([state, result = std::move(result), reported]() mutable {
        if (!appRunIsAlive(state->run)) {
            if (!reported) reportUndeliverable(*state, result);
            return;
        }
        AppOwnerScope scope(state->owner.lock());
        ScreenshotSaveEventArgs args{state->path, std::move(result)};
        onScreenshotSave().notify(args); // snapshot survives a listener deleting itself
    });
}
void write(const std::shared_ptr<ScreenshotState>& state) {
    auto& owner = writer();
    bool launch;
    {
        std::lock_guard<std::mutex> lock(owner.mutex);
        auto& queue = owner.jobs;
        launch = queue.empty();
        queue.push_back(state);
    }
    if (!launch) return;
    startResourceLoad([&owner] {
        for (;;) {
            std::shared_ptr<ScreenshotState> job;
            {
                std::lock_guard<std::mutex> lock(owner.mutex);
                job = owner.jobs.front();
            }
            fs::path resolved;
            auto result = prepareOutputPath(job->path, resolved, "Screenshot");
            if (result) {
                prepareWindowCapture(*job->image);
                result = writeScreenshotPixels(*job->image->pixels, job->path);
            }
            complete(job, std::move(result));
            std::lock_guard<std::mutex> lock(owner.mutex);
            owner.jobs.pop_front();
            if (owner.jobs.empty()) return;
        }
    });
}
}
ScreenshotQueue::ScreenshotQueue() = default;
ScreenshotQueue::~ScreenshotQueue() { registration.reset(); closeScreenshots(*this); }
const fs::path& screenshotPath(const std::shared_ptr<ScreenshotState>& state) { return state->path; }
void closeScreenshots(ScreenshotQueue& window) noexcept {
    if (frameworkShutdown()) return;
    TeardownSteps steps;
    // Pop one at a time: moving the whole deque allocates a container proxy
    // on MSVC, which must not happen in this noexcept teardown.
    while (!window.pending.empty()) {
        auto job = std::move(window.pending.front());
        window.pending.pop_front();
        if (job->captured || job->done.load()) continue;
        steps.run("screenshot cancellation", [&] {
            if (job->capture) finishWindowCapture(*job->capture);
            else complete(job, SaveResult::fail(SaveError::WriteFailed,
                                                "Window closed before screenshot capture"));
        });
    }
}
std::shared_ptr<ScreenshotWriteResult> submitScreenshot(WindowContext* window, const fs::path& requested,
                                                       std::shared_ptr<void> admission) {
    auto state = std::make_shared<ScreenshotState>();
    state->path = requested;
    auto reject = [&](SaveResult result) {
        reportSaveFailure(result, "Screenshot");
        complete(state, std::move(result), true);
        return state;
    };
#ifdef __EMSCRIPTEN__
    state->path = resolveScreenshotDownloadName(requested);
    fs::path resolved;
    auto prepared = prepareOutputPath(state->path, resolved, "Screenshot", true);
#else
    if (requested.empty()) return reject(SaveResult::fail(SaveError::WriteFailed, "No file name in path"));
    std::error_code ec;
    state->path = fs::absolute(resolveScreenshotPath(requested), ec).lexically_normal();
    if (ec) return reject(SaveResult::fail(SaveError::WriteFailed, ec.message()));
    fs::path resolved;
    auto prepared = prepareOutputPath(state->path, resolved, "Screenshot");
#endif
    // prepareOutputPath already logs rejected paths.
    if (!prepared) { complete(state, std::move(prepared), true); return state; }
    if (!window) return reject(SaveResult::fail(SaveError::WriteFailed, "No render window for screenshot"));
    if (windowCaptureMinimized(*window))
        return reject(SaveResult::fail(SaveError::WindowMinimized, "Window is minimized before screenshot capture"));
    auto& queue = window->asyncScreenshots;
    if (!queue.registration)
        queue.registration = registerResourceStop([&queue] { closeScreenshots(queue); });
#ifndef __EMSCRIPTEN__
    state->capture = queueWindowCapture(*window, 0, admission);
    state->capture->waitWhileHidden = !admission;
    state->capture->completed = [weak = std::weak_ptr<ScreenshotState>(state),
                                 capture = std::weak_ptr<WindowCaptureRequest>(state->capture)](auto image) {
        auto job = weak.lock();
        if (!job) return; // An expired MCP deferral releases an unstarted save.
        const auto request = capture.lock();
        const bool minimized = request && request->failure == SaveError::WindowMinimized;
        job->capture.reset();
        if (!image || !appRunIsAlive(job->run)) {
            complete(job, SaveResult::fail(minimized ? SaveError::WindowMinimized : SaveError::WriteFailed,
                minimized ? "Window is minimized before screenshot capture" : "Window closed before screenshot capture"));
            return;
        }
        job->captured = true;
        job->image = std::move(image);
        write(job);
    };
#endif
    // App saves live until capture; MCP saves live with their admitted deferral.
    if (!admission) queue.pending.push_back(state);
    state->queued = true;
    window->loop.redrawCount = std::max(window->loop.redrawCount, 1);
    return state;
}
void captureScreenshots(ScreenshotQueue& window) {
#ifdef __EMSCRIPTEN__
    auto jobs = std::move(window.pending);
    window.pending.clear();
    for (auto& state : jobs)
        captureScreenshotDownload(state->path, [state](SaveResult result) { complete(state, std::move(result)); });
#else
    window.pending.erase(std::remove_if(window.pending.begin(), window.pending.end(), [](auto& state) {
        return state->captured || state->done.load();
    }), window.pending.end());
#endif
}

}
void saveScreenshotAsync(const fs::path& path) { saveScreenshot(path); }
}
