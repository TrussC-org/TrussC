// =============================================================================
// tcVideoPlayer_linux.cpp - Linux VideoPlayer implementation using FFmpeg
// =============================================================================
// Uses libavcodec/libavformat for video decoding.
// Frames are converted to RGBA and uploaded to sokol_gfx texture.
// =============================================================================

#ifdef __linux__

#include "TrussC.h"
#include "tc/utils/tcThreadName.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/imgutils.h>
#include <libavutil/time.h>
#include <libavutil/opt.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
}

#include "tcVideoDecodeFFmpeg.h"
#include "tcVideoNV12Copy.h"
#include "tc/sound/internal/tcFFmpegAudioLength.h"

#include <thread>
#include <atomic>
#include <queue>
#include <condition_variable>

using namespace trussc;

// =============================================================================
// HW backend detection
// =============================================================================
// Runtime lookup (no compile-time ifdefs) — returns AV_HWDEVICE_TYPE_NONE
// if no listed backend is available on this system.
static AVHWDeviceType tryCreateHwDevice(AVBufferRef** outCtx) {
    static const char* kOrder[] = {
        "cuda",     // NVIDIA NVDEC (Kepler / Maxwell gen2+)
        "vaapi",    // Intel / AMD
        "vdpau",    // Older NVIDIA (X11 only, pre-NVDEC)
        "v4l2m2m",  // RPi / ARM SoCs (hardware codec)
        "drm",      // RPi 5 DRM/KMS path
        nullptr,
    };
    for (int i = 0; kOrder[i] != nullptr; ++i) {
        AVHWDeviceType type = av_hwdevice_find_type_by_name(kOrder[i]);
        if (type == AV_HWDEVICE_TYPE_NONE) continue;
        if (av_hwdevice_ctx_create(outCtx, type, nullptr, nullptr, 0) >= 0) {
            return type;
        }
    }
    return AV_HWDEVICE_TYPE_NONE;
}

namespace trussc::internal {
    double videoPauseClockDriftForTests(VideoPlayer& player, double pausedSeconds);
    double videoPausedSeekClockDriftForTests(VideoPlayer& player, int frame);
}

// =============================================================================
// TCVideoPlayerImpl - Linux implementation using FFmpeg
// =============================================================================
class TCVideoPlayerImpl {
public:
    TCVideoPlayerImpl() = default;
    ~TCVideoPlayerImpl() { close(); }

    bool load(const std::string& path, VideoPlayer* player);
    void close();
    void play();
    void stop();
    void setPaused(bool paused);
    void update(VideoPlayer* player);

    bool hasNewFrame() const { return hasNewFrame_; }
    bool isFinished() const { return isFinished_ && !isLoop_ && !isPlaying_; }

    float getPos() const;
    void setPos(float pct);
    float getDuration() const;

    void setVolume(float vol);
    void setSpeed(float speed);
    void setLoop(bool loop);

    float getFrameRate() const { return static_cast<float>(frameRate_); }
    int getCurrentFrame() const;
    int getTotalFrames() const;
    void setFrame(int frame);
    void nextFrame();
    void previousFrame();

    internal::VideoRotation rotation_;
    int encodedWidth_ = 0, encodedHeight_ = 0;
    std::vector<uint8_t> rotationBuffer_;

    int getWidth() const { return width_; }
    int getHeight() const { return height_; }

    bool hasAudio() const { return hasAudio_; }
    uint32_t getAudioCodec() const { return audioCodec_; }
    int getAudioSampleRate() const { return audioSampleRate_; }
    int getAudioChannels() const { return audioChannels_; }
    std::vector<uint8_t> extractAudioData() const;

    bool        isUsingHwAccel() const { return hwType_ != AV_HWDEVICE_TYPE_NONE && !decodedInSoftware_; }
    std::string getHwAccelName() const {
        if (!isUsingHwAccel()) return "software";
        const char* n = av_hwdevice_get_type_name(hwType_);
        return n ? n : "unknown";
    }

    int decodeThreads() const { return codecCtx_ ? codecCtx_->thread_count : 0; }

    Sound audioSound_;
    std::shared_ptr<SoundBuffer> audioBuffer_;

private:
    bool loadAudioForPlayback();
    std::shared_ptr<internal::VideoDecodeStatus> status_ = std::make_shared<internal::VideoDecodeStatus>();
public:
    std::shared_ptr<internal::VideoDecodeStatus> status() const { return status_; }
private:
    friend class trussc::internal::VideoPlayerPlatformAccess;
    friend double trussc::internal::videoPauseClockDriftForTests(VideoPlayer&, double);
    friend double trussc::internal::videoPausedSeekClockDriftForTests(VideoPlayer&, int);
    double preparePlayback();
    void decodeThread();
    void decodeStep(double clock, float threshold);
    void presentDueFrames(VideoPlayer* player, double targetPts);
    bool seekDecoder(int64_t timestamp);
    bool decodeNextFrame(double discardBefore = -1.0);
    internal::VideoErrorQueue playbackErrors_;
    // Both decode paths share a per-player status. Only the decoder accesses
    // these counters; include the current skip in each report, then reset.
    OnceGate invalidDataWarningGate_{5.0};
    uint64_t skippedInvalidPackets_ = 0;
    uint64_t skippedInvalidFrames_ = 0;
    void warnInvalidData(bool packet) {
        if (packet) ++skippedInvalidPackets_;
        else ++skippedInvalidFrames_;
        if (!invalidDataWarningGate_.isFirstTime()) return;
        logWarning("VideoPlayer")
            << (packet ? "avcodec_send_packet: skipping invalid packet" :
                         "avcodec_receive_frame: skipping invalid frame")
            << "; skipped " << skippedInvalidPackets_ << " invalid packets and "
            << skippedInvalidFrames_ << " invalid frames since the last report";
        skippedInvalidPackets_ = skippedInvalidFrames_ = 0;
    }
    void decodeError(const char* operation, int code) {
        char message[AV_ERROR_MAX_STRING_SIZE];
        av_strerror(code, message, sizeof(message));
        if (code == AVERROR(ENOMEM)) playbackErrors_.report("out of memory", code);
        else playbackErrors_.report(std::string(operation) + ": " + message, code);
    }
    void seekToTime(double seconds);
    void requestSeek(double seconds); // mutex_ held; also resets the decode clock anchor.
    bool probeHwOutputFormat();
    void confirmDecodedBackend(const AVFrame* frame);

    // FFmpeg context
    AVFormatContext* formatCtx_ = nullptr;
    AVCodecContext* codecCtx_ = nullptr;
    int decodeThreads_ = 0; // Snapshot at load; also used when reopening in software.
    SwsContext* swsCtx_ = nullptr;
    AVFrame* frame_ = nullptr;
    AVPacket* packet_ = nullptr;
    // Set when packet_ holds a referenced packet that avcodec_send_packet
    // returned EAGAIN on. The packet must be re-sent (not re-read) after the
    // decoder is drained, otherwise the stream would lose data.
    bool packetPending_ = false;
    AVBufferRef*   hwDeviceCtx_   = nullptr;
    AVHWDeviceType hwType_        = AV_HWDEVICE_TYPE_NONE;
    std::atomic<bool> decodedInSoftware_{false}; // Published to reporting queries.
    bool decodedBackendChecked_ = false; // Decoder only; reset for each load.
    AVPixelFormat  lastScalerFmt_ = AV_PIX_FMT_NONE;
    // Filled by probeHwOutputFormat() after opening the codec. For HW decode
    // this is the format the first transferred frame actually produced (e.g.
    // NV12 on most VAAPI/NVDEC paths, P010 for 10-bit, YUV420P for some
    // V4L2M2M). AV_PIX_FMT_NONE if no HW or probe failed.
    AVPixelFormat  probedFormat_  = AV_PIX_FMT_NONE;

    int videoStreamIndex_ = -1;
    int audioStreamIndex_ = -1;

    // Audio properties
    bool hasAudio_ = false;
    uint32_t audioCodec_ = 0;
    int audioSampleRate_ = 0;
    int audioChannels_ = 0;
    std::string filePath_;

    // Video properties
    int width_ = 0;
    int height_ = 0;
    double duration_ = 0.0;
    double frameRate_ = 0.0;
    AVRational timeBase_ = {1, 1};

    // Playback state
    std::atomic<bool> isLoaded_{false};
    std::atomic<bool> isPlaying_{false};
    std::atomic<bool> isPaused_{false};
    std::atomic<bool> hasNewFrame_{false};
    std::atomic<bool> isFinished_{false};
    std::atomic<bool> isLoop_{false};
    std::atomic<bool> shouldStop_{false};
    std::atomic<bool> seekRequested_{false};
    std::atomic<double> seekTarget_{0.0};

    float volume_ = 1.0f;
    float speed_ = 1.0f;
    double lastAudioPts_ = 0.0;

    // Threading
    std::thread decodeThread_;
    std::mutex mutex_;
    std::condition_variable cv_;

    // Frame queue
    struct FrameData {
        std::vector<uint8_t> pixels;    // RGBA, or NV12 Y-plane when isNV12
        std::vector<uint8_t> pixelsUV;  // NV12 UV-plane (empty when !isNV12)
        bool isNV12 = false;
        double pts;
    };
    std::queue<FrameData> frameQueue_;
    bool seekFrameReady_ = false; // Present one completed seek even while paused.
    // Bound (memory): at most four decoded frames are queued; decoding waits for the consumer when the count limit is reached.
    static constexpr size_t MAX_QUEUE_SIZE = 4;

