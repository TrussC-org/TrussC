#include <TrussC.h>
#include "../../../platform/tcWindowCaptureAlpha.h"

namespace trussc::internal {
namespace {
// Register only windows with captures. Ordinary frame drains neither
// allocate a window list nor dereference arbitrary deferred-target tokens.
using CaptureWindows = std::map<const void*, WindowContext*>;
CaptureWindows*& captureWindows() {
    static CaptureWindows* windows = nullptr;
    return windows;
}
}
std::shared_ptr<WindowCaptureRequest> queueWindowCapture(WindowContext& ctx, int width, std::shared_ptr<void> admission) {
    auto request = std::make_shared<WindowCaptureRequest>();
    request->admission = std::move(admission);
    request->width = width;
    auto& windows = captureWindows();
    if (!windows) windows = new CaptureWindows;
    (*windows)[&ctx] = &ctx;
    ctx.windowCaptures.pending.push_back(request);
    return request;
}
void allocateWindowCapture(WindowCaptureBuffer& image, int width, int height) {
    size_t rowBytes = 0, bytes = 0;
    if (!captureLayout(width, height, 4, rowBytes, bytes))
        throw std::runtime_error("invalid screenshot dimensions");
    auto& pixels = *image.pixels;
    if (pixels.getWidth() != width || pixels.getHeight() != height || !pixels.isAllocated())
        pixels.allocate(width, height, 4);
}
void prepareWindowCapture(WindowCaptureBuffer& image) {
    std::call_once(image.prepared, [&] {
        auto& pixels = *image.pixels;
        auto* data = pixels.getData();
        const size_t count = pixels.getTotalBytes() / 4;
        if (image.layout == WindowCaptureBuffer::Layout::BGRA8) {
            for (size_t i = 0; i < count; ++i) std::swap(data[4*i], data[4*i+2]);
        } else if (image.layout == WindowCaptureBuffer::Layout::RGB10A2) {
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
void finishWindowCapture(WindowCaptureRequest& request, std::shared_ptr<WindowCaptureBuffer> image) {
    if (request.done) return;
    request.image = std::move(image);
    request.done = true;
    auto callback = std::move(request.completed);
    if (callback) callback(request.image);
}
void failWindowCaptures(WindowContext& ctx, bool includeWaiting) noexcept {
    auto& queue = ctx.windowCaptures;
    TeardownSteps steps;
    for (auto& weak : queue.pending) if (auto request = weak.lock()) {
        if (includeWaiting || !request->waitWhileHidden) steps.run("capture cancellation", [&] { finishWindowCapture(*request); });
    }
    queue.pending.erase(std::remove_if(queue.pending.begin(), queue.pending.end(), [](auto& weak) {
        auto request = weak.lock(); return !request || request->done;
    }), queue.pending.end());
    for (auto& request : queue.active) steps.run("capture cancellation", [&] { finishWindowCapture(*request); });
}
void cancelWindowCaptures(WindowContext& ctx) noexcept {
    if (auto* windows = captureWindows()) windows->erase(&ctx);
    failWindowCaptures(ctx);
    auto& queue = ctx.windowCaptures;
    queue.backend.reset();
    queue.active.clear();
    queue.image.reset();
    queue.buffers.clear();
}
void advanceWindowCaptures(const void* target) {
    const auto* windows = captureWindows();
    if (!windows) return;
    const auto found = windows->find(target);
    if (found == windows->end()) return;
    auto& ctx = *found->second;
    auto& queue = ctx.windowCaptures;
    if (queue.pending.empty() && queue.active.empty()) return;
    if (ctx.hostWindow && (!ctx.hostWindow->isVisible() || ctx.hostWindow->isOccluded() ||
                           WindowRequestAccess::closeRequested(*ctx.hostWindow))) {
        failWindowCaptures(ctx, false);
        return;
    }
    try {
        if (!queue.active.empty()) {
            const auto status = queue.backend->poll();
            if (status == WindowCaptureBackend::PollState::Pending) return;
            for (auto& request : queue.active) {
                // A hidden/reloaded window can already have failed this request.
                if (!request->done) {
                    finishWindowCapture(*request, status == WindowCaptureBackend::PollState::Complete ? queue.image : nullptr);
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
        if (!queue.backend) queue.backend = makeWindowCaptureBackend();
        if (!queue.backend) { cancelWindowCaptures(ctx); return; }
        auto image = std::make_shared<WindowCaptureBuffer>();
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
        if (!queue.backend->start(fullSize ? 0 : width, image, leases)) cancelWindowCaptures(ctx);
    } catch (...) {
        cancelWindowCaptures(ctx);
    }
}
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__) || (defined(__APPLE__) && TARGET_OS_IPHONE) || (!defined(__linux__) && !defined(_WIN32) && !defined(__APPLE__))
namespace {
// Keep the synchronous mobile fallback; native encoding still uses the Writer.
class SynchronousWindowCapture final : public WindowCaptureBackend {
public:
    bool start(int, const std::shared_ptr<WindowCaptureBuffer>& image, const std::shared_ptr<void>&) override {
        const bool ok = captureWindow(*image->pixels);
        if (ok) std::call_once(image->prepared, [] {}); // already normalized by the native synchronous path
        return ok;
    }
    PollState poll() override { return PollState::Complete; }
};
}
std::shared_ptr<WindowCaptureBackend> makeWindowCaptureBackend() { return std::make_shared<SynchronousWindowCapture>(); }
#endif
}
