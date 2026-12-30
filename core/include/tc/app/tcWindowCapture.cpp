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
WindowCaptureRegion clipWindowCaptureCrop(const std::array<double, 4>& crop, int width, int height, double dpiScale) {
    if (width <= 0 || height <= 0 || !std::isfinite(dpiScale) || dpiScale <= 0) return {};
    for (double value : crop) if (!std::isfinite(value)) return {};
    if (crop[2] <= 0 || crop[3] <= 0) return {};
    // Clamp in points first: even finite coordinates can overflow on addition
    // or multiplication. Infinities at an edge saturate before any int cast.
    const double x0 = std::clamp(crop[0], 0.0, width / dpiScale) * dpiScale;
    const double y0 = std::clamp(crop[1], 0.0, height / dpiScale) * dpiScale;
    const double x1 = std::clamp(crop[0] + crop[2], 0.0, width / dpiScale) * dpiScale;
    const double y1 = std::clamp(crop[1] + crop[3], 0.0, height / dpiScale) * dpiScale;
    if (x1 <= x0 || y1 <= y0) return {};
    const int x = int(std::clamp(std::floor(x0), 0.0, double(width)));
    const int y = int(std::clamp(std::floor(y0), 0.0, double(height)));
    return {x, y, int(std::clamp(std::ceil(x1), 0.0, double(width))) - x,
                  int(std::clamp(std::ceil(y1), 0.0, double(height))) - y};
}
void cropWindowCapture(WindowCaptureBuffer& source, const std::vector<WindowCaptureCrop>& crops) {
    if (crops.empty()) return;
    prepareWindowCapture(source);
    for (const auto& crop : crops) {
        const auto& r = crop.region;
        // A drawable can change size between published window metadata and
        // native readback (for example during a mobile rotation).
        if (r.x < 0 || r.y < 0 || r.width <= 0 || r.height <= 0 ||
            r.x > source.pixels->getWidth() || r.width > source.pixels->getWidth()-r.x ||
            r.y > source.pixels->getHeight() || r.height > source.pixels->getHeight()-r.y)
            throw std::runtime_error("screenshot crop no longer fits the framebuffer");
        allocateWindowCapture(*crop.image, r.width, r.height);
        for (int y = 0; y < r.height; ++y)
            std::memcpy(crop.image->pixels->getData() + size_t(y)*r.width*4,
                source.pixels->getData() + (size_t(r.y+y)*source.pixels->getWidth()+r.x)*4, size_t(r.width)*4);
        std::call_once(crop.image->prepared, [] {});
    }
}
void finishWindowCapture(WindowCaptureRequest& request, std::shared_ptr<WindowCaptureBuffer> image) {
    if (request.done) return;
    request.image = std::move(image);
    request.done = true;
    auto callback = std::move(request.completed);
    if (callback) callback(request.image);
}
bool windowCaptureMinimized(const WindowContext& ctx) {
    if (!ctx.hostWindow) return false;
    const auto& binding = WindowRequestAccess::binding(*ctx.hostWindow);
    return binding.bound && binding.metadata.trust_hidden_signals && binding.metadata.iconified;
}
void failWindowCaptures(WindowContext& ctx, bool includeWaiting) noexcept {
    failWindowCaptures(ctx, includeWaiting, windowCaptureMinimized(ctx));
}
void failWindowCaptures(WindowContext& ctx, bool includeWaiting, bool minimized) noexcept {
    auto& queue = ctx.windowCaptures;
    TeardownSteps steps;
    includeWaiting |= ctx.hostWindow && WindowRequestAccess::closeRequested(*ctx.hostWindow);
    // Keep both queued and active transfers intact until restore. Native
    // staging buffers/results survive without polling; close must still win.
    if (!includeWaiting && minimized) return;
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
    queue.crops.clear();
    queue.buffers.clear();
    queue.cropBuffers.clear();
}
bool windowCaptureNeedsFrame(const WindowContext& ctx) {
    // Scheduled draws service pending captures at their normal rate. Only an
    // event-driven window needs a capture to request its own frame.
    if (ctx.loop.drawTargetFps != EVENT_DRIVEN) return false;
#ifdef __EMSCRIPTEN__
    return !ctx.asyncScreenshots.pending.empty();
#else
    return !ctx.windowCaptures.pending.empty();
#endif
}
void advanceWindowCaptures(const void* target, bool frameAvailable) {
    const auto* windows = captureWindows();
    if (!windows) return;
    const auto found = windows->find(target);
    if (found == windows->end()) return;
    auto& ctx = *found->second;
    auto& queue = ctx.windowCaptures;
    if (queue.pending.empty() && queue.active.empty()) return;
    if (windowCaptureMinimized(ctx) && !WindowRequestAccess::closeRequested(*ctx.hostWindow)) return;
    if (ctx.hostWindow && (!ctx.hostWindow->isVisible() || ctx.hostWindow->isOccluded() ||
                           WindowRequestAccess::closeRequested(*ctx.hostWindow))) {
        failWindowCaptures(ctx, false);
        frameAvailable = false;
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
            queue.crops.clear();
        }
        // Polling only consumes the previous transfer. A skipped/gated tick
        // must leave new requests queued for a finished drawable.
        if (!frameAvailable) return;
        int width = 0;
        bool fullSize = false;
        const auto dimensions = captureWindowSize(ctx);
        auto makeImage = [](std::vector<std::shared_ptr<Pixels>>& buffers) {
            auto image = std::make_shared<WindowCaptureBuffer>();
            for (auto& buffer : buffers) if (buffer.use_count() == 1) { image->pixels = buffer; break; }
            if (!image->pixels) {
                image->pixels = std::make_shared<Pixels>();
                buffers.push_back(image->pixels);
            }
            return image;
        };
        for (auto& weak : queue.pending) if (auto request = weak.lock()) {
            if (request->done) continue;
            request->sourceWidth = int(dimensions.first);
            request->sourceHeight = int(dimensions.second);
            if (request->crop) {
                request->dpiScale = ctx.dpiScale;
                const auto region = clipWindowCaptureCrop(*request->crop, request->sourceWidth, request->sourceHeight, ctx.dpiScale);
                if (!region.width || !region.height) {
                    request->cropEmpty = true;
                    finishWindowCapture(*request);
                    continue;
                }
                auto foundCrop = std::find_if(queue.crops.begin(), queue.crops.end(), [&](const auto& crop) { return crop.region == region; });
                if (foundCrop == queue.crops.end()) {
                    queue.crops.push_back({region, makeImage(queue.cropBuffers)});
                    foundCrop = std::prev(queue.crops.end());
                }
                request->cropped = *foundCrop;
            }
            fullSize |= request->width == 0;
            width = (std::max)(width, request->width);
            queue.active.push_back(std::move(request));
        }
        queue.pending.clear();
        if (queue.active.empty()) return;
        if (!queue.backend) queue.backend = makeWindowCaptureBackend();
        if (!queue.backend) { cancelWindowCaptures(ctx); return; }
        auto image = makeImage(queue.buffers);
        // Workers own their buffer until encoding finishes. Reuse only a free
        // buffer; concurrent HTTP encodes must never observe a later capture.
        queue.image = image;
        // Native completion keeps admission even if the deferral times out.
        auto leases = std::make_shared<std::vector<std::shared_ptr<void>>>();
        for (auto& request : queue.active) leases->push_back(request->admission);
        if (!queue.backend->start(fullSize ? 0 : width, image, queue.crops, leases)) cancelWindowCaptures(ctx);
    } catch (...) {
        cancelWindowCaptures(ctx);
    }
}
#if defined(__ANDROID__) || defined(__EMSCRIPTEN__) || (defined(__APPLE__) && TARGET_OS_IPHONE) || (!defined(__linux__) && !defined(_WIN32) && !defined(__APPLE__))
namespace {
// Keep the synchronous mobile fallback; native encoding still uses the Writer.
class SynchronousWindowCapture final : public WindowCaptureBackend {
public:
    bool start(int, const std::shared_ptr<WindowCaptureBuffer>& image,
               const std::vector<WindowCaptureCrop>& crops, const std::shared_ptr<void>&) override {
        const bool ok = captureWindow(*image->pixels);
        if (ok) std::call_once(image->prepared, [] {}); // already normalized by the native synchronous path
        if (ok) cropWindowCapture(*image, crops);
        return ok;
    }
    PollState poll() override { return PollState::Complete; }
};
}
std::shared_ptr<WindowCaptureBackend> makeWindowCaptureBackend() { return std::make_shared<SynchronousWindowCapture>(); }
#endif
}
