// =============================================================================
// tcVideoPlayer Web implementation
// Video playback using HTML5 video element + Canvas API
// =============================================================================

#ifdef __EMSCRIPTEN__

#include <emscripten.h>
#include "TrussC.h"
#include <cstdlib>
#include <cstdint>

namespace trussc {

// ---------------------------------------------------------------------------
// VideoPlayer Web implementation
// ---------------------------------------------------------------------------

// The URL is data, never JavaScript source; the script size is constant.
EM_JS(int, tcVideoBeginLoad, (uintptr_t id, const char* pathPtr, size_t pathLength), {
    if (!Module.tcVideoPlayers) Module.tcVideoPlayers = new Map();
    const state = {};
    Module.tcVideoPlayers.set(id, state);
    // Initialize state
    state.error = null;
    state.ready = false;
    state.playing = false;
    state.frameNew = false;
    state.finished = false;
    state.width = 0;
    state.height = 0;
    state.duration = 0;
    state.staging_bytes = 0;
    state.staging_peak = 0;

    // Create video element
    var video = document.createElement('video');
    video.setAttribute("playsinline", "true");
    video.crossOrigin = 'anonymous';
    // preload the first frame so update() can upload it BEFORE play()
    // (the web equivalent of the auto-poster: no black flash)
    video.preload = 'auto';
    video.style.display = 'none';
    document.body.appendChild(video);
    state.video = video;

    // Resolve path (data/xxx.mp4 -> xxx.mp4 or absolute URL)
    var videoPath = UTF8ToString(pathPtr, pathLength);
    if (videoPath.startsWith('data/')) {
        videoPath = videoPath.substring(5);
    }

    // Lookup failure alone means this is a URL. Once a file is
    // found, staging failures must remain structured load failures.
    var node = null;
    try { node = FS.lookupPath(videoPath).node; } catch (e) {}
    if (node) {
        try {
            var blob;
            if (node.contents instanceof Blob) {
                // WORKERFS already has a Blob: reuse it with no copy.
                blob = node.contents;
            } else if (node.contents && node.contents.subarray) {
                // MEMFS is app-packaged/app-written data. Blob snapshots
                // this view: one file-sized staging copy (formerly two).
                var view = node.contents.subarray(0, node.usedBytes);
                blob = new Blob([view], { type: 'video/mp4' });
            } else {
                var capacity = 67108864;
                var needed = FS.stat(videoPath).size;
                function rejectStaging(bytes) {
                    state.error = {message: 'Video file staging exceeds 64 MiB',
                        code: -863, store: 'staging', needed: bytes, capacity: capacity};
                }
                // Bound (security): other-filesystem input is at most 64 MiB, with chunks plus Blob charged as staging copies. Overflow rejects the whole load and is counted.
                if (needed > capacity) { rejectStaging(needed); return 1; }
                var chunks = [], total = 0, retained = 0;
                var stream = FS.open(videoPath, 'r');
                try {
                    var eof = false;
                    while (!eof) {
                        if (total === capacity) {
                            // Probe one byte using admitted storage. On overflow
                            // it is discarded with the rest of the whole load.
                            if (FS.read(stream, chunks[0], 0, 1) > 0) {
                                needed = total + 1;
                                // The opened handle supplies diagnostics only; its size never sizes a read.
                                try { needed = Math.max(needed, FS.fstat(stream.fd).size); } catch (e) {}
                                rejectStaging(needed); return 1;
                            }
                            break;
                        }
                        var chunk = new Uint8Array(Math.min(1048576, capacity - total));
                        var filled = 0;
                        while (filled < chunk.length) {
                            var count = FS.read(stream, chunk, filled, chunk.length - filled);
                            if (count === 0) { eof = true; break; }
                            filled += count;
                            total += count;
                        }
                        if (filled) {
                            chunks.push(chunk.subarray(0, filled));
                            retained += chunk.byteLength;
                        }
                        state.staging_peak = Math.max(
                            state.staging_peak, retained + (filled ? 0 : chunk.byteLength));
                        chunk = null;
                    }
                } finally { FS.close(stream); }
                // At most 64 MiB of chunk capacity plus 64 MiB of Blob.
                // No Blob or URL is published until the complete read passes.
                state.staging_peak = Math.max(
                    state.staging_peak, retained + total);
                blob = new Blob(chunks, { type: 'video/mp4' });
                chunks = null;
                state.staging_bytes = total;
            }
            videoPath = URL.createObjectURL(blob);
            state.object_url = videoPath;
        } catch (e) {
            state.error = {message: 'Video file staging failed: ' + String(e), code: -864};
            return 1;
        }
    }

    video.src = videoPath;

    video.onloadedmetadata = function() {
        if (Module.tcVideoPlayers.get(id) !== state) return;
        var w = video.videoWidth, h = video.videoHeight;
        if (w <= 0 || h <= 0) {
            state.error = {message: 'Invalid video frame dimensions', code: -863};
            video.pause(); return;
        }
        state.width = video.videoWidth;
        state.height = video.videoHeight;
        state.duration = video.duration;
        state.ready = true;

        // Create canvas
        var canvas = document.createElement('canvas');
        canvas.width = video.videoWidth;
        canvas.height = video.videoHeight;
        state.canvas = canvas;
        state.ctx = canvas.getContext('2d', { willReadFrequently: true });

        console.log('[VideoPlayer] Web: loaded (' + video.videoWidth + 'x' + video.videoHeight + ', ' + video.duration.toFixed(2) + 's)');
    };

    video.onended = function() {
        if (Module.tcVideoPlayers.get(id) !== state) return;
        state.finished = true;
        if (video.loop) {
            state.finished = false;
        }
    };

    video.onerror = function(e) {
        if (Module.tcVideoPlayers.get(id) !== state) return;
        state.error = {
            message: video.error && video.error.message || 'Video playback failed',
            code: video.error ? video.error.code : 0
        };
        video.pause();
        state.playing = false;
    };

    // Start loading
    video.load();

    return 1;
});

EM_JS(double, tcVideoStagingBytes, (uintptr_t id), { const state = Module.tcVideoPlayers.get(id); return state.staging_bytes || 0; });
EM_JS(double, tcVideoStagingPeak, (uintptr_t id), { const state = Module.tcVideoPlayers.get(id); return state.staging_peak || 0; });
EM_JS(double, tcVideoErrorNeeded, (uintptr_t id), { const state = Module.tcVideoPlayers.get(id); return state.error.needed || 0; });
EM_JS(double, tcVideoErrorCapacity, (uintptr_t id), { const state = Module.tcVideoPlayers.get(id); return state.error.capacity || 0; });
EM_JS(int, tcVideoErrorIsStaging, (uintptr_t id), { const state = Module.tcVideoPlayers.get(id); return state.error.store === 'staging'; });

static void reportWebVideoStorageError(internal::VideoDecodeStatus& status, uintptr_t id) {
    status.reject(uint64_t(tcVideoErrorNeeded(id)), uint64_t(tcVideoErrorCapacity(id)),
        tcVideoErrorIsStaging(id) ? "Video file staging" : "Video decode storage");
    status.warn();
}

bool VideoPlayer::loadPlatform(const fs::path& path) {
    webLoadResult_ = LoadResult::success();
    // HTMLVideoElement exposes already oriented pictures, but no stream matrix.
    rotationDeg_ = 0; // stream rotation is unavailable in HTMLVideoElement

    decodeStatus_ = std::make_shared<internal::VideoDecodeStatus>();
    const double deadline = emscripten_get_now() + internal::webLoadTimeoutMSecs;
    std::string pathStr = internal::pathToUtf8(path);
    // Identities are never reused: callbacks from a closed load cannot target a new one.
    static uint64_t nextId = 1;
    if (nextId > UINT32_MAX) {
        logError("VideoPlayer") << "Web player identities exhausted";
        return false;
    }
    platformHandle_ = reinterpret_cast<void*>(static_cast<uintptr_t>(nextId++));
    int result = tcVideoBeginLoad(reinterpret_cast<uintptr_t>(platformHandle_), pathStr.c_str(), pathStr.size());
    if (result <= 0) {
        logError("VideoPlayer") << "failed to load '" << pathStr << "' [Web]";
        return false;
    }

    // A successful synchronous load has a decoded first frame, including in setup().
    while (!EM_ASM_INT({
        const state = Module.tcVideoPlayers.get($0);
        return !!state.error || (state.ready && state.video.readyState >= 2);
    }, reinterpret_cast<uintptr_t>(platformHandle_))) {
        if (emscripten_get_now() >= deadline) {
            closePlatform();
            webLoadResult_ = internal::reportWebLoadTimeout(path, "VideoPlayer");
            return false;
        }
        emscripten_sleep(10);
    }
    if (EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        return !!state.error;
    }, reinterpret_cast<uintptr_t>(platformHandle_))) {
        if (EM_ASM_INT({
            const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
            if (!state) return 0;
            return state.error.code == -863;
        }, reinterpret_cast<uintptr_t>(platformHandle_))) {
            reportWebVideoStorageError(*decodeStatus_, reinterpret_cast<uintptr_t>(platformHandle_));
        }
        char* messagePtr = reinterpret_cast<char*>(EM_ASM_PTR({
            const state = Module.tcVideoPlayers.get($0);
            return stringToNewUTF8(state.error.message);
        }, reinterpret_cast<uintptr_t>(platformHandle_)));
        const std::string message = messagePtr;
        std::free(messagePtr);
        webLoadResult_ = LoadResult::fail(LoadError::DecodeFailed, message);
        logError("VideoPlayer") << "failed to decode '" << pathStr << "' [Web]: " << message;
        closePlatform();
        return false;
    }
    width_ = EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        return state.width;
    }, reinterpret_cast<uintptr_t>(platformHandle_));
    height_ = EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        return state.height;
    }, reinterpret_cast<uintptr_t>(platformHandle_));
    size_t bytes = 0;
    if (!internal::VideoDecodeLimits::rgba(width_, height_, bytes)) {
        decodeStatus_->reject(bytes, 0);
        decodeStatus_->warn();
        closePlatform();
        return false;
    }

    // Allocate pixel buffer
    try { pixels_.allocate(width_, height_, 4); }
    catch (const std::bad_alloc&) { pixels_.clear(); }
    if (!pixels_.isAllocated()) { closePlatform(); return false; }

    updatePlatform();
    logNotice("VideoPlayer") << "loaded '" << pathStr << "' [Web]";
    return true;
}