    // Timing
    double currentPts_ = 0.0;
    std::atomic<uint64_t> seekCount_{0};
    double decodedPts_ = 0.0; // Decoder position, independent of the displayed frame.
    double clockPts_ = 0.0;
    double clockSampleTime_ = 0.0;
    float resyncThreshold_ = 0.5f;
    float clockRate_ = 1.0f;
    double playbackStartTime_ = 0.0;
    double pausedTime_ = 0.0;


public:
    bool nv12Mode_ = false;  // set by loadPlatform() when HW decode produces NV12
    // Runtime check: HW backend is active AND the first probed frame came
    // out as NV12 after hwframe_transfer. Different backends / codecs /
    // bit-depths can produce P010, YUV420P, etc. — those fall back to RGBA.
    bool isNV12Capable() const {
        return hwType_ != AV_HWDEVICE_TYPE_NONE
            && probedFormat_ == AV_PIX_FMT_NV12;
    }
};

// =============================================================================
// Implementation
// =============================================================================

bool TCVideoPlayerImpl::load(const std::string& path, VideoPlayer* player) {
    filePath_ = path;
    decodeThreads_ = player ? player->getDecodeThreads() : 0;

    // Open file
    if (!internal::openVideoInput(&formatCtx_, path.c_str(), *status_)) {
        logError("VideoPlayer") << "Failed to open file: " << path;
        return false;
    }

    // Find video stream
    for (unsigned int i = 0; i < formatCtx_->nb_streams; i++) {
        if (formatCtx_->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            videoStreamIndex_ = i;
            break;
        }
    }

    if (videoStreamIndex_ < 0) {
        logError("VideoPlayer") << "No video stream found";
        avformat_close_input(&formatCtx_);
        return false;
    }

    // Find audio stream
    for (unsigned int i = 0; i < formatCtx_->nb_streams; i++) {
        if (formatCtx_->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            audioStreamIndex_ = i;
            break;
        }
    }

    if (audioStreamIndex_ >= 0) {
        AVCodecParameters* audioPar = formatCtx_->streams[audioStreamIndex_]->codecpar;
        hasAudio_ = true;
        audioSampleRate_ = audioPar->sample_rate;
        audioChannels_ = audioPar->ch_layout.nb_channels;

        if (audioPar->codec_id == AV_CODEC_ID_AAC) {
            audioCodec_ = 0x61616320; // 'aac '
        } else if (audioPar->codec_id == AV_CODEC_ID_MP3) {
            audioCodec_ = 0x6D703320; // 'mp3 '
        } else {
            audioCodec_ = audioPar->codec_tag;
        }

        logNotice("VideoPlayer") << "Audio: " << audioChannels_ << "ch, " << audioSampleRate_ << "Hz";
    }

    AVStream* videoStream = formatCtx_->streams[videoStreamIndex_];
    AVCodecParameters* codecPar = videoStream->codecpar;

    size_t frameBytes = 0;
    if (!internal::VideoDecodeLimits::rgba(codecPar->width, codecPar->height, frameBytes)) {
        status_->reject(frameBytes, 0);
        status_->warn();
        return false;
    }
    // Find decoder
    const AVCodec* codec = avcodec_find_decoder(codecPar->codec_id);
    if (!codec) {
        logError("VideoPlayer") << "Codec not found";
        avformat_close_input(&formatCtx_);
        return false;
    }

    // Create codec context
    codecCtx_ = avcodec_alloc_context3(codec);
    if (!codecCtx_) {
        logError("VideoPlayer") << "Failed to allocate codec context";
        avformat_close_input(&formatCtx_);
        return false;
    }

    if (avcodec_parameters_to_context(codecCtx_, codecPar) < 0) {
        logError("VideoPlayer") << "Failed to copy codec parameters";
        avcodec_free_context(&codecCtx_);
        avformat_close_input(&formatCtx_);
        return false;
    }

    // Try hardware acceleration (CUDA / VAAPI / VDPAU / V4L2M2M / DRM).
    // User can opt out via VideoPlayer::setUseHwAccel(false). Falls back to SW.
    if (player && player->getUseHwAccel()) {
        hwType_ = tryCreateHwDevice(&hwDeviceCtx_);
        if (hwType_ != AV_HWDEVICE_TYPE_NONE) {
            codecCtx_->hw_device_ctx = av_buffer_ref(hwDeviceCtx_);
            logNotice("VideoPlayer") << "Using HW backend: " << av_hwdevice_get_type_name(hwType_);
        } else {
            logNotice("VideoPlayer") << "No HW backend available, using software decoding";
        }
    } else {
        logNotice("VideoPlayer") << "HW accel disabled by user, using software decoding";
    }


    internal::configureVideoCodec(codecCtx_, decodeThreads_);

    // Open codec (fallback to SW on HW open failure)
    if (avcodec_open2(codecCtx_, codec, nullptr) < 0) {
        if (hwType_ != AV_HWDEVICE_TYPE_NONE) {
            logWarning("VideoPlayer") << "HW codec open failed, falling back to SW";
        }
        if (hwType_ == AV_HWDEVICE_TYPE_NONE ||
            !internal::reopenVideoCodecSoftware(codecCtx_, hwDeviceCtx_, hwType_, codecPar, decodeThreads_)) {
            logError("VideoPlayer") << "Failed to open codec";
            avcodec_free_context(&codecCtx_);
            avformat_close_input(&formatCtx_);
            return false;
        }
    }

    rotation_ = internal::videoStreamRotation(videoStream);

    // Get video properties
    width_ = codecCtx_->width;
    height_ = codecCtx_->height;
    encodedWidth_ = width_;
    encodedHeight_ = height_;
    rotation_.size(width_, height_);
    size_t openedBytes = 0;
    if (!internal::VideoDecodeLimits::rgba(width_, height_, openedBytes)) {
        status_->reject(openedBytes, 0); return false;
    }
    timeBase_ = videoStream->time_base;

    // Unknown metadata must not retain a previous rate or guess 30 fps.
    frameRate_ = 0.0;
    // Calculate frame rate
    if (videoStream->avg_frame_rate.num > 0 && videoStream->avg_frame_rate.den > 0) {
        frameRate_ = av_q2d(videoStream->avg_frame_rate);
    } else if (videoStream->r_frame_rate.num > 0 && videoStream->r_frame_rate.den > 0) {
        frameRate_ = av_q2d(videoStream->r_frame_rate);
    }

    // Calculate duration
    if (formatCtx_->duration > 0) {
        duration_ = formatCtx_->duration / (double)AV_TIME_BASE;
    } else if (videoStream->duration > 0) {
        duration_ = videoStream->duration * av_q2d(timeBase_);
    }

    logNotice("VideoPlayer") << "Video: " << width_ << "x" << height_
                               << " @ " << frameRate_ << " fps, "
                               << duration_ << " sec";

    // Scaler/output storage is allocated only when a decoded frame is used.
    frame_ = av_frame_alloc();
    packet_ = av_packet_alloc();
    if (!frame_ || !packet_) { close(); return false; }

    // Select a usable decoder before exposing the loaded player or starting audio.
    if (!probeHwOutputFormat()) { close(); return false; }

    isLoaded_ = true;

    // Audio uses the shared stream worker unless the app opts into preloading.
    if (hasAudio_) {
        bool ready = false;
        try {
            ready = player->isAudioStreaming()
                ? (bool)internal::loadFFmpegAudioStream(utf8ToPath(filePath_), audioSound_)
                : loadAudioForPlayback();
        } catch (const std::bad_alloc&) {
            logWarning("VideoPlayer") << "Not enough memory to load audio; continuing video-only";
        }
        if (ready) {
            logNotice("VideoPlayer") << "Audio ready";
        } else {
            logWarning("VideoPlayer") << "Failed to decode audio";
        }
    }

    return true;
}

void TCVideoPlayerImpl::close() {
    // Change the wait predicate under its mutex so shutdown cannot lose a wakeup.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        shouldStop_ = true;
    }
    cv_.notify_all();

    if (decodeThread_.joinable()) {
        decodeThread_.join();
    }

    // Clear frame queue
    {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!frameQueue_.empty()) {
            frameQueue_.pop();
        }
    }

    // Free FFmpeg resources
    if (hwDeviceCtx_) {
        av_buffer_unref(&hwDeviceCtx_);
        hwDeviceCtx_ = nullptr;
    }
    hwType_        = AV_HWDEVICE_TYPE_NONE;
    decodedBackendChecked_ = false;
    decodedInSoftware_ = false;
    lastScalerFmt_ = AV_PIX_FMT_NONE;

    if (packet_) {
        av_packet_free(&packet_);
        packet_ = nullptr;
    }

    if (frame_) {
        av_frame_free(&frame_);
        frame_ = nullptr;
    }

    if (swsCtx_) {
        sws_freeContext(swsCtx_);
        swsCtx_ = nullptr;
    }

    if (codecCtx_) {
        avcodec_free_context(&codecCtx_);
        codecCtx_ = nullptr;
    }

    if (formatCtx_) {
        avformat_close_input(&formatCtx_);
        formatCtx_ = nullptr;
    }

    isLoaded_ = false;
    isPlaying_ = false;
    isPaused_ = false;
    hasNewFrame_ = false;
    isFinished_ = false;
    width_ = 0;
    height_ = 0;
    audioSound_.stop();
    audioSound_ = Sound{};
    audioBuffer_.reset();
    hasAudio_ = false;
    audioStreamIndex_ = -1;
    audioCodec_ = 0;
    audioSampleRate_ = 0;
    audioChannels_ = 0;
    filePath_.clear();
}

double TCVideoPlayerImpl::preparePlayback() {
    std::lock_guard<std::mutex> lock(mutex_);
    // Keep a manual seek's requested clock even before its first image arrives.
    // A completed player restarts at zero without relabeling its last image.
    if (isFinished_ && !isPlaying_ && !seekRequested_) requestSeek(0.0);
    isFinished_ = false;
    shouldStop_ = false;
    double now = av_gettime_relative() / 1000000.0;
    playbackStartTime_ = now - (speed_ > 0.0f ? clockPts_ / speed_ : 0.0);
    clockSampleTime_ = now;
    return clockPts_;
}

