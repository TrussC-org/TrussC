#pragma once
#include "tc/utils/tcSaveResult.h"
#include "tc/utils/tcResourceLoad.h"
#include <deque>
#include "internal/tcMcpScreenshot.h"

namespace trussc {
namespace fs = std::filesystem;
class Pixels;
struct ScreenshotSaveEventArgs {
    fs::path path;
    SaveResult result;
};
// Capture the requesting window at its next present; completion is delivered
// on main in a later frame. Native readback itself still runs on main.
// Completions are delivered during runApp / runHeadlessApp; in a bare main()
// without an app run, no completion event fires.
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
void submitScreenshot(ScreenshotQueue* window, const fs::path& path);
void captureScreenshots(ScreenshotQueue& window);
void closeScreenshots(ScreenshotQueue& window) noexcept;
#ifdef __EMSCRIPTEN__
void captureScreenshotDownload(const fs::path& path, std::function<void(SaveResult)> done);
#endif
}
}