void VideoPlayer::closePlatform() {
    EM_ASM({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return;
        Module.tcVideoPlayers.delete($0);
        state.ready = false;
        state.playing = false;

        if (state.video) {
            var video = state.video;
            state.video = null;
            video.onloadedmetadata = video.onended = video.onerror = null;
            video.pause();
            video.removeAttribute('src');
            video.load(); // Abort any pending network request.
            video.remove();
        }
        if (state.object_url) {
            URL.revokeObjectURL(state.object_url);
            state.object_url = null;
        }
        state.canvas = null;
        state.ctx = null;

        console.log('[VideoPlayer] Web: closed');
    }, reinterpret_cast<uintptr_t>(platformHandle_));

    platformHandle_ = nullptr;
    logVerbose("VideoPlayer") << "closed [Web]";
}

void VideoPlayer::playPlatform() {
    EM_ASM({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return;
        if (state.video && state.ready) {
            state.video.play();
            state.playing = true;
            state.finished = false;
        }
    }, reinterpret_cast<uintptr_t>(platformHandle_));
}

void VideoPlayer::stopPlatform() {
    EM_ASM({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return;
        if (state.video) {
            state.video.pause();
            state.video.currentTime = 0;
            state.playing = false;
            state.finished = false;
        }
    }, reinterpret_cast<uintptr_t>(platformHandle_));
}