void TCVideoPlayerImpl::play() {
    if (!isLoaded_) return;
    double startPts = preparePlayback();

    if (!decodeThread_.joinable()) {
        decodeThread_ = std::thread(&TCVideoPlayerImpl::decodeThread, this);
    }

    isPlaying_ = true;
    isPaused_ = false;
    cv_.notify_all();

    if (audioSound_.isLoaded()) {
        audioSound_.play();
        audioSound_.setCurrentTime(static_cast<float>(startPts));
        audioSound_.setVolume(volume_);
        lastAudioPts_ = startPts;
    }
}

void TCVideoPlayerImpl::stop() {
    isPlaying_ = false;
    isPaused_ = false;

    audioSound_.stop();

    // Seek to beginning
    seekToTime(0.0);
    currentPts_ = 0.0;

    // Clear frame queue
    {
        std::lock_guard<std::mutex> lock(mutex_);
        while (!frameQueue_.empty()) {
            frameQueue_.pop();
        }
    }
}

void TCVideoPlayerImpl::setPaused(bool paused) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (paused && !isPaused_) {
        // Pause: record current time
        pausedTime_ = av_gettime_relative() / 1000000.0;
        isPaused_ = true;
    } else if (!paused && isPaused_) {
        // Resume: adjust start time
        double pauseDuration = av_gettime_relative() / 1000000.0 - pausedTime_;
        playbackStartTime_ += pauseDuration;
        clockSampleTime_ += pauseDuration;
        isPaused_ = false;
        cv_.notify_all();
    }

    if (audioSound_.isLoaded()) {
        if (paused) audioSound_.pause();
        else audioSound_.resume();
    }
}

void TCVideoPlayerImpl::update(VideoPlayer* player) {
    hasNewFrame_ = false;

    // Consume errors and completion under the same lock. The decoder queues
    // its error before publishing isFinished_; only this thread stops playback.
    std::lock_guard<std::mutex> lock(mutex_);
    auto error = playbackErrors_.take();
    if (!error.message.empty()) {
        isPlaying_ = false;
        if (player) internal::VideoPlayerPlatformAccess::reportError(*player, error);
        return;
    }
    if (!isLoaded_ || !isPlaying_) return;
    if (seekFrameReady_ && !frameQueue_.empty()) {
        presentDueFrames(player, frameQueue_.front().pts);
        return;
    }
    if (isPaused_ || seekRequested_) return;

    // Target PTS: use audio as master clock when available (no drift).
    // Fall back to wall clock when audio is absent or its voice has stopped.
    double targetPts;
    const bool audioPlaying = audioSound_.isPlaying();
    if (audioPlaying) {
        targetPts = audioSound_.getCurrentTime();
        // Keep a wall-clock anchor ready in case the audio voice stops.
        if (speed_ > 0.0f)
            playbackStartTime_ = av_gettime_relative() / 1000000.0 - targetPts / speed_;
        // The stream worker pre-fills across EOF; eager voices wrap in the
        // mixer. Follow their clock without resetting audio at video EOF.
        if (isLoop_ && targetPts < lastAudioPts_) {
            requestSeek(targetPts);
            isFinished_ = false;
            lastAudioPts_ = targetPts;
            return;
        }
        lastAudioPts_ = targetPts;
    } else {
        double elapsed = av_gettime_relative() / 1000000.0 - playbackStartTime_;
        targetPts = speed_ == 0.0f ? clockPts_ : elapsed * speed_;
    }

    // Publish the selected clock to the decoder. It advances this anchor
    // between display polls, including when the display thread is busy.
    clockPts_ = targetPts;
    clockSampleTime_ = av_gettime_relative() / 1000000.0;
    resyncThreshold_ = player ? player->getResyncThreshold() : 0.5f;
    clockRate_ = audioPlaying ? 1.0f : speed_;
    presentDueFrames(player, targetPts);
}

void TCVideoPlayerImpl::presentDueFrames(VideoPlayer* player, double targetPts) {
    // Keep only the newest completed frame that is due. Move its storage,
    // then copy exactly that frame into the player's presentation buffer.
    FrameData newest;
    bool found = false;
    while (!frameQueue_.empty() && frameQueue_.front().pts <= targetPts) {
        newest = std::move(frameQueue_.front());
        frameQueue_.pop();
        found = true;
    }
    if (found && player) {
        seekFrameReady_ = false;
        if (newest.isNV12) {
            auto* yBuf = player->getPixelsY();
            auto* uvBuf = player->getPixelsUV();
            if (yBuf && uvBuf && newest.pixels.size() == size_t(encodedWidth_) * encodedHeight_ &&
                newest.pixelsUV.size() == size_t(encodedWidth_) * encodedHeight_ / 2) {
                memcpy(yBuf, newest.pixels.data(), newest.pixels.size());
                memcpy(uvBuf, newest.pixelsUV.data(), newest.pixelsUV.size());
                hasNewFrame_ = true;
                currentPts_ = newest.pts;
            }
        } else {
            auto* pixels = internal::VideoPlayerPlatformAccess::getPixelBuffer(*player);
            if (pixels && newest.pixels.size() == size_t(width_) * height_ * 4) {
                memcpy(pixels, newest.pixels.data(), newest.pixels.size());
                hasNewFrame_ = true;
                currentPts_ = newest.pts;
            }
        }
    }

    // Check if finished
    if (frameQueue_.empty() && isFinished_) {
        if (isLoop_) {
            if (audioSound_.isPlaying()) {
                // Both stream and eager voices loop in the mixer. Wait for
                // the audio clock to wrap, then seek only the video above.
                cv_.notify_all();
                return;
            }
            requestSeek(0.0);
            playbackStartTime_ = av_gettime_relative() / 1000000.0;
            if (audioSound_.isLoaded()) {
                // Recover a stopped voice at the video loop boundary.
                audioSound_.play();
                audioSound_.setCurrentTime(0.0f);
                lastAudioPts_ = 0.0;
            }
            isFinished_ = false;
            cv_.notify_all();
        } else {
            isPlaying_ = false;
        }
    }

    cv_.notify_all();
}

void TCVideoPlayerImpl::decodeThread() {
    trussc::setCurrentThreadName("video-decode");
    while (!shouldStop_) {
        // Wait if paused or queue is full
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] {
                return shouldStop_ ||
                       (isPlaying_ && !isPaused_ && !isFinished_ && frameQueue_.size() < MAX_QUEUE_SIZE) ||
                       seekRequested_;
            });
        }

        if (shouldStop_) break;

        double clock;
        float threshold;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            clock = clockPts_ + (av_gettime_relative() / 1000000.0 - clockSampleTime_) * clockRate_;
            threshold = resyncThreshold_;
        }
        decodeStep(clock, threshold);
    }
}

bool TCVideoPlayerImpl::seekDecoder(int64_t timestamp) {
    if (av_seek_frame(formatCtx_, videoStreamIndex_, timestamp, AVSEEK_FLAG_BACKWARD) < 0)
        return false;
    ++seekCount_;
    avcodec_flush_buffers(codecCtx_);
    decodedBackendChecked_ = false;
    if (packetPending_) {
        av_packet_unref(packet_);
        packetPending_ = false;
    }
    decodedPts_ = timestamp * av_q2d(timeBase_);
    isFinished_ = false;
    return true;
}

void TCVideoPlayerImpl::decodeStep(double clock, float threshold) {
    // Explicit seeks (including loop) may go backward and invalidate the queue.
    double discardBefore = -1.0;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (seekRequested_) {
            double target = seekTarget_;
            seekRequested_ = false;
            if (seekDecoder(static_cast<int64_t>(target / av_q2d(timeBase_)))) {
                while (!frameQueue_.empty()) frameQueue_.pop();
                discardBefore = target;
            } else {
                return;
            }
        }
    }

    bool finishAtEnd = false;
    // Audio voices own their loop boundary. update() observes their wrap and
    // requests the video seek; an extrapolated clock must not loop first.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (discardBefore < 0.0 && duration_ > 0.0 && clock >= duration_) {
            if (isLoop_ && !audioSound_.isPlaying()) {
                const double wrapped = std::fmod(clock, duration_);
                const double skipped = clock - wrapped;
                if (seekDecoder(static_cast<int64_t>(wrapped / av_q2d(timeBase_)))) {
                    while (!frameQueue_.empty()) frameQueue_.pop();
                    playbackStartTime_ += speed_ > 0.0f ? skipped / speed_ : skipped;
                    clockPts_ -= skipped;
                    clock = wrapped;
                }
            } else if (!isLoop_) {
                // Decode the final GOP to retain the actual final image,
                // rather than marking a stale image as the last frame.
                clock = duration_;
                finishAtEnd = true;
            }
        }
    }

    // Only jump to an indexed keyframe strictly ahead of decoding and strictly
    // before the clock. With no such keyframe, keep decoding forward.
    if (discardBefore < 0.0 && threshold > 0.0f && clock - decodedPts_ > threshold) {
        AVStream* stream = formatCtx_->streams[videoStreamIndex_];
        int64_t timestamp = static_cast<int64_t>(std::ceil(clock / av_q2d(timeBase_))) - 1;
        int index = av_index_search_timestamp(stream, timestamp, AVSEEK_FLAG_BACKWARD);
        const AVIndexEntry* entry = index >= 0 ? avformat_index_get_entry(stream, index) : nullptr;
        if (entry && (entry->flags & AVINDEX_KEYFRAME)) {
            double keyframePts = entry->timestamp * av_q2d(timeBase_);
            if (keyframePts > decodedPts_ && keyframePts < clock)
                seekDecoder(entry->timestamp);
        }
    }

    bool decoded = false;
    try {
        do {
            decoded = decodeNextFrame(discardBefore);
            if (finishAtEnd && decoded) {
                std::lock_guard<std::mutex> lock(mutex_);
                while (frameQueue_.size() > 1) frameQueue_.pop();
            }
        } while (finishAtEnd && decoded);
    }
    catch (const std::exception&) { decodeError("video frame allocation", AVERROR(ENOMEM)); }
    if (!decoded) {
        std::lock_guard<std::mutex> lock(mutex_);
        isFinished_ = true;
    }
}

