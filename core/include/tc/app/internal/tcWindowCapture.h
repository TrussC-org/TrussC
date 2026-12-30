#pragma once
#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace trussc {
class Pixels;
namespace internal {
struct WindowContext;
// Internal queue shared by file saves and MCP image requests.
struct WindowCaptureBuffer {
    enum class Layout { RGBA8, BGRA8, RGB10A2 };
    std::shared_ptr<Pixels> pixels;
    Layout layout = Layout::RGBA8;
    bool bottomUp = false;
    bool premultiplied = false;
    std::once_flag prepared;
};
struct WindowCaptureRegion {
    int x = 0, y = 0, width = 0, height = 0;
    bool operator==(const WindowCaptureRegion& other) const {
        return x == other.x && y == other.y && width == other.width && height == other.height;
    }
};
struct WindowCaptureCrop {
    WindowCaptureRegion region;
    std::shared_ptr<WindowCaptureBuffer> image;
};
struct WindowCaptureRequest {
    int width = 0;
    bool done = false;
    bool waitWhileHidden = false;
    std::function<void(std::shared_ptr<WindowCaptureBuffer>)> completed;
    std::shared_ptr<WindowCaptureBuffer> image;
    std::shared_ptr<void> admission;
    std::optional<std::array<double, 4>> crop;
    WindowCaptureCrop cropped;
    int sourceWidth = 0, sourceHeight = 0;
    float dpiScale = 1;
    bool cropEmpty = false;
};
struct WindowCaptureBackend {
    enum class PollState { Pending, Complete, Failed };
    virtual ~WindowCaptureBackend() = default;
    // A single native transfer per window. lease survives native completion,
    // including when timeout/close has already answered the HTTP requests.
    virtual bool start(int width, const std::shared_ptr<WindowCaptureBuffer>& image,
                       const std::vector<WindowCaptureCrop>& crops,
                       const std::shared_ptr<void>& lease) = 0;
    virtual PollState poll() = 0;
};
struct WindowCaptureQueue {
    std::vector<std::weak_ptr<WindowCaptureRequest>> pending;
    std::vector<std::shared_ptr<WindowCaptureRequest>> active;
    std::vector<std::shared_ptr<Pixels>> buffers;
    std::vector<std::shared_ptr<Pixels>> cropBuffers;
    std::shared_ptr<WindowCaptureBuffer> image;
    std::shared_ptr<WindowCaptureBackend> backend;
    std::vector<WindowCaptureCrop> crops;
};
std::shared_ptr<WindowCaptureBackend> makeWindowCaptureBackend();
std::shared_ptr<WindowCaptureRequest> queueWindowCapture(WindowContext&, int width, std::shared_ptr<void> admission = {});
void finishWindowCapture(WindowCaptureRequest&, std::shared_ptr<WindowCaptureBuffer> = {});
// Pending captures request a frame only for EVENT_DRIVEN drawing.
bool windowCaptureNeedsFrame(const WindowContext&);
// Poll with the target window context current; only start readbacks after a frame.
void advanceWindowCaptures(const void* target, bool frameAvailable = true);
bool windowCaptureMinimized(const WindowContext&);
void failWindowCaptures(WindowContext&, bool includeWaiting = true) noexcept;
// Scheduler cancellation uses the same minimized snapshot as tick admission.
void failWindowCaptures(WindowContext&, bool includeWaiting, bool minimized) noexcept;
void cancelWindowCaptures(WindowContext&) noexcept;
void allocateWindowCapture(WindowCaptureBuffer&, int width, int height);
void prepareWindowCapture(WindowCaptureBuffer&);
// Clip in floating point before integer conversion; cover fractional pixel edges.
WindowCaptureRegion clipWindowCaptureCrop(const std::array<double, 4>&, int width, int height, double dpiScale);
// Fallbacks that already read the full frame use the same normalized CPU crop.
void cropWindowCapture(WindowCaptureBuffer&, const std::vector<WindowCaptureCrop>&);
// Smallest mip whose width still covers the request (zero means full size).
inline unsigned windowCaptureMip(int width, int requested) {
    unsigned level = 0;
    if (requested > 0) while (width / 2 >= requested) { width /= 2; ++level; }
    return level;
}
}
}