void VideoPlayer::setPausedPlatform(bool paused) {
    if (paused) {
        EM_ASM({
            const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
            if (!state) return;
            if (state.video) state.video.pause();
        }, reinterpret_cast<uintptr_t>(platformHandle_));
    } else {
        EM_ASM({
            const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
            if (!state) return;
            if (state.video) state.video.play();
        }, reinterpret_cast<uintptr_t>(platformHandle_));
    }
}

void VideoPlayer::updatePlatform() {
    if (EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        return !!state.error;
    }, reinterpret_cast<uintptr_t>(platformHandle_))) {
        char* messagePtr = reinterpret_cast<char*>(EM_ASM_PTR({
            const state = Module.tcVideoPlayers.get($0);
            return stringToNewUTF8(state.error.message);
        }, reinterpret_cast<uintptr_t>(platformHandle_)));
        const std::string message = messagePtr;
        std::free(messagePtr);
        int code = EM_ASM_INT({
            const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
            if (!state) return 0;
            return state.error.code;
        }, reinterpret_cast<uintptr_t>(platformHandle_));
        if (code == -863 && decodeStatus_) {
            reportWebVideoStorageError(*decodeStatus_, reinterpret_cast<uintptr_t>(platformHandle_));
        }
        EM_ASM({
            const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
            if (!state) return;
            state.error = null;
        }, reinterpret_cast<uintptr_t>(platformHandle_));
        reportPlaybackError(message, code);
        return;
    }
    // Update size if changed
    int newWidth = EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        return (state.video ? state.video.videoWidth : 0);
    }, reinterpret_cast<uintptr_t>(platformHandle_));
    int newHeight = EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        return (state.video ? state.video.videoHeight : 0);
    }, reinterpret_cast<uintptr_t>(platformHandle_));

    size_t bytes = 0;
    if (newWidth > 0 && newHeight > 0 && !internal::VideoDecodeLimits::rgba(newWidth, newHeight, bytes)) {
        decodeStatus_->reject(bytes, 0);
        decodeStatus_->warn();
        reportPlaybackError("Invalid video frame dimensions", -863);
        return;
    }
    if (newWidth > 0 && newHeight > 0 && (newWidth != width_ || newHeight != height_)) {
        auto sizeResult = internal::checkImageSize(newWidth, newHeight);
        if (!sizeResult) {
            reportPlaybackError(sizeResult.message, -863);
            return;
        }
        // Release the old canvas and texture before allocating the new size.
        EM_ASM({
            const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
            if (!state) return;
            if (state.canvas) { state.canvas.width = 0; state.canvas.height = 0; }
        }, reinterpret_cast<uintptr_t>(platformHandle_));
        texture_.clear();
        width_ = newWidth;
        height_ = newHeight;
        pixels_.clear();

        texture_.allocate(width_, height_, 4, TextureUsage::Stream);
        if (!texture_.isAllocated()) {
            reportPlaybackError("Video texture allocation failed", -863);
            return;
        }

        // Size the CPU mirror only after the replacement texture is available.
        try { pixels_.allocate(width_, height_, 4); }
        catch (const std::bad_alloc&) { pixels_.clear(); }
        if (!pixels_.isAllocated()) { reportPlaybackError("Video frame allocation failed", -863); return; }

        logVerbose("VideoPlayer") << "resized to " << width_ << "x" << height_ << " [Web]";
    }

    if (!pixels_.isAllocated() || width_ <= 0 || height_ <= 0) return;

    // Get pixel data from JavaScript
    EM_ASM_INT({
        const state = Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        var video = state.video;
        if (!video || !state.ready) {
            return 0;
        }

        var canvas = state.canvas;
        var ctx = state.ctx;
        if (!canvas || !ctx) return 0;

        // readyState >= 2 (HAVE_CURRENT_DATA) means frame is available
        if (video.readyState < 2) return 0;

        var w = video.videoWidth;
        var h = video.videoHeight;
        if (w <= 0 || h <= 0) {
            state.error = ({message: 'Invalid video frame dimensions', code: -863});
            video.pause(); return 0;
        }
        if (w != $1 || h != $2) return 0;
        if (canvas.width != w || canvas.height != h) {
            canvas.width = w; canvas.height = h;
        }

        // Draw video to canvas
        ctx.drawImage(video, 0, 0, w, h);

        // Get pixel data
        var imageData = ctx.getImageData(0, 0, w, h);
        var data = imageData.data;
        if (data.length != w * h * 4) {
            state.error = ({message: 'Invalid video frame layout', code: -863});
            video.pause(); return 0;
        }

        // Copy to WASM memory (RGBA)
        var outBuffer = $3;
        HEAPU8.set(data, outBuffer);

        state.frameNew = true;
        return 1;
    }, reinterpret_cast<uintptr_t>(platformHandle_), width_, height_, pixels_.getData());
}