void TCVideoPlayerImpl::confirmDecodedBackend(const AVFrame* frame) {
    if (decodedBackendChecked_) return;
    decodedBackendChecked_ = true;
    if (hwType_ == AV_HWDEVICE_TYPE_NONE || decodedInSoftware_) return;
    const AVPixFmtDescriptor* format = av_pix_fmt_desc_get(AVPixelFormat(frame->format));
    if (frame->hw_frames_ctx || (format && (format->flags & AV_PIX_FMT_FLAG_HWACCEL))) return;
    decodedInSoftware_ = true;
    logWarning("VideoPlayer") << av_hwdevice_get_type_name(hwType_)
        << " was requested but FFmpeg decodes in software; reporting software";
}

// Decodes a single frame up-front to learn the actual post-transfer pixel
// format (e.g. NV12 on VAAPI/NVDEC, P010 for 10-bit, YUV420P on some
// V4L2M2M). The frames context and its transfer formats determine the CPU
// layout; it cannot be inferred from hwType_ alone. The demuxer is rewound
// and the codec flushed afterwards so playback starts cleanly from frame 0.
bool TCVideoPlayerImpl::probeHwOutputFormat() {
    probedFormat_ = AV_PIX_FMT_NONE;
    if (hwType_ == AV_HWDEVICE_TYPE_NONE) return true;  // SW decode: nothing to probe

    bool captured = false;
    bool transferFailed = false;
    // An unsupported probe transfer is an expected decoder fallback, not a
    // dropped playback frame. Keep its admission diagnostics out of status_.
    auto probeStatus = std::make_shared<internal::VideoDecodeStatus>();
    // Bound (security): untrusted file packets may never yield a frame; a probe cap bounds startup work. Overflow ends the probe without a captured frame.
    constexpr int kMaxPackets = 64;  // keep probe bounded

    for (int i = 0; i < kMaxPackets && !captured && !transferFailed; ++i) {
        int ret = av_read_frame(formatCtx_, packet_);
        if (ret < 0) break;
        if (packet_->size < 0 || size_t(packet_->size) > internal::VideoDecodeLimits::inputBytes) {
            status_->reject(packet_->size < 0 ? 0 : size_t(packet_->size), internal::VideoDecodeLimits::inputBytes);
            av_packet_unref(packet_); break;
        }
        if (packet_->stream_index != videoStreamIndex_) {
            av_packet_unref(packet_);
            continue;
        }

        ret = avcodec_send_packet(codecCtx_, packet_);
        av_packet_unref(packet_);
        if (ret < 0 && ret != AVERROR(EAGAIN)) continue;

        while (!captured) {
            ret = avcodec_receive_frame(codecCtx_, frame_);
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) break;
            if (ret < 0) { captured = false; break; }

            confirmDecodedBackend(frame_);
            size_t bytes = 0;
            if (!internal::VideoDecodeLimits::rgba(frame_->width, frame_->height, bytes)) {
                status_->reject(bytes, 0);
                av_frame_unref(frame_); break;
            }
            if (frame_->hw_frames_ctx) {
                internal::VideoCPUTransfer transfer(probeStatus);
                if (transfer.transfer(frame_) >= 0) {
                    probedFormat_ = AVPixelFormat(transfer.frame()->format);
                    captured = true;
                } else {
                    transferFailed = true;
                    av_frame_unref(frame_);
                    break;
                }
            } else {
                probedFormat_ = (AVPixelFormat)frame_->format;
                captured = true;
            }
            av_frame_unref(frame_);
        }
    }

    av_frame_unref(frame_);

    // Reset demuxer + codec state so the decode thread starts from frame 0.
    if (av_seek_frame(formatCtx_, videoStreamIndex_, 0, AVSEEK_FLAG_BACKWARD) < 0) {
        logError("VideoPlayer") << "Failed to rewind video after HW format probe";
        return false;
    }
    avcodec_flush_buffers(codecCtx_);
    decodedBackendChecked_ = false;
    packetPending_ = false;

    if (captured && isUsingHwAccel()) {
        const char* name = av_get_pix_fmt_name(probedFormat_);
        logNotice("VideoPlayer") << "HW transfer format: "
                                  << (name ? name : "unknown");
    } else if (transferFailed) {
        logNotice("VideoPlayer") << "HW frame transfer failed; falling back to software decoding";
        if (!internal::reopenVideoCodecSoftware(codecCtx_, hwDeviceCtx_, hwType_,
                formatCtx_->streams[videoStreamIndex_]->codecpar, decodeThreads_)) {
            logError("VideoPlayer") << "Failed to open software codec after HW format probe";
            return false;
        }
    } else if (!captured) {
        logWarning("VideoPlayer") << "HW format probe failed; using RGBA fallback";
    }
    return true;
}

