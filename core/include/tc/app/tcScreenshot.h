#pragma once
#include "tc/utils/tcSaveResult.h"
#include "tc/utils/tcResourceLoad.h"
#include <deque>
#include "internal/tcWindowCapture.h"

namespace trussc {
namespace fs = std::filesystem;
class Pixels;
struct ScreenshotSaveEventArgs {
    fs::path path;
    SaveResult result;
};
// Capture at the next present; desktop readback and file writing are asynchronous.
// Completion is delivered on main a few frames later.
// Completions are delivered during runApp / runHeadlessApp; in a bare main()
// without an app run, no completion event fires.
[[deprecated("Use saveScreenshot() instead. Will be removed in v1.0.0")]]
void saveScreenshotAsync(const fs::path& path);
// Completions are delivered during runApp / runHeadlessApp; in a bare main()
// without an app run, no completion event fires.
Event<ScreenshotSaveEventArgs>& onScreenshotSave();

namespace internal {
struct ScreenshotState;
struct ScreenshotQueue {
    ScreenshotQueue();
    ScreenshotQueue(const ScreenshotQueue&) = delete;
    ScreenshotQueue& operator=(const ScreenshotQueue&) = delete;
    std::shared_ptr<std::function<void()>> registration;
    std::deque<std::shared_ptr<ScreenshotState>> pending;
    ~ScreenshotQueue();
};
struct ScreenshotWriteResult {
    fs::path path;
    bool queued = false;
    std::atomic<bool> done{false};
    SaveResult result;
};
const fs::path& screenshotPath(const std::shared_ptr<ScreenshotState>&);
std::shared_ptr<ScreenshotWriteResult> submitScreenshot(WindowContext* window, const fs::path& path,
                                                       std::shared_ptr<void> admission = {});
void captureScreenshots(ScreenshotQueue& window);
void closeScreenshots(ScreenshotQueue& window) noexcept;
#ifdef __EMSCRIPTEN__
void captureScreenshotDownload(const fs::path& path, std::function<void(SaveResult)> done);
#endif
}
}
