#pragma once
#include <functional>
#include <memory>
#include <mutex>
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
struct WindowCaptureRequest {
    int width = 0;
    bool done = false;
    bool waitWhileHidden = false;
    std::function<void(std::shared_ptr<WindowCaptureBuffer>)> completed;
    std::shared_ptr<WindowCaptureBuffer> image;
    std::shared_ptr<void> admission;
};
struct WindowCaptureBackend {
    enum class PollState { Pending, Complete, Failed };
    virtual ~WindowCaptureBackend() = default;
    // A single native transfer per window. lease survives native completion,
    // including when timeout/close has already answered the HTTP requests.
    virtual bool start(int width, const std::shared_ptr<WindowCaptureBuffer>& image,
                       const std::shared_ptr<void>& lease) = 0;
    virtual PollState poll() = 0;
};
struct WindowCaptureQueue {
    std::vector<std::weak_ptr<WindowCaptureRequest>> pending;
    std::vector<std::shared_ptr<WindowCaptureRequest>> active;
    std::vector<std::shared_ptr<Pixels>> buffers;
    std::shared_ptr<WindowCaptureBuffer> image;
    std::shared_ptr<WindowCaptureBackend> backend;
};
std::shared_ptr<WindowCaptureBackend> makeWindowCaptureBackend();
std::shared_ptr<WindowCaptureRequest> queueWindowCapture(WindowContext&, int width, std::shared_ptr<void> admission = {});
void finishWindowCapture(WindowCaptureRequest&, std::shared_ptr<WindowCaptureBuffer> = {});
void advanceWindowCaptures(const void* target);
void failWindowCaptures(WindowContext&, bool includeWaiting = true) noexcept;
void cancelWindowCaptures(WindowContext&) noexcept;
void allocateWindowCapture(WindowCaptureBuffer&, int width, int height);
void prepareWindowCapture(WindowCaptureBuffer&);
// Smallest mip whose width still covers the request (zero means full size).
inline unsigned windowCaptureMip(int width, int requested) {
    unsigned level = 0;
    if (requested > 0) while (width / 2 >= requested) { width /= 2; ++level; }
    return level;
}
}
}