bool TCVideoPlayerImpl::decodeNextFrame(double discardBefore) {
    char errbuf[128];
    auto freeFrame = [](AVFrame* frame) { av_frame_free(&frame); };
    std::unique_ptr<AVFrame, decltype(freeFrame)> lastPreroll(nullptr, freeFrame);
    const double seekTolerance = frameRate_ > 0.0
        ? std::min(av_q2d(timeBase_), 0.5 / frameRate_) : av_q2d(timeBase_);
    while (true) {
        if (discardBefore >= 0.0 && (shouldStop_ || seekRequested_)) return true;
        // Drain the decoder first. HW backends (VAAPI/NVDEC) and streams with
        // B-frames keep several frames in flight, so output is often ready
        // before the next packet is fed. Pulling frames first prevents the
        // internal queue from filling up and producing spurious EAGAIN on
        // subsequent avcodec_send_packet calls.
        int ret = avcodec_receive_frame(codecCtx_, frame_);

        if (ret == AVERROR(EAGAIN)) {
            // Decoder wants more input. Either resend a pending packet held
            // from a prior EAGAIN on send, or read a new one from the demuxer.
            if (!packetPending_) {
                int rret = av_read_frame(formatCtx_, packet_);
                if (rret == AVERROR_EOF) {
                    // Enter drain mode so remaining buffered frames are
                    // flushed out on following receive_frame calls.
                    int drain = avcodec_send_packet(codecCtx_, nullptr);
                    if (drain < 0 && drain != AVERROR_EOF && drain != AVERROR(EAGAIN)) {
                        decodeError("avcodec_send_packet (drain)", drain);
                        return false;
                    }
                    continue;
                }
                if (rret == AVERROR(EAGAIN)) {
                    std::unique_lock<std::mutex> lock(mutex_);
                    cv_.wait_for(lock, std::chrono::milliseconds(10), [this] {
                        return shouldStop_ || seekRequested_ || !isPlaying_ || isPaused_;
                    });
                    return true;
                }
                if (rret < 0) {
                    decodeError("av_read_frame", rret);
                    av_strerror(rret, errbuf, sizeof(errbuf));
                    logWarning("VideoPlayer") << "av_read_frame ended: " << errbuf
                                              << " (pts=" << currentPts_ << ")";
                    return false;
                }
                if (packet_->size < 0 || size_t(packet_->size) > internal::VideoDecodeLimits::inputBytes) {
                    status_->reject(packet_->size < 0 ? 0 : size_t(packet_->size), internal::VideoDecodeLimits::inputBytes);
                    av_packet_unref(packet_);
                    decodeError("video packet limit", AVERROR(EINVAL));
                    return false;
                }
                // Demuxers can return a short packet instead of a read error
                // at a truncated file's end. Distinguish that incomplete read
                // from a complete packet whose encoded contents are invalid.
                if ((packet_->flags & AV_PKT_FLAG_CORRUPT) && formatCtx_->pb &&
                    avio_feof(formatCtx_->pb)) {
                    av_packet_unref(packet_);
                    decodeError("av_read_frame (truncated packet)", AVERROR_INVALIDDATA);
                    return false;
                }
                if (packet_->stream_index != videoStreamIndex_) {
                    av_packet_unref(packet_);
                    continue;
                }
                packetPending_ = true;
            }

            int sret = avcodec_send_packet(codecCtx_, packet_);
            if (sret == AVERROR(EAGAIN)) {
                // Decoder is still full even after the receive above (can
                // happen across format transitions). Keep the packet
                // referenced and try to drain again on the next iteration.
                continue;
            }
            av_packet_unref(packet_);
            packetPending_ = false;

            if (sret == AVERROR_INVALIDDATA) {
                warnInvalidData(true);
                continue;
            }
            if (sret < 0 && sret != AVERROR_EOF) {
                decodeError("avcodec_send_packet", sret);
                av_strerror(sret, errbuf, sizeof(errbuf));
                logWarning("VideoPlayer") << "send_packet failed: " << errbuf
                                          << " (pts=" << currentPts_ << ")";
                return false;
            }
            continue;
        }

        const bool atEnd = ret == AVERROR_EOF;
        if (atEnd) {
            if (!lastPreroll) return false;
            // The container may outlast its video. Present the actual last
            // picture when EOF arrives before the requested seek time.
            av_frame_move_ref(frame_, lastPreroll.get());
            ret = 0;
        }
        if (ret == AVERROR_INVALIDDATA) {
            warnInvalidData(false);
            continue;
        }
        if (ret < 0) {
            decodeError("avcodec_receive_frame", ret);
            av_strerror(ret, errbuf, sizeof(errbuf));
            logWarning("VideoPlayer") << "receive_frame failed: " << errbuf
                                      << " (pts=" << currentPts_ << ")";
            return false;
        }

        confirmDecodedBackend(frame_);
        size_t sourceBytes = 0;
        if (!internal::VideoDecodeLimits::rgba(frame_->width, frame_->height, sourceBytes)) {
            status_->reject(sourceBytes, 0);
            av_frame_unref(frame_);
            decodeError("video frame dimensions", AVERROR(EINVAL));
            return false;
        }
        double pts = frame_->pts == AV_NOPTS_VALUE ? 0.0 : frame_->pts * av_q2d(timeBase_);
        decodedPts_ = pts;
        // Skip seek preroll unless it is the final picture at EOF.
        // Allow timestamp rounding in normalized positions and frame stepping,
        // but never enough to admit the preceding frame at the nominal rate.
        if (!atEnd && pts + seekTolerance < discardBefore) {
            // Bound (memory): retain one preroll picture for EOF fallback, without CPU transfer or conversion.
            if (!lastPreroll) lastPreroll.reset(av_frame_alloc());
            if (!lastPreroll) {
                av_frame_unref(frame_);
                decodeError("video seek frame allocation", AVERROR(ENOMEM));
                return false;
            }
            av_frame_unref(lastPreroll.get());
            av_frame_move_ref(lastPreroll.get(), frame_);
            continue;
        }
        AVFrame* srcFrame = frame_;
        internal::VideoCPUTransfer transfer(status_);
        if (frame_->hw_frames_ctx) {
            int result = transfer.transfer(frame_);
            if (result < 0) {
                decodeError("av_hwframe_transfer_data", result);
                av_frame_unref(frame_);
                return false;
            }
            srcFrame = transfer.frame();
        }
        if (!internal::validVideoFrame(srcFrame, *status_)) {
            av_frame_unref(frame_);
            decodeError("video frame layout", AVERROR(EINVAL));
            return false;
        }
        // Keep the presentation dimensions stable across stream changes. Scale
        // the actual admitted input dimensions, rather than reading old rows.
        const size_t outputBytes = nv12Mode_ ? size_t(encodedWidth_) * encodedHeight_ * 3 / 2
                                             : size_t(width_) * height_ * 4;
        FrameData data;
        data.pts = pts;
        data.isNV12 = nv12Mode_;
        data.pixels.resize(nv12Mode_ ? size_t(encodedWidth_) * encodedHeight_ : outputBytes);
        if (nv12Mode_) data.pixelsUV.resize(size_t(encodedWidth_) * encodedHeight_ / 2);
        const AVPixelFormat destination = nv12Mode_ ? AV_PIX_FMT_NV12 : AV_PIX_FMT_RGBA;
        const bool rotateRGBA = !nv12Mode_ && rotation_.active();
        if (rotateRGBA) rotationBuffer_.resize(outputBytes);
        uint8_t* output[4] = {rotateRGBA ? rotationBuffer_.data() : data.pixels.data(), nv12Mode_ ? data.pixelsUV.data() : nullptr, nullptr, nullptr};
        int strides[4] = {encodedWidth_ * (nv12Mode_ ? 1 : 4), nv12Mode_ ? encodedWidth_ : 0, 0, 0};
        int rows = encodedHeight_;
        if (nv12Mode_ && srcFrame->format == AV_PIX_FMT_NV12 &&
            srcFrame->width == encodedWidth_ && srcFrame->height == encodedHeight_) {
            // Same-size NV12 needs no conversion. Some libswscale versions
            // leave the destination UV plane empty for this identity operation.
            internal::copyVideoNV12Planes(output, strides, srcFrame->data,
                                           srcFrame->linesize, encodedWidth_, encodedHeight_);
        } else {
            swsCtx_ = sws_getCachedContext(swsCtx_, srcFrame->width, srcFrame->height,
                AVPixelFormat(srcFrame->format), encodedWidth_, encodedHeight_, destination,
                SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!swsCtx_) {
                av_frame_unref(frame_);
                decodeError("video scaler", AVERROR(ENOMEM));
                return false;
            }
            rows = sws_scale(swsCtx_, srcFrame->data, srcFrame->linesize, 0, srcFrame->height, output, strides);
        }
        av_frame_unref(frame_);
        if (rows != encodedHeight_) { decodeError("video conversion", AVERROR(EINVAL)); return false; }
        if (rotateRGBA)
            rotation_.apply(rotationBuffer_.data(), data.pixels.data(), encodedWidth_, encodedHeight_);
        std::lock_guard<std::mutex> lock(mutex_);
        if (discardBefore >= 0.0 && (shouldStop_ || seekRequested_)) return true;
        frameQueue_.push(std::move(data));
        if (discardBefore >= 0.0) seekFrameReady_ = true;
        return true;
    }
}

bool TCVideoPlayerImpl::loadAudioForPlayback() {
    if (!hasAudio_ || filePath_.empty()) return false;

    AVFormatContext* fmtCtx = nullptr;
    if (avformat_open_input(&fmtCtx, filePath_.c_str(), nullptr, nullptr) < 0) return false;
    if (avformat_find_stream_info(fmtCtx, nullptr) < 0) {
        avformat_close_input(&fmtCtx);
        return false;
    }

    // Find audio stream only
    int audioIdx = -1;
    for (unsigned int i = 0; i < fmtCtx->nb_streams; i++) {
        if (fmtCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            audioIdx = i;
            break;
        }
    }
    if (audioIdx < 0) {
        avformat_close_input(&fmtCtx);
        return false;
    }

    // Open audio decoder
    AVCodecParameters* par = fmtCtx->streams[audioIdx]->codecpar;
    const AVCodec* codec = avcodec_find_decoder(par->codec_id);
    if (!codec) {
        avformat_close_input(&fmtCtx);
        return false;
    }
    AVCodecContext* audioCtx = avcodec_alloc_context3(codec);
    if (!audioCtx) { avformat_close_input(&fmtCtx); return false; }
    avcodec_parameters_to_context(audioCtx, par);
    if (avcodec_open2(audioCtx, codec, nullptr) < 0) {
        avcodec_free_context(&audioCtx);
        avformat_close_input(&fmtCtx);
        return false;
    }

    // Set up resampler: native → F32 interleaved stereo at the engine's
    // runtime sample rate. Read it once up front so all references in this
    // function agree even if the engine were reconfigured mid-decode (it
    // can't be today, but cheap to be defensive).
    const int engineSampleRate = AudioEngine::getInstance().getSampleRate();
    SwrContext* swr = nullptr;
    AVChannelLayout outLayout = AV_CHANNEL_LAYOUT_STEREO;
    if (swr_alloc_set_opts2(&swr,
            &outLayout,           AV_SAMPLE_FMT_FLT, engineSampleRate,
            &audioCtx->ch_layout, audioCtx->sample_fmt, audioCtx->sample_rate,
            0, nullptr) < 0 || swr_init(swr) < 0) {
        if (swr) swr_free(&swr);
        avcodec_free_context(&audioCtx);
        avformat_close_input(&fmtCtx);
        return false;
    }

    // Duration is only a hint, bounded by what the file plausibly decodes to.
    std::vector<float> samples;

    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt  = av_packet_alloc();
    if (!frame || !pkt) {
        av_frame_free(&frame);
        av_packet_free(&pkt);
        swr_free(&swr);
        avcodec_free_context(&audioCtx);
        avformat_close_input(&fmtCtx);
        logWarning("VideoPlayer") << "Not enough memory to decode audio";
        return false;
    }

    // Set when growing the buffer fails; decoding stops and the load fails.
    bool outOfMemory = false;
    try {
        if (duration_ > 0) {
            const double statedFrames = duration_ * engineSampleRate * 1.05;
            const uint64_t frames = statedFrames < 1.8e19
                ? static_cast<uint64_t>(statedFrames) : ~uint64_t{0};
            std::error_code sizeEc;
            const uintmax_t fileBytes = fs::file_size(filePath_, sizeEc);
            samples.reserve(internal::decodeReserveSamples(
                frames, 2, sizeEc ? 0 : static_cast<uint64_t>(fileBytes),
                internal::kReserveSamplesPerInputByte, samples.max_size()));
        }
    } catch (const std::exception&) {
        // The reserve is only an estimate; a real shortage fails while growing.
    }
    auto appendConverted = [&](int nbIn) {
        int outN = av_rescale_rnd(
            swr_get_delay(swr, audioCtx->sample_rate) + nbIn,
            engineSampleRate, audioCtx->sample_rate, AV_ROUND_UP);
        try {
            std::vector<float> buf(outN * 2);
            uint8_t* outData[1] = { (uint8_t*)buf.data() };
            int n = swr_convert(swr, outData, outN,
                                nbIn > 0 ? (const uint8_t**)frame->data : nullptr, nbIn);
            if (n > 0)
                samples.insert(samples.end(), buf.begin(), buf.begin() + n * 2);
        } catch (const std::exception&) {
            outOfMemory = true;
        }
    };

    while (!outOfMemory && av_read_frame(fmtCtx, pkt) >= 0) {
        if (pkt->stream_index == audioIdx) {
            if (avcodec_send_packet(audioCtx, pkt) == 0) {
                while (!outOfMemory && avcodec_receive_frame(audioCtx, frame) == 0) {
                    appendConverted(frame->nb_samples);
                    av_frame_unref(frame);
                }
            }
        }
        av_packet_unref(pkt);
    }

    if (!outOfMemory) {
        // Flush decoder
        avcodec_send_packet(audioCtx, nullptr);
        while (!outOfMemory && avcodec_receive_frame(audioCtx, frame) == 0) {
            appendConverted(frame->nb_samples);
            av_frame_unref(frame);
        }
    }

    // Flush resampler
    if (!outOfMemory) appendConverted(0);

    const int64_t audioLength = internal::ffmpegAudioStreamLength(
        fmtCtx->streams[audioIdx], engineSampleRate);
    if (audioLength != AV_NOPTS_VALUE && static_cast<uint64_t>(audioLength) < samples.size() / 2)
        samples.resize(static_cast<size_t>(audioLength) * 2);

    av_frame_free(&frame);
    av_packet_free(&pkt);
    swr_free(&swr);
    avcodec_free_context(&audioCtx);
    avformat_close_input(&fmtCtx);

    if (outOfMemory) {
        logError("VideoPlayer") << "not enough memory to decode the audio of " << filePath_
                                << " (" << samples.size() / 2 << " frames decoded, estimated "
                                << duration_ * engineSampleRate * 2 * sizeof(float) << " bytes)";
        return false;
    }

    if (samples.empty()) return false;

    try {
        auto buf = std::make_shared<SoundBuffer>();
        buf->samples   = std::move(samples);
        buf->channels  = 2;
        buf->sampleRate = engineSampleRate;
        buf->numSamples = buf->samples.size() / 2;
        audioBuffer_ = buf;
        audioSound_.loadFromBuffer(audioBuffer_);

        logNotice("VideoPlayer") << "Audio: " << buf->numSamples << " frames @ "
                                  << buf->sampleRate << " Hz";
        return true;
    } catch (const std::bad_alloc&) {
        audioBuffer_.reset();
        audioSound_ = Sound{};
        logWarning("VideoPlayer") << "Not enough memory to retain decoded audio (estimated "
                                  << duration_ * engineSampleRate * 2 * sizeof(float) << " bytes)";
        return false;
    }
}

