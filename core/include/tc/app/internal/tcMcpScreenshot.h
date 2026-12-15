#pragma once
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace trussc {
class Pixels;
namespace internal {
struct WindowContext;
// Only the MCP image tool uses this queue; public captures stay synchronous.
struct McpCaptureBuffer {
    enum class Layout { RGBA8, BGRA8, RGB10A2 };
    std::shared_ptr<Pixels> pixels;
    Layout layout = Layout::RGBA8;
    bool bottomUp = false;
    bool premultiplied = false;
    std::once_flag prepared;
};
struct McpScreenshotRequest {
    int width = 0;
    bool done = false;
    std::shared_ptr<McpCaptureBuffer> image;
    std::shared_ptr<void> admission;
};
struct McpCaptureBackend {
    enum class PollState { Pending, Complete, Failed };
    virtual ~McpCaptureBackend() = default;
    // A single native transfer per window. lease survives native completion,
    // including when timeout/close has already answered the HTTP requests.
    virtual bool start(int width, const std::shared_ptr<McpCaptureBuffer>& image,
                       const std::shared_ptr<void>& lease) = 0;
    virtual PollState poll() = 0;
};
struct McpScreenshotQueue {
    std::vector<std::weak_ptr<McpScreenshotRequest>> pending;
    std::vector<std::shared_ptr<McpScreenshotRequest>> active;
    std::vector<std::shared_ptr<Pixels>> buffers;
    std::shared_ptr<McpCaptureBuffer> image;
    std::shared_ptr<McpCaptureBackend> backend;
};
std::shared_ptr<McpCaptureBackend> makeMcpCaptureBackend();
std::shared_ptr<McpScreenshotRequest> queueMcpScreenshot(WindowContext&, int width);
void advanceMcpScreenshots(const void* target);
void failMcpScreenshots(WindowContext&) noexcept;
void cancelMcpScreenshots(WindowContext&) noexcept;
void allocateMcpCapture(McpCaptureBuffer&, int width, int height);
void prepareMcpCapture(McpCaptureBuffer&);
// Smallest mip whose width still covers the request (zero means full size).
inline unsigned mcpCaptureMip(int width, int requested) {
    unsigned level = 0;
    if (requested > 0) while (width / 2 >= requested) { width /= 2; ++level; }
    return level;
}
}
}