bool VideoPlayer::hasNewFramePlatform() const {
    int result = EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        if (state.frameNew) {
            state.frameNew = false;
            return 1;
        }
        return 0;
    }, reinterpret_cast<uintptr_t>(platformHandle_));
    return result != 0;
}

bool VideoPlayer::isFinishedPlatform() const {
    int result = EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        return (state.finished ? 1 : 0);
    }, reinterpret_cast<uintptr_t>(platformHandle_));
    return result != 0;
}

float VideoPlayer::getPosPlatform() const {
    // emscripten_run_script_double doesn't exist, multiply by 1000 and get as int
    int pos1000 = EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        var video = state.video;
        if (!video || !state.ready || video.duration <= 0) return 0;
        return Math.floor((video.currentTime / video.duration) * 1000);
    }, reinterpret_cast<uintptr_t>(platformHandle_));
    return pos1000 / 1000.0f;
}

void VideoPlayer::setPosPlatform(float pct) {
    EM_ASM({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (state && state.ready && state.video.duration > 0)
            state.video.currentTime = $1 * state.video.duration;
    }, reinterpret_cast<uintptr_t>(platformHandle_), pct);
}

float VideoPlayer::getDurationPlatform() const {
    // Multiply by 1000 and get as int
    int dur1000 = EM_ASM_INT({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (!state) return 0;
        return (Math.floor((state.duration || 0) * 1000));
    }, reinterpret_cast<uintptr_t>(platformHandle_));
    return dur1000 / 1000.0f;
}