// Helper: sample rate index for ADTS header
static int adtsSampleRateIndex(int sampleRate) {
    static const int rates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
    for (int i = 0; i < 13; i++) {
        if (rates[i] == sampleRate) return i;
    }
    return 4; // default: 44100
}

// Helper: create 7-byte ADTS header
static void createADTSHeader(uint8_t* hdr, int frameSize, int sampleRate, int channels) {
    int srIdx = adtsSampleRateIndex(sampleRate);
    int fullLen = frameSize + 7;
    // AAC-LC profile (adtsProfile=1)
    hdr[0] = 0xFF;
    hdr[1] = 0xF1;
    hdr[2] = (1 << 6) | ((srIdx & 0x0F) << 2) | ((channels >> 2) & 0x01);
    hdr[3] = ((channels & 0x03) << 6) | ((fullLen >> 11) & 0x03);
    hdr[4] = (fullLen >> 3) & 0xFF;
    hdr[5] = ((fullLen & 0x07) << 5) | 0x1F;
    hdr[6] = 0xFC;
}

std::vector<uint8_t> TCVideoPlayerImpl::extractAudioData() const {
    const auto status = status_;
    if (!hasAudio_ || filePath_.empty()) return {};

    AVFormatContext* fmtCtx = nullptr;
    if (!internal::openVideoInput(&fmtCtx, filePath_.c_str(), *status)) return {};

    int audioIdx = -1;
    for (unsigned int i = 0; i < fmtCtx->nb_streams; i++) {
        if (fmtCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            audioIdx = i;
            break;
        }
    }

    if (audioIdx < 0) {
        avformat_close_input(&fmtCtx);
        return {};
    }

    bool isAAC = (fmtCtx->streams[audioIdx]->codecpar->codec_id == AV_CODEC_ID_AAC);

    std::vector<uint8_t> audioData;
    internal::VideoAudioStorage storage(audioData, *status);
    AVPacket* pkt = av_packet_alloc();
    if (!pkt) { avformat_close_input(&fmtCtx); return {}; }

    bool accepted = true;
    int readResult = 0;
    while ((readResult = av_read_frame(fmtCtx, pkt)) >= 0) {
        if (pkt->size < 0 || size_t(pkt->size) > internal::VideoDecodeLimits::inputBytes) {
            status->reject(pkt->size < 0 ? 0 : size_t(pkt->size), internal::VideoDecodeLimits::inputBytes);
            accepted = false; break;
        }
        if (pkt->stream_index == audioIdx) {
            if (isAAC) {
                uint8_t adtsHdr[7];
                createADTSHeader(adtsHdr, pkt->size, audioSampleRate_, audioChannels_);
                if (size_t(pkt->size) > internal::VideoDecodeLimits::adtsPayloadBytes) {
                    status->reject(size_t(pkt->size), internal::VideoDecodeLimits::adtsPayloadBytes);
                    accepted = false; break;
                }
                if (!storage.append(adtsHdr, 7)) { accepted = false; break; }
            }
            if (!storage.append(pkt->data, size_t(pkt->size))) {
                accepted = false; break;
            }
        }
        av_packet_unref(pkt);
    }

    av_packet_free(&pkt);
    avformat_close_input(&fmtCtx);

    status->warn();
    if (!accepted || (readResult < 0 && readResult != AVERROR_EOF)) return {};
    logNotice("VideoPlayer") << "Extracted audio: " << audioData.size() << " bytes";
    return audioData;
}

void TCVideoPlayerImpl::seekToTime(double seconds) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (frameRate_ > 0.0 && duration_ > 0.0)
        seconds = std::clamp(seconds, 0.0, duration_);
    requestSeek(seconds);
    const double now = clockSampleTime_;
    playbackStartTime_ = now - (speed_ > 0.0f ? seconds / speed_ : 0.0);
    if (isPaused_) pausedTime_ = now;
    lastAudioPts_ = seconds;
    if (audioSound_.isLoaded()) audioSound_.setCurrentTime(static_cast<float>(seconds));
}

void TCVideoPlayerImpl::requestSeek(double seconds) {
    clockPts_ = seconds;
    clockSampleTime_ = av_gettime_relative() / 1000000.0;
    seekTarget_ = seconds;
    seekRequested_ = true;
    seekFrameReady_ = false;
    cv_.notify_all();
}

float TCVideoPlayerImpl::getPos() const {
    if (duration_ <= 0) return 0.0f;
    return static_cast<float>(currentPts_ / duration_);
}

void TCVideoPlayerImpl::setPos(float pct) {
    double targetTime = pct * duration_;
    seekToTime(targetTime);
}

float TCVideoPlayerImpl::getDuration() const {
    return static_cast<float>(duration_);
}

void TCVideoPlayerImpl::setVolume(float vol) {
    volume_ = vol;
    audioSound_.setVolume(vol);
}

void TCVideoPlayerImpl::setSpeed(float speed) {
    std::lock_guard<std::mutex> lock(mutex_);
    speed_ = speed;
    // Adjust playback start time to maintain position
    double currentTime = av_gettime_relative() / 1000000.0;
    if (speed_ > 0.0f) playbackStartTime_ = currentTime - clockPts_ / speed_;
    clockSampleTime_ = currentTime;
    clockRate_ = audioSound_.isPlaying() ? 1.0f : speed_;
}

void TCVideoPlayerImpl::setLoop(bool loop) {
    isLoop_ = loop;
    audioSound_.setLoop(loop);
}

int TCVideoPlayerImpl::getCurrentFrame() const {
    if (frameRate_ <= 0) return 0;
    return static_cast<int>(currentPts_ * frameRate_);
}

int TCVideoPlayerImpl::getTotalFrames() const {
    if (frameRate_ <= 0) return 0;
    return static_cast<int>(duration_ * frameRate_);
}

void TCVideoPlayerImpl::setFrame(int frame) {
    if (frameRate_ > 0) {
        double time = frame / frameRate_;
        setPos(static_cast<float>(time / duration_));
    }
}

void TCVideoPlayerImpl::nextFrame() {
    if (frameRate_ > 0) {
        double frameTime = 1.0 / frameRate_;
        seekToTime(currentPts_ + frameTime);
    }
}

void TCVideoPlayerImpl::previousFrame() {
    if (frameRate_ > 0) {
        double frameTime = 1.0 / frameRate_;
        double newTime = currentPts_ - frameTime;
        if (newTime < 0) newTime = 0;
        seekToTime(newTime);
    }
}

// =============================================================================
// VideoPlayer platform methods (Linux implementation)
// =============================================================================

#include "tcVideoNV12Shader.h"

