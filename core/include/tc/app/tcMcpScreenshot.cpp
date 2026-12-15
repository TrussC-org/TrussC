#include <TrussC.h>
#include "../../../platform/tcWindowCaptureAlpha.h"

namespace trussc::internal {
namespace {
// Register only windows that use this tool. Ordinary frame drains neither
// allocate a window list nor dereference arbitrary deferred-target tokens.
using CaptureWindows = std::map<const void*, WindowContext*>;
CaptureWindows*& captureWindows() {
    static CaptureWindows* windows = nullptr;
    return windows;
}
}
std::shared_ptr<McpScreenshotRequest> queueMcpScreenshot(WindowContext& ctx, int width) {
    auto request = std::make_shared<McpScreenshotRequest>();
    request->admission = mcp::internal::acquireScreenshotCredit();
    request->width = width;
    auto& windows = captureWindows();
    if (!windows) windows = new CaptureWindows;
    (*windows)[&ctx] = &ctx;
    ctx.mcpScreenshots.pending.push_back(request);
    return request;
}
void allocateMcpCapture(McpCaptureBuffer& image, int width, int height) {
    size_t rowBytes = 0, bytes = 0;
    if (!captureLayout(width, height, 4, rowBytes, bytes))
        throw std::runtime_error("invalid screenshot dimensions");
    auto& pixels = *image.pixels;
    if (pixels.getWidth() != width || pixels.getHeight() != height || !pixels.isAllocated())
        pixels.allocate(width, height, 4);
}
void prepareMcpCapture(McpCaptureBuffer& image) {
    std::call_once(image.prepared, [&] {
        auto& pixels = *image.pixels;
        auto* data = pixels.getData();
        const size_t count = pixels.getTotalBytes() / 4;
        if (image.layout == McpCaptureBuffer::Layout::BGRA8) {
            for (size_t i = 0; i < count; ++i) std::swap(data[4*i], data[4*i+2]);
        } else if (image.layout == McpCaptureBuffer::Layout::RGB10A2) {
            for (size_t i = 0; i < count; ++i) {
                uint32_t packed;
                std::memcpy(&packed, data + 4*i, 4);
                data[4*i] = (packed & 1023) >> 2;
                data[4*i+1] = ((packed >> 10) & 1023) >> 2;
                data[4*i+2] = ((packed >> 20) & 1023) >> 2;
                data[4*i+3] = (packed >> 30) * 85;
            }
        }
        if (image.bottomUp) {
            const size_t stride = size_t(pixels.getWidth()) * 4;
            for (int y = 0; y < pixels.getHeight()/2; ++y)
                std::swap_ranges(data + size_t(y)*stride, data + size_t(y+1)*stride,
                                 data + size_t(pixels.getHeight()-1-y)*stride);
        }
        normalizeWindowCaptureAlpha(data, count, image.premultiplied);
    });
}
void failMcpScreenshots(WindowContext& ctx) noexcept {
    auto& queue = ctx.mcpScreenshots;
    for (auto& weak : queue.pending) if (auto request = weak.lock()) request->done = true;
    queue.pending.clear();
    for (auto& request : queue.active) { request->image.reset(); request->done = true; }
}
void cancelMcpScreenshots(WindowContext& ctx) noexcept {
    if (auto* windows = captureWindows()) windows->erase(&ctx);
    failMcpScreenshots(ctx);
    auto& queue = ctx.mcpScreenshots;
    queue.backend.reset();
    queue.active.clear();
    queue.image.reset();
    queue.buffers.clear();
}
void advanceMcpScreenshots(const void* target) {
    const auto* windows = captureWindows();
    if (!windows) return;
    const auto found = windows->find(target);
    if (found == windows->end()) return;
    auto& ctx = *found->second;
    auto& queue = ctx.mcpScreenshots;
    if (queue.pending.empty() && queue.active.empty()) return;
    if (ctx.hostWindow && (!ctx.hostWindow->isVisible() || ctx.hostWindow->isOccluded() ||
                           WindowRequestAccess::closeRequested(*ctx.hostWindow))) {
        failMcpScreenshots(ctx);
        return;
    }
    try {
        if (!queue.active.empty()) {
            const auto status = queue.backend->poll();
            if (status == McpCaptureBackend::PollState::Pending) return;
            for (auto& request : queue.active) {
                // A hidden/reloaded window can already have failed this request.
                if (!request->done) {
                    if (status == McpCaptureBackend::PollState::Complete) request->image = queue.image;
                    request->done = true;
                }
            }
            queue.active.clear();
            queue.image.reset();
        }
        int width = 0;
        bool fullSize = false;
        for (auto& weak : queue.pending) if (auto request = weak.lock()) {
            if (request->done) continue;
            fullSize |= request->width == 0;
            width = (std::max)(width, request->width);
            queue.active.push_back(std::move(request));
        }
        queue.pending.clear();
        if (queue.active.empty()) return;
        if (!queue.backend) queue.backend = makeMcpCaptureBackend();
        if (!queue.backend) { cancelMcpScreenshots(ctx); return; }
        auto image = std::make_shared<McpCaptureBuffer>();
        // Workers own their buffer until encoding finishes. Reuse only a free
        // buffer; concurrent HTTP encodes must never observe a later capture.
        for (auto& buffer : queue.buffers) if (buffer.use_count() == 1) { image->pixels = buffer; break; }
        if (!image->pixels) {
            image->pixels = std::make_shared<Pixels>();
            queue.buffers.push_back(image->pixels);
        }
        queue.image = image;
        // Native completion keeps admission even if the deferral times out.
        auto leases = std::make_shared<std::vector<std::shared_ptr<void>>>();
        for (auto& request : queue.active) leases->push_back(request->admission);
        if (!queue.backend->start(fullSize ? 0 : width, image, leases)) cancelMcpScreenshots(ctx);
    } catch (...) {
        cancelMcpScreenshots(ctx);
    }
}
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__) || (defined(__APPLE__) && TARGET_OS_IPHONE) || (!defined(__linux__) && !defined(_WIN32) && !defined(__APPLE__))
namespace {
// Keep the existing mobile/Web capture behavior outside the desktop Decision.
class SynchronousMcpCapture final : public McpCaptureBackend {
public:
    bool start(int, const std::shared_ptr<McpCaptureBuffer>& image, const std::shared_ptr<void>&) override {
        const bool ok = captureWindow(*image->pixels);
        if (ok) std::call_once(image->prepared, [] {}); // already normalized by the native synchronous path
        return ok;
    }
    PollState poll() override { return PollState::Complete; }
};
}
std::shared_ptr<McpCaptureBackend> makeMcpCaptureBackend() { return std::make_shared<SynchronousMcpCapture>(); }
#endif
}