void VideoPlayer::setVolumePlatform(float vol) {
    EM_ASM({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (state) state.video.volume = $1;
    }, reinterpret_cast<uintptr_t>(platformHandle_), vol);
}

void VideoPlayer::setSpeedPlatform(float speed) {
    EM_ASM({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (state) state.video.playbackRate = $1;
    }, reinterpret_cast<uintptr_t>(platformHandle_), speed);
}

void VideoPlayer::setLoopPlatform(bool loop) {
    EM_ASM({
        const state = Module.tcVideoPlayers && Module.tcVideoPlayers.get($0);
        if (state) state.video.loop = !!$1;
    }, reinterpret_cast<uintptr_t>(platformHandle_), loop);
}

// HTMLVideoElement does not provide a reliable file frame rate.
// The shared API guard warns once; time-based seeking remains available.
float VideoPlayer::getFrameRatePlatform() const { return 0.0f; }
int VideoPlayer::getCurrentFramePlatform() const { return 0; }
int VideoPlayer::getTotalFramesPlatform() const { return 0; }
void VideoPlayer::setFramePlatform(int) {}
void VideoPlayer::nextFramePlatform() {}
void VideoPlayer::previousFramePlatform() {}

// ---------------------------------------------------------------------------
// Audio-related stubs (not yet implemented for Web)
// ---------------------------------------------------------------------------

bool VideoPlayer::hasAudioPlatform() const {
    // Could check video.audioTracks but not widely supported
    return false;
}

uint32_t VideoPlayer::getAudioCodecPlatform() const {
    logWarning("VideoPlayer") << "getAudioCodec() is not supported on Web platform";
    return 0;
}

std::vector<uint8_t> VideoPlayer::extractAudioDataPlatform() const {
    logWarning("VideoPlayer") << "extractAudioData() is not supported on Web platform";
    return {};
}

int VideoPlayer::getAudioSampleRatePlatform() const {
    logWarning("VideoPlayer") << "getAudioSampleRate() is not supported on Web platform";
    return 0;
}

int VideoPlayer::getAudioChannelsPlatform() const {
    logWarning("VideoPlayer") << "getAudioChannels() is not supported on Web platform";
    return 0;
}

// Hardware acceleration info
// HTML5 <video> delegates decoding to the browser, which uses the GPU
// for mainstream codecs whenever available. We report "browser" to
// indicate that the decode path is out of TrussC's direct control.
bool VideoPlayer::isUsingHwAccelPlatform() const {
    return platformHandle_ != nullptr;
}

std::string VideoPlayer::getHwAccelNamePlatform() const {
    return platformHandle_ ? "browser" : "none";
}

// =============================================================================
// Frame extraction - unsupported on web (browsers have no synchronous media
// decode). The auto-poster path is covered natively instead: the <video>
// element preloads its first frame and update() uploads it before play().
// =============================================================================

bool VideoPlayer::extractFramePlatform(const fs::path&, Pixels&, float, float*, std::shared_ptr<internal::VideoDecodeStatus>) {
    return false;
}

bool VideoPlayer::extractKeyFramePlatform(const fs::path&, Pixels&, float, float*, std::shared_ptr<internal::VideoDecodeStatus>) {
    return false;
}

} // namespace trussc

#endif // __EMSCRIPTEN__