namespace trussc {

void internal::VideoPlayerPlatformAccess::decodedBackendForTests(VideoPlayer& player,
        int format, bool framesContext, bool newLoad) {
    auto* impl = static_cast<TCVideoPlayerImpl*>(player.platformHandle_);
    if (newLoad) {
        impl->hwType_ = AV_HWDEVICE_TYPE_CUDA;
        impl->decodedBackendChecked_ = false;
    }
    AVFrame frame{};
    frame.format = format;
    frame.hw_frames_ctx = framesContext ? av_buffer_alloc(1) : nullptr;
    impl->confirmDecodedBackend(&frame);
    av_buffer_unref(&frame.hw_frames_ctx);
}

int internal::VideoPlayerPlatformAccess::decodeThreadsForTests(const VideoPlayer& player) {
    return player.platformHandle_ ?
        static_cast<TCVideoPlayerImpl*>(player.platformHandle_)->decodeThreads() : 0;
}

internal::VideoPlayerPlatformAccess::PlaybackSnapshot
internal::VideoPlayerPlatformAccess::stepPlaybackForTests(VideoPlayer& player, double clock,
                                                         int decodeSteps, bool preparePlayback) {
    auto* impl = static_cast<TCVideoPlayerImpl*>(player.platformHandle_);
    // No worker is started: drive the same decoder and presentation operations
    // synchronously, with a controlled clock instead of elapsed wall time.
    if (preparePlayback) impl->preparePlayback();
    impl->isPlaying_ = true;
    const double startTime = impl->playbackStartTime_;
    if (impl->speed_ == 0.0f && !impl->seekRequested_) clock = impl->clockPts_;
    const double inputClock = clock;
    if (decodeSteps && !impl->seekRequested_) impl->clockPts_ = clock;
    for (int i = 0; i < decodeSteps && (!impl->isFinished_ || impl->seekRequested_); ++i)
        impl->decodeStep(clock - (impl->playbackStartTime_ - startTime) * impl->speed_, player.getResyncThreshold());
    clock = inputClock - (impl->playbackStartTime_ - startTime) * impl->speed_;
    impl->hasNewFrame_ = false;
    impl->presentDueFrames(&player, clock);
    return {impl->currentPts_, impl->decodedPts_, impl->seekTarget_, impl->clockPts_, impl->seekCount_.load(),
            impl->frameQueue_.size(), impl->hasNewFrame_, impl->isFinished_, impl->seekRequested_, impl->playbackStartTime_ - startTime};
}

double internal::videoPauseClockDriftForTests(VideoPlayer& player, double pausedSeconds) {
    auto* impl = static_cast<TCVideoPlayerImpl*>(
        internal::VideoPlayerPlatformAccess::getPlatformHandleRef(player));
    // No worker is running. Move all wall-time anchors into the past to
    // simulate a pause without sleeping, then exercise the real resume path.
    impl->setPaused(true);
    double wallBefore, sampleBefore;
    {
        std::lock_guard<std::mutex> lock(impl->mutex_);
        impl->pausedTime_ -= pausedSeconds;
        impl->playbackStartTime_ -= pausedSeconds;
        impl->clockSampleTime_ -= pausedSeconds;
        wallBefore = impl->playbackStartTime_;
        sampleBefore = impl->clockSampleTime_;
    }
    impl->setPaused(false);
    std::lock_guard<std::mutex> lock(impl->mutex_);
    // Both clocks must remove the same paused interval. Their difference
    // is independent of how much real time the test took to execute.
    return impl->clockRate_ * ((impl->playbackStartTime_ - wallBefore) -
                              (impl->clockSampleTime_ - sampleBefore));
}

double internal::videoPausedSeekClockDriftForTests(VideoPlayer& player, int frame) {
    auto* impl = static_cast<TCVideoPlayerImpl*>(
        internal::VideoPlayerPlatformAccess::getPlatformHandleRef(player));
    // No worker: simulate eleven seconds before the seek and seven after it.
    impl->setPaused(true);
    impl->pausedTime_ -= 11.0;
    impl->playbackStartTime_ -= 11.0;
    impl->clockSampleTime_ -= 11.0;
    player.setFrame(frame);
    impl->pausedTime_ -= 7.0;
    impl->playbackStartTime_ -= 7.0;
    impl->clockSampleTime_ -= 7.0;
    const double start = impl->playbackStartTime_;
    const double paused = impl->pausedTime_;
    const double target = impl->clockPts_;
    impl->setPaused(false);
    // Recover the exact resume instant from the adjustment made by resume().
    // This checks both clocks without elapsed-time tolerances or sleeping.
    const double resumed = paused + (impl->playbackStartTime_ - start);
    const double wall = (resumed - impl->playbackStartTime_) * impl->speed_;
    const double worker = impl->clockPts_ + (resumed - impl->clockSampleTime_) * impl->clockRate_;
    return std::max(std::abs(wall - target), std::abs(worker - target));
}

void internal::VideoPlayerPlatformAccess::stopAudioForTests(VideoPlayer& player) {
    if (player.platformHandle_)
        static_cast<TCVideoPlayerImpl*>(player.platformHandle_)->audioSound_.stop();
}

bool VideoPlayer::loadPlatform(const fs::path& path, bool createShader) {
    auto owned = std::make_unique<TCVideoPlayerImpl>();
    auto* impl = owned.get();

    decodeStatus_ = impl->status();

    // FFmpeg takes narrow UTF-8 (Linux native)
    if (!impl->load(internal::pathToUtf8(path), this)) {
        return false;
    }

    platformHandle_ = owned.release();
    decodeStatus_ = impl->status();
    width_  = impl->getWidth();
    height_ = impl->getHeight();
    rotationDeg_ = impl->rotation_.degrees;

    if (width_ > 0 && height_ > 0) {
        if (impl->isNV12Capable() && impl->encodedWidth_ % 2 == 0 && impl->encodedHeight_ % 2 == 0) {
            impl->nv12Mode_ = true;
            nv12Mode_  = true;
            nv12Width_ = impl->encodedWidth_;
            nv12Height_ = impl->encodedHeight_;
            pixelsY_   = new (std::nothrow) unsigned char[size_t(nv12Width_) * nv12Height_];
            pixelsUV_  = new (std::nothrow) unsigned char[size_t(nv12Width_) * nv12Height_ / 2];
            if (!pixelsY_ || !pixelsUV_) {
                delete[] pixelsY_; delete[] pixelsUV_; pixelsY_ = pixelsUV_ = nullptr;
                closePlatform(); return false;
            }
            std::memset(pixelsY_,  0, size_t(nv12Width_) * nv12Height_);
            std::memset(pixelsUV_, 128, size_t(nv12Width_) * nv12Height_ / 2);  // 128 = neutral chroma in NV12

            if (createShader) {
                auto* shader = new internal::NV12VideoShader(impl->rotation_);
                shader->loadShader();
                nv12ShaderHandle_ = shader;
            }
        } else {
            try { pixels_.allocate(width_, height_, 4); }
            catch (const std::bad_alloc&) { pixels_.clear(); }
            if (!pixels_.isAllocated()) { closePlatform(); return false; }
        }
    }

    return true;
}

void VideoPlayer::closePlatform() {
    if (nv12ShaderHandle_) {
        delete static_cast<internal::NV12VideoShader*>(nv12ShaderHandle_);
        nv12ShaderHandle_ = nullptr;
    }
    if (platformHandle_) {
        auto impl = static_cast<TCVideoPlayerImpl*>(platformHandle_);
        delete impl;
        platformHandle_ = nullptr;
    }
}

void VideoPlayer::drawNV12Platform(float x, float y, float w, float h) const {
    static_cast<internal::NV12VideoShader*>(nv12ShaderHandle_)->draw(x, y, w, h, textureY_, textureUV_);
}

void VideoPlayer::drawNV12Platform(float x, float y, float w, float h,
                                   float sx, float sy, float sw, float sh) const {
    static_cast<internal::NV12VideoShader*>(nv12ShaderHandle_)->drawSubsection(
        x, y, w, h, textureY_, textureUV_, sx / getWidth(), sy / getHeight(),
        sw / getWidth(), sh / getHeight());
}

void VideoPlayer::playPlatform() {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->play();
    }
}

void VideoPlayer::stopPlatform() {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->stop();
    }
}

void VideoPlayer::setPausedPlatform(bool paused) {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->setPaused(paused);
    }
}

void VideoPlayer::updatePlatform() {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->update(this);
    }
}

bool VideoPlayer::hasNewFramePlatform() const {
    if (platformHandle_) {
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->hasNewFrame();
    }
    return false;
}

bool VideoPlayer::isFinishedPlatform() const {
    if (platformHandle_) {
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->isFinished();
    }
    return false;
}

float VideoPlayer::getPosPlatform() const {
    if (platformHandle_) {
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->getPos();
    }
    return 0.0f;
}

void VideoPlayer::setPosPlatform(float pct) {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->setPos(pct);
    }
}

float VideoPlayer::getDurationPlatform() const {
    if (platformHandle_) {
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->getDuration();
    }
    return 0.0f;
}

void VideoPlayer::setVolumePlatform(float vol) {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->setVolume(vol);
    }
}

void VideoPlayer::setSpeedPlatform(float speed) {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->setSpeed(speed);
    }
}

void VideoPlayer::setLoopPlatform(bool loop) {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->setLoop(loop);
    }
}

float VideoPlayer::getFrameRatePlatform() const {
    if (!platformHandle_) return 0.0f;
    return static_cast<TCVideoPlayerImpl*>(platformHandle_)->getFrameRate();
}

int VideoPlayer::getCurrentFramePlatform() const {
    if (platformHandle_) {
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->getCurrentFrame();
    }
    return 0;
}

int VideoPlayer::getTotalFramesPlatform() const {
    if (platformHandle_) {
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->getTotalFrames();
    }
    return 0;
}

void VideoPlayer::setFramePlatform(int frame) {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->setFrame(frame);
    }
}

void VideoPlayer::nextFramePlatform() {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->nextFrame();
    }
}

void VideoPlayer::previousFramePlatform() {
    if (platformHandle_) {
        static_cast<TCVideoPlayerImpl*>(platformHandle_)->previousFrame();
    }
}

// Audio access
bool VideoPlayer::hasAudioPlatform() const {
    if (platformHandle_)
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->hasAudio();
    return false;
}

uint32_t VideoPlayer::getAudioCodecPlatform() const {
    if (platformHandle_)
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->getAudioCodec();
    return 0;
}

std::vector<uint8_t> VideoPlayer::extractAudioDataPlatform() const {
    if (platformHandle_)
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->extractAudioData();
    return {};
}

int VideoPlayer::getAudioSampleRatePlatform() const {
    if (platformHandle_)
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->getAudioSampleRate();
    return 0;
}

int VideoPlayer::getAudioChannelsPlatform() const {
    if (platformHandle_)
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->getAudioChannels();
    return 0;
}

bool VideoPlayer::isUsingHwAccelPlatform() const {
    if (platformHandle_)
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->isUsingHwAccel();
    return false;
}

std::string VideoPlayer::getHwAccelNamePlatform() const {
    if (platformHandle_)
        return static_cast<TCVideoPlayerImpl*>(platformHandle_)->getHwAccelName();
    return "none";
}

// Standalone single-frame decode: own format/codec/scaler contexts, plain
// software decode (no HW device), independent of any playback instance.
//
// When `exact` is true we seek to the preceding keyframe then decode forward
// until a frame's pts reaches timeSec (the frame shown at that time). When
// false we return the first frame after the seek — the nearest keyframe at or
// before timeSec — which skips the forward decode and is faster.
static bool tcv_extract_frame_linux(const std::string& path, Pixels& outPixels,
                                    float timeSec, float* outDuration, bool exact,
                                    std::shared_ptr<internal::VideoDecodeStatus> status) {
    if (!status) status = std::make_shared<internal::VideoDecodeStatus>();
    const uint64_t previousRejections = status->rejected();
    struct Warning { internal::VideoDecodeStatus& status; ~Warning() { status.warn(); } } warning{*status};
    AVFormatContext* fmtCtx = nullptr;
    if (!internal::openVideoInput(&fmtCtx, path.c_str(), *status)) return false;

    // Find the first video stream.
    int videoIdx = -1;
    for (unsigned int i = 0; i < fmtCtx->nb_streams; i++) {
        if (fmtCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO) {
            videoIdx = i;
            break;
        }
    }
    if (videoIdx < 0) {
        avformat_close_input(&fmtCtx);
        return false;
    }
    AVStream* videoStream = fmtCtx->streams[videoIdx];

    // Duration (seconds) for the optional out-param + clamping.
    double duration = 0.0;
    if (fmtCtx->duration > 0)
        duration = fmtCtx->duration / (double)AV_TIME_BASE;
    else if (videoStream->duration > 0)
        duration = videoStream->duration * av_q2d(videoStream->time_base);

    // Clamp requested time to valid range (mirrors the macOS behavior).
    if (duration > 0.0 && timeSec > duration) timeSec = (float)(duration * 0.1);
    if (timeSec < 0) timeSec = 0;

    // Open the video decoder (software).
    AVCodecParameters* par = videoStream->codecpar;
    size_t frameBytes = 0;
    if (!internal::VideoDecodeLimits::rgba(par->width, par->height, frameBytes)) {
        status->reject(frameBytes, 0);
        avformat_close_input(&fmtCtx); return false;
    }
    const AVCodec* codec = avcodec_find_decoder(par->codec_id);
    if (!codec) {
        avformat_close_input(&fmtCtx);
        return false;
    }
    AVCodecContext* codecCtx = avcodec_alloc_context3(codec);
    if (!codecCtx || avcodec_parameters_to_context(codecCtx, par) < 0) {
        avcodec_free_context(&codecCtx); avformat_close_input(&fmtCtx); return false;
    }
    internal::configureVideoCodec(codecCtx, 0);
    if (avcodec_open2(codecCtx, codec, nullptr) < 0 || status->rejected() != previousRejections) {
        avcodec_free_context(&codecCtx);
        avformat_close_input(&fmtCtx);
        return false;
    }

    // Seek to the nearest keyframe at or before the requested time.
    if (timeSec > 0.0f) {
        int64_t ts = (int64_t)(timeSec / av_q2d(videoStream->time_base));
        av_seek_frame(fmtCtx, videoIdx, ts, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(codecCtx);
    }

    // Returns true once `frame` holds the frame we want to keep: for keyframe
    // mode that is the first decoded frame, for exact mode the first frame at
    // or after timeSec (frames before it are decoded then overwritten).
    const double tb = av_q2d(videoStream->time_base);
    auto isTargetFrame = [&](AVFrame* f) -> bool {
        if (!exact) return true;
        int64_t pts = (f->best_effort_timestamp != AV_NOPTS_VALUE)
                          ? f->best_effort_timestamp
                          : f->pts;
        double ftime = (pts == AV_NOPTS_VALUE) ? 0.0 : pts * tb;
        return ftime >= (double)timeSec;
    };

    // Decode forward until we reach the target frame (or exhaust the stream).
    AVFrame* frame = av_frame_alloc();
    AVPacket* pkt  = av_packet_alloc();
    if (!frame || !pkt) {
        av_frame_free(&frame); av_packet_free(&pkt); avcodec_free_context(&codecCtx);
        avformat_close_input(&fmtCtx); return false;
    }
    auto cleanup = [&] {
        av_frame_free(&frame);
        av_packet_free(&pkt);
        avcodec_free_context(&codecCtx);
        avformat_close_input(&fmtCtx);
    };
    bool got = false, reached = false, eof = false;
    while (!reached) {
        const int readResult = av_read_frame(fmtCtx, pkt);
        if (readResult == AVERROR_EOF) { eof = true; break; }
        if (readResult < 0) { cleanup(); return false; }
        if (pkt->size < 0 || size_t(pkt->size) > internal::VideoDecodeLimits::inputBytes) {
            status->reject(pkt->size < 0 ? 0 : size_t(pkt->size), internal::VideoDecodeLimits::inputBytes);
            cleanup(); return false;
        }
        if (pkt->stream_index == videoIdx) {
            const int sendResult = avcodec_send_packet(codecCtx, pkt);
            if (status->rejected() != previousRejections) { cleanup(); return false; }
            // Keep the existing recovery for ordinary invalid packets. An
            // packet rejection is terminal even if the codec recovers.
            int receiveResult = 0;
            while (sendResult == 0 && (receiveResult = avcodec_receive_frame(codecCtx, frame)) == 0) {
                if (status->rejected() != previousRejections || !internal::validVideoFrame(frame, *status)) {
                    cleanup(); return false;
                }
                got = true;
                if (isTargetFrame(frame)) { reached = true; break; }
            }
            if (sendResult == AVERROR(ENOMEM) || receiveResult == AVERROR(ENOMEM) ||
                status->rejected() != previousRejections) { cleanup(); return false; }
        }
        av_packet_unref(pkt);
    }
    // Only ordinary EOF permits delayed pictures to be drained. Rejection
    // and read failures return through cleanup without publishing one.
    if (eof) {
        const int sendResult = avcodec_send_packet(codecCtx, nullptr);
        if (sendResult < 0 || status->rejected() != previousRejections) { cleanup(); return false; }
        int receiveResult;
        while ((receiveResult = avcodec_receive_frame(codecCtx, frame)) == 0) {
            if (status->rejected() != previousRejections || !internal::validVideoFrame(frame, *status)) {
                cleanup(); return false;
            }
            got = true;
            if (isTargetFrame(frame)) { reached = true; break; }
        }
        if (status->rejected() != previousRejections ||
            (!reached && receiveResult != AVERROR_EOF && receiveResult != AVERROR(EAGAIN))) {
            cleanup(); return false;
        }
    }

    bool ok = false;
    if (got && internal::validVideoFrame(frame, *status)) {
        int w = frame->width, h = frame->height;
        // Publish only after the complete conversion succeeds.
        Pixels decoded;
        SwsContext* sws = sws_getContext(
            w, h, (AVPixelFormat)frame->format,
            w, h, AV_PIX_FMT_RGBA,
            SWS_BILINEAR, nullptr, nullptr, nullptr
        );
        if (sws) {
            try { decoded.allocate(w, h, 4); }
            catch (const std::bad_alloc&) {
                status->reject(size_t(w) * h * 4, 0);
                cleanup(); sws_freeContext(sws); return false;
            }
            uint8_t* dstData[4]   = { decoded.getData(), nullptr, nullptr, nullptr };
            int      dstStride[4] = { w * 4, 0, 0, 0 };
            if (decoded.getData()) ok = sws_scale(sws, frame->data, frame->linesize, 0, h, dstData, dstStride) == h;
            sws_freeContext(sws);
            if (ok) {
                const auto rotation = internal::videoStreamRotation(fmtCtx->streams[videoIdx]);
                if (rotation.active()) {
                    int outputWidth = w, outputHeight = h;
                    rotation.size(outputWidth, outputHeight);
                    Pixels rotated;
                    try { rotated.allocate(outputWidth, outputHeight, 4); }
                    catch (const std::bad_alloc&) {
                        status->reject(size_t(w) * h * 4, 0);
                        cleanup(); return false;
                    }
                    if (!rotated.getData()) { cleanup(); return false; }
                    rotation.apply(decoded.getData(), rotated.getData(), w, h);
                    decoded = std::move(rotated);
                }
                outPixels = std::move(decoded);
            }
        }
    }

    cleanup();
    if (ok && outDuration) *outDuration = (float)duration;
    return ok;
}

bool VideoPlayer::extractFramePlatform(const fs::path& path, Pixels& outPixels,
                                       float timeSec, float* outDuration, std::shared_ptr<internal::VideoDecodeStatus> status) {
    return tcv_extract_frame_linux(internal::pathToUtf8(path), outPixels, timeSec, outDuration, /*exact=*/true, status);
}

bool VideoPlayer::extractKeyFramePlatform(const fs::path& path, Pixels& outPixels,
                                          float timeSec, float* outDuration, std::shared_ptr<internal::VideoDecodeStatus> status) {
    if (!status) status = std::make_shared<internal::VideoDecodeStatus>();
    const uint64_t previousRejections = status->rejected();
    std::string p = internal::pathToUtf8(path);
    if (tcv_extract_frame_linux(p, outPixels, timeSec, outDuration, /*exact=*/false, status)) {
        return true;
    }
    // No keyframe reachable — fall back to an exact decode.
    if (status->rejected() != previousRejections) return false;
    return tcv_extract_frame_linux(p, outPixels, timeSec, outDuration, /*exact=*/true, status);
}

} // namespace trussc

#endif // __linux__
