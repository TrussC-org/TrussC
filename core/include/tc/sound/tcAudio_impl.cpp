// =============================================================================
// tcAudio implementation
// Sound playback, microphone input, and file decoding via miniaudio
//
// Why miniaudio instead of sokol_audio:
// - sokol_audio is playback-only (no microphone/capture support)
// - miniaudio configures AAudio properly on Android (usage, content type),
//   while sokol_audio's minimal AAudio init can fail to produce audible output
// - miniaudio provides device enumeration and format conversion
//
// Decoder configuration:
// - MA_NO_DECODING is intentionally NOT set: ma_decoder (WAV/MP3/FLAC) is used
//   by tcSound_impl.cpp to decode static asset files
// - MA_NO_ENCODING: we don't write audio files
// - MA_NO_GENERATION: TrussC has its own generators (sine/square/noise/etc)
//
// AAC remains platform-specific (AudioToolbox / GStreamer / MediaCodec) for
// best platform-native quality; OGG Vorbis stays on stb_vorbis because
// miniaudio does not bundle a Vorbis decoder.
// =============================================================================

#define MA_NO_ENCODING
#define MA_NO_GENERATION
// Use the WAV field's full range instead of dr_wav's default rate policy.
// <cstdint> first: on MSVC nothing in this TU declares UINT32_MAX before miniaudio.
#include <cstdint>
#include "tc/utils/tcThreadName.h"
#define MA_DR_WAV_MAX_SAMPLE_RATE UINT32_MAX
#define MINIAUDIO_IMPLEMENTATION
#include "tc/sound/tcAudioDeviceInternal.h"
#ifdef _WIN32
#include <windows.h>
#endif

#include "tc/sound/tcSound.h"
#include "tc/sound/internal/tcAudioDecode.h"

#include "tc/sound/tcMicInputInternal.h"
#include "tc/utils/tcFile.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#if defined(__linux__) && !defined(__ANDROID__)
#include "tc/sound/internal/tcFFmpegAudio.h"
#endif

namespace trussc {

namespace {
// Main thread only: backend request used to open the persistent context.
AudioBackend g_engineBackendRequested = AudioBackend::Default;

std::atomic<int> g_audioDeviceFault{0};

// Set by internal::setAudioRecorderCaptureHookForTests(); nullptr normally.
std::atomic<void (*)(int)> g_recorderCaptureHook{nullptr};
std::atomic<void (*)(int)> g_screenRecorderCaptureHook{nullptr};

// Set by internal::setStreamFaultForTests(): an internal::StreamFaultForTests
// value; None normally.
std::atomic<int> g_streamFault{0};

// StreamFaultForTests::MixerLags: the mixer has read a ring's write position
// with a seek pending, which releases the worker.
std::atomic<bool> g_mixerLagReleased{false};

// Read by internal::lastStreamSeekPointsForTests(): the seek points of the
// stream decoder opened last.
std::atomic<uint32_t> g_lastStreamSeekPoints{0};
std::atomic<uint64_t> g_streamMp3Scans{0};
std::atomic<uint64_t> g_streamMp3TableBuilds{0};

// Read by internal::streamWorkerPassesForTests(): the StreamWorker's passes.
std::atomic<uint64_t> g_streamWorkerPasses{0};

// Open a ma_decoder from a path. Wide entry point on Windows so non-ASCII
// paths survive (same helper as tcSound_impl.cpp).
ma_result maDecoderInitPathA(const fs::path& path,
                             const ma_decoder_config* cfg, ma_decoder* dec) {
#ifdef _WIN32
    const ma_result r = ma_decoder_init_file_w(path.c_str(), cfg, dec);
#else
    const ma_result r = ma_decoder_init_file(path.c_str(), cfg, dec);
#endif
    // Count automatic table generation too, so the regression test catches
    // a nonzero seekPointCount accidentally returning to the play path.
    if (r == MA_SUCCESS && cfg->seekPointCount != 0 &&
            dec->pBackendVTable == &g_ma_decoding_backend_vtable_mp3) {
        g_streamMp3TableBuilds.fetch_add(1, std::memory_order_relaxed);
    }
    return r;
}

// All streaming length queries use this seam, including non-MP3 decoders.
ma_uint64 streamDecoderLength(ma_decoder& decoder, bool nativeRate = false) {
    const bool mp3 = decoder.pBackendVTable == &g_ma_decoding_backend_vtable_mp3;
    if (mp3) g_streamMp3Scans.fetch_add(1, std::memory_order_relaxed);
    ma_uint64 frames = 0;
    if (nativeRate) {
        ma_data_source_get_length_in_pcm_frames(decoder.pBackend, &frames);
    } else {
        ma_decoder_get_length_in_pcm_frames(&decoder, &frames);
    }
    return frames;
}

// ma_context_init with miniaudio's default backend order for the platform,
// or only the explicitly requested backend (no fallback).
ma_result initContext(ma_context* ctx, bool probe = false,
                      AudioBackend backend = AudioBackend::Default) {
    ma_context_config cfg = ma_context_config_init();
    // The iOS session is shared with video playback too. Core may activate
    // it, but releasing an audio context must never deactivate it.
    cfg.coreaudio.noAudioSessionDeactivate = MA_TRUE;
    if (probe) {
        // Enumeration only observes the iOS session, including on uninit.
        cfg.coreaudio.sessionCategory = ma_ios_session_category_none;
        cfg.coreaudio.noAudioSessionActivate = MA_TRUE;
    }
    if (backend != AudioBackend::Default) {
        const ma_backend requested = internal::audioBackendToMA(backend);
        return ma_context_init(&requested, 1, &cfg, ctx);
    }
    return ma_context_init(NULL, 0, &cfg, ctx);
}
} // namespace

namespace internal {
void applyAudioOutputPolicy(ma_device_config& config, const AudioSettings& settings) {
    config.performanceProfile = settings.performanceProfile == AudioPerformanceProfile::Conservative
        ? ma_performance_profile_conservative : ma_performance_profile_low_latency;
    config.aaudio.contentType = settings.contentType == AudioContentType::Music
        ? ma_aaudio_content_type_music : ma_aaudio_content_type_default;
}

bool shouldReapplyProfileAfterReroute(ma_device_notification_type type,
                                    AudioPerformanceProfile profile, bool openedDefault) {
    return type == ma_device_notification_type_rerouted
        && profile == AudioPerformanceProfile::Conservative && openedDefault;
}

ma_backend audioBackendToMA(AudioBackend backend) {
    switch (backend) {
        case AudioBackend::Null: return ma_backend_null;
        case AudioBackend::WASAPI: return ma_backend_wasapi;
        case AudioBackend::DirectSound: return ma_backend_dsound;
        case AudioBackend::WinMM: return ma_backend_winmm;
        case AudioBackend::CoreAudio: return ma_backend_coreaudio;
        case AudioBackend::PulseAudio: return ma_backend_pulseaudio;
        case AudioBackend::ALSA: return ma_backend_alsa;
        case AudioBackend::JACK: return ma_backend_jack;
        case AudioBackend::AAudio: return ma_backend_aaudio;
        case AudioBackend::OpenSLES: return ma_backend_opensl;
        case AudioBackend::WebAudio: return ma_backend_webaudio;
        default: return ma_backend_custom; // Default is handled by initContext.
    }
}
AudioBackend audioBackendFromMA(ma_backend backend) {
    switch (backend) {
        case ma_backend_null: return AudioBackend::Null;
        case ma_backend_wasapi: return AudioBackend::WASAPI;
        case ma_backend_dsound: return AudioBackend::DirectSound;
        case ma_backend_winmm: return AudioBackend::WinMM;
        case ma_backend_coreaudio: return AudioBackend::CoreAudio;
        case ma_backend_pulseaudio: return AudioBackend::PulseAudio;
        case ma_backend_alsa: return AudioBackend::ALSA;
        case ma_backend_jack: return AudioBackend::JACK;
        case ma_backend_aaudio: return AudioBackend::AAudio;
        case ma_backend_opensl: return AudioBackend::OpenSLES;
        case ma_backend_webaudio: return AudioBackend::WebAudio;
        default: return AudioBackend::Default;
    }
}
std::string audioDeviceUniqueId(ma_backend backend, const ma_device_id& id) {
    switch (backend) {
        case ma_backend_wasapi:
#ifdef _WIN32
            return pathToUtf8(fs::path(id.wasapi));
#else
            return {}; // WASAPI is unavailable outside Windows.
#endif
        case ma_backend_dsound: {
            static constexpr char digits[] = "0123456789abcdef";
            std::string guid;
            for (auto byte : id.dsound) {
                guid += digits[byte >> 4];
                guid += digits[byte & 15];
            }
            return guid;
        }
        case ma_backend_winmm: return std::to_string(id.winmm);
        case ma_backend_coreaudio: return id.coreaudio;
        case ma_backend_pulseaudio: return id.pulse;
        case ma_backend_alsa: return id.alsa;
        case ma_backend_jack: return std::to_string(id.jack);
        case ma_backend_aaudio: return std::to_string(id.aaudio);
        case ma_backend_opensl: return std::to_string(id.opensl);
        case ma_backend_webaudio: return id.webaudio;
        case ma_backend_sndio: return id.sndio;
        case ma_backend_audio4: return id.audio4;
        case ma_backend_oss: return id.oss;
        case ma_backend_null: return std::to_string(id.nullbackend);
        default: return {};
    }
}
AudioDeviceInfo audioDeviceInfo(ma_backend backend, const ma_device_info& info) {
    AudioDeviceInfo result;
    result.name = info.name;
    result.isDefault = info.isDefault != 0;
    result.uniqueId = audioDeviceUniqueId(backend, info.id);
    result.backend = audioBackendFromMA(backend);
    for (ma_uint32 i = 0; i < info.nativeDataFormatCount; ++i) {
        const auto& format = info.nativeDataFormats[i];
        result.channels = std::max(result.channels, static_cast<int>(format.channels));
        if (format.sampleRate != 0)
            result.sampleRates.push_back(static_cast<int>(format.sampleRate));
    }
    std::sort(result.sampleRates.begin(), result.sampleRates.end());
    result.sampleRates.erase(std::unique(result.sampleRates.begin(), result.sampleRates.end()),
                             result.sampleRates.end());
    return result;
}
bool findAudioDevice(ma_context* context, ma_device_type direction,
                     const AudioDeviceInfo* device, const std::string& name,
                     ma_device_id& selectedID) {
    if (device && (device->uniqueId.empty() || device->backend != audioBackendFromMA(context->backend)))
        return false;
    ma_device_info* infos = nullptr;
    ma_uint32 count = 0;
    const auto status = direction == ma_device_type_playback
        ? ma_context_get_devices(context, &infos, &count, nullptr, nullptr)
        : ma_context_get_devices(context, nullptr, nullptr, &infos, &count);
    if (status != MA_SUCCESS) return false;
    for (ma_uint32 i = 0; i < count; ++i) {
        if (device ? device->uniqueId == audioDeviceUniqueId(context->backend, infos[i].id)
                   : name == infos[i].name) {
            selectedID = infos[i].id;
            return true;
        }
    }
    return false;
}
bool openedDeviceIsDefault(const ma_device_id* selectedID,
                           const ma_device_info* infos, ma_uint32 count) {
    // Some backends leave playback.id zeroed when opening the default.
    if (!selectedID) return true;
    for (ma_uint32 i = 0; i < count; ++i) {
        if (std::memcmp(&infos[i].id, selectedID, sizeof(ma_device_id)) == 0) {
            return infos[i].isDefault != 0;
        }
    }
    return false;
}

void setAudioDeviceFaultForTests(AudioDeviceFaultForTests fault) {
    g_audioDeviceFault.store((int)fault, std::memory_order_relaxed);
}

void setScreenRecorderCaptureHookForTests(void (*hook)(int frames)) {
    g_screenRecorderCaptureHook.store(hook, std::memory_order_release);
}

void runScreenRecorderCaptureHookForTests(int frames) {
    if (auto hook = g_screenRecorderCaptureHook.load(std::memory_order_acquire)) hook(frames);
}

namespace {
std::atomic<void (*)()> soundStartHook{nullptr};
}
void setSoundStartHookForTests(void (*hook)()) {
    soundStartHook.store(hook, std::memory_order_release);
}
void runSoundStartHookForTests() {
    if (auto hook = soundStartHook.load(std::memory_order_acquire)) hook();
}

void setAudioRecorderCaptureHookForTests(void (*hook)(int frames)) {
    g_recorderCaptureHook.store(hook, std::memory_order_release);
}

void runAudioRecorderCaptureHookForTests(int frames) {
    // Audio thread, once per captured buffer: one load when unset.
    if (auto hook = g_recorderCaptureHook.load(std::memory_order_acquire)) hook(frames);
}

void setStreamFaultForTests(StreamFaultForTests fault) {
    g_mixerLagReleased.store(false, std::memory_order_relaxed);
    g_streamFault.store((int)fault, std::memory_order_relaxed);
}

uint32_t lastStreamSeekPointsForTests() {
    return g_lastStreamSeekPoints.load(std::memory_order_relaxed);
}

uint64_t streamMp3ScansForTests() {
    return g_streamMp3Scans.load(std::memory_order_relaxed);
}

uint64_t streamMp3TableBuildsForTests() {
    return g_streamMp3TableBuilds.load(std::memory_order_relaxed);
}

uint64_t streamWorkerPassesForTests() {
    return g_streamWorkerPasses.load(std::memory_order_relaxed);
}
} // namespace internal

// =============================================================================
// Engine diagnostics
//
// Counters and meters behind AudioEngine::getStats() / tc_get_audio_state.
// The audio thread only touches atomics and the accumulators it owns; it
// never logs, locks or allocates here. Plays dropped off the main thread,
// and repeats inside the rate limit, reach the log through
// reportDiagnostics(), which the app loop runs on the main thread every
// frame (pumpAudioDiagnostics()). Log lines about one drop reason are at
// least kReportInterval apart; the ones in between are summed into the next
// line, so a sound that keeps hitting the voice limit cannot flood a log
// file.
// =============================================================================

namespace internal {

struct AudioDiagnostics {
    static constexpr int kDropReasons = 4;   // AudioEngine::DropReason values
    static constexpr std::chrono::seconds kReportInterval{2};

    // --- any thread (play() can be called off the main thread) ---
    std::atomic<uint64_t> dropped[kDropReasons]{};
    std::atomic<uint64_t> unreportedDrops[kDropReasons]{};  // counted, not logged yet

    // --- written by the audio thread, read anywhere ---
    std::atomic<uint64_t> clippedSamples{0};
    std::atomic<float>    peak{0.0f};
    std::atomic<float>    rms{0.0f};
    std::atomic<float>    cpuUsage{0.0f};
    std::atomic<float>    cpuUsagePeak{0.0f};
    std::atomic<uint64_t> underrunFrames{0};
    std::atomic<uint64_t> unreportedUnderruns{0};
    std::atomic<uint64_t> voicesStoppedByReinit{0};
    // Steady-clock nanoseconds, anchored before the device starts and
    // updated only when a mix callback has finished. Readers need no lock.
    std::atomic<int64_t> lastCallbackFinished{0};
    std::atomic<int64_t> stallTimeout{250000000};
    std::atomic<bool> running{false};
    // One atomic snapshot: reason (8 bits), backend id + 1 (8 bits; 0 = none),
    // and signed ma_result (upper 32 bits). No allocation or lock in getStats().
    std::atomic<uint64_t> initFailure{0};

    void recordInitFailure(AudioInitFailure reason, ma_result result,
                           int backend, const std::string& device) {
        initFailureDevice = device;
        initFailure.store((uint64_t)(uint32_t)result << 32
                          | (uint64_t)(backend + 1) << 8 | (uint64_t)reason,
                          std::memory_order_relaxed);
    }

    // --- audio thread only (reset while no device runs): meter / load windows ---
    float    winPeak = 0.0f;
    double   winSumSq = 0.0;
    uint64_t winSamples = 0;     // frames * channels in the meter window
    uint64_t winFrames = 0;
    double   loadBusy = 0.0;     // seconds spent mixing in the load window
    double   loadAudio = 0.0;    // seconds of audio produced in the load window
    float    loadWinMax = 0.0f;

    // --- main thread only: report state ---
    std::chrono::steady_clock::time_point lastDropLog[kDropReasons]{};
    std::chrono::steady_clock::time_point lastUnderrunLog{};
    std::chrono::steady_clock::time_point lastStallLog{};
    bool wasStalled = false;
    uint64_t unreportedStalls = 0;
    bool     deviceIsDefault = false;   // set by init()

    // --- device loss (see AudioDeviceLoss) ---
    // A stop the notification thread saw, not yet delivered as onDisconnect.
    // Cleared by deliver() (which fires) and by init() / shutdown() after they
    // release the device, so the stop that releasing causes is dropped, and so
    // is a loss the app has already reopened or closed.
    std::atomic<bool> lossPending{false};
    // Android: a reroute reopened the default device with LowLatency and the
    // reapply slot is queued. Cleared like lossPending, so a queued reapply
    // never undoes an init() or shutdown() the app made after the reroute.
    std::atomic<bool> reroutePending{false};
    // The device was explicitly selected (by object or name), rather than as
    // the system default. Only such a device reports a loss. init() sets it
    // before the device exists; the notification thread reads it.
    std::atomic<bool> openedByName{false};
    std::string initFailureDevice;      // main thread only

    AudioDiagnostics() {
        // "Long ago", so the first report of each reason goes out at once
        // (steady_clock's epoch is not guaranteed to be far in the past).
        const auto longAgo = std::chrono::steady_clock::now() - kReportInterval;
        for (auto& t : lastDropLog) t = longAgo;
        lastUnderrunLog = lastStallLog = longAgo;
    }

    static int64_t clockNow() {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    bool isStalled() const {
        return running.load(std::memory_order_acquire)
            && clockNow() - lastCallbackFinished.load(std::memory_order_relaxed)
                >= stallTimeout.load(std::memory_order_relaxed);
    }
};

} // namespace internal

using internal::AudioDiagnostics;

namespace {

// Module name and summary text per AudioEngine::DropReason, by its index
// (PolyphonyLimit, StreamLimit, DecoderError, NotRunning).
const char* dropModule(int reason) {
    return (reason == 1 || reason == 2) ? "SoundStream" : "AudioEngine";
}

const char* dropReasonText(int reason) {
    switch (reason) {
        case 0: return "every playback slot busy (raise AudioSettings::maxPolyphony)";
        case 1: return "a SoundStream reached its maxPolyphony (copies of a streamed Sound share it)";
        case 2: return "a stream's file could not be reopened for a new playback";
        case 3: return "no output device running";
    }
    return "unknown";
}

// "path/to/file.wav", or a note that the source has no file behind it.
std::string sourceLabel(const SoundSource* source) {
    if (!source) return "(no source)";
    const fs::path p = (source->kind() == SoundSource::Stream)
        ? static_cast<const SoundStream*>(source)->getPath()
        : static_cast<const SoundBuffer*>(source)->getPath();
    return p.empty() ? std::string("a generated / in-memory buffer")
                     : internal::pathToDisplayUtf8(p);
}

} // namespace

AudioEngine::AudioEngine()
    : diag_(std::make_unique<AudioDiagnostics>()) {}

internal::AudioOutputSnapshot internal::AudioAnalysisAccess::snapshot(AudioEngine& engine, size_t frames) {
    std::unique_lock<std::mutex> lock(engine.analysisMutex_);
    if (!engine.analysisRing_) return {};
    return engine.analysisRing_->snapshot(frames);
}

size_t AudioEngine::getAnalysisBuffer(float* outBuffer, size_t numSamples) {
    if (!initialized_ || !outBuffer || numSamples == 0) return 0;
    numSamples = std::min(numSamples, size_t(ANALYSIS_BUFFER_SIZE));
    // Callable from any thread: the lock covers analysisCopy_ as well as the
    // ring. Only readers and init() take it, never the audio callback.
    std::lock_guard<std::mutex> lock(analysisMutex_);
    const auto data = analysisRing_ ? analysisRing_->snapshot(numSamples) : internal::AudioOutputSnapshot{};
    if (data.channels) {
        const size_t count = data.samples.size() / data.channels;
        const size_t padding = ANALYSIS_BUFFER_SIZE - count;
        std::fill_n(analysisCopy_, padding, 0.0f);
        for (size_t f = 0; f < count; ++f) {
            const float* frame = &data.samples[f * data.channels];
            analysisCopy_[padding + f] = data.channels > 1 ? (frame[0] + frame[1]) * 0.5f : frame[0];
        }
    }
    std::copy_n(analysisCopy_ + ANALYSIS_BUFFER_SIZE - numSamples, numSamples, outBuffer);
    return numSamples;
}

AudioEngine::~AudioEngine() {
    shutdown();
}

void AudioEngine::noteDroppedPlay(DropReason reason, const SoundSource* source, int code) {
    AudioDiagnostics& d = *diag_;
    const int r = (int)reason;
    d.dropped[r].fetch_add(1, std::memory_order_relaxed);

    // Off the main thread (a worker, or an audioOut listener that calls
    // play()): only count. The main thread reports it without this thread
    // ever waiting on the logger.
    if (!isMainThread()) {
        d.unreportedDrops[r].fetch_add(1, std::memory_order_relaxed);
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (now - d.lastDropLog[r] < AudioDiagnostics::kReportInterval) {
        d.unreportedDrops[r].fetch_add(1, std::memory_order_relaxed);
        return;
    }
    d.lastDropLog[r] = now;
    const uint64_t earlier = d.unreportedDrops[r].exchange(0, std::memory_order_relaxed);

    auto line = logWarning(dropModule(r));
    switch (reason) {
        case DropReason::PolyphonyLimit:
            line << "play dropped: AudioSettings::maxPolyphony=" << maxPolyphony_
                 << " voices are already playing (" << sourceLabel(source)
                 << "). Raise the cap, set it to 0 for no cap, or stop sounds that no "
                    "longer need to play";
            break;
        case DropReason::StreamLimit:
            line << "play dropped: maxPolyphony="
                 << static_cast<const SoundStream*>(source)->getMaxPolyphony()
                 << " reached for " << sourceLabel(source)
                 << " (copies of a streamed Sound share its playback slots). Stop a previous "
                    "instance or raise maxPolyphony in loadStream()";
            break;
        case DropReason::DecoderError:
            line << "play dropped: could not reopen " << sourceLabel(source)
                 << " for a new playback (result=" << code << ")";
            break;
        case DropReason::NotRunning:
            line << "play dropped: no output device is running (" << sourceLabel(source)
                 << "); the engine failed to initialize or was shut down";
            break;
    }
    if (earlier > 0) line << " [+" << earlier << " more since the last report]";
}

void AudioEngine::meterOutput(const float* buffer, int numFrames, int numChannels) {
    AudioDiagnostics& d = *diag_;
    const int n = numFrames * numChannels;
    float    blockPeak = 0.0f;
    double   sumSq = 0.0;
    uint64_t clipped = 0;
    for (int i = 0; i < n; ++i) {
        const float s = buffer[i];
        const float mag = std::fabs(s);
        if (mag > blockPeak) blockPeak = mag;
        if (mag > 1.0f) ++clipped;
        sumSq += (double)s * (double)s;
    }
    if (clipped > 0) d.clippedSamples.fetch_add(clipped, std::memory_order_relaxed);

    // Publish peak / RMS once per ~100 ms of audio.
    if (blockPeak > d.winPeak) d.winPeak = blockPeak;
    d.winSumSq   += sumSq;
    d.winSamples += (uint64_t)n;
    d.winFrames  += (uint64_t)numFrames;
    const uint64_t rate = (uint64_t)(sampleRate_ > 0 ? sampleRate_ : DEFAULT_SAMPLE_RATE);
    if (d.winFrames * 10 >= rate) {
        d.peak.store(d.winPeak, std::memory_order_relaxed);
        d.rms.store(d.winSamples > 0 ? (float)std::sqrt(d.winSumSq / (double)d.winSamples) : 0.0f,
                    std::memory_order_relaxed);
        d.winPeak = 0.0f;
        d.winSumSq = 0.0;
        d.winSamples = 0;
        d.winFrames = 0;
    }
}

void AudioEngine::reportDiagnostics(bool force) {
    AudioDiagnostics& d = *diag_;
    const auto now = std::chrono::steady_clock::now();

    const bool stalled = d.isStalled();
    if (stalled && !d.wasStalled) ++d.unreportedStalls;
    d.wasStalled = stalled;
    if (d.unreportedStalls && (force || now - d.lastStallLog >= AudioDiagnostics::kReportInterval)) {
        logWarning("AudioEngine") << d.unreportedStalls
            << " audio stall(s) since the last report: no callback finished for 250 ms or 4 periods";
        d.unreportedStalls = 0;
        d.lastStallLog = now;
    }
    auto reportCount = [&](std::atomic<uint64_t>& pending,
                           std::chrono::steady_clock::time_point& last,
                           const char* module, const char* text) {
        if (!pending.load(std::memory_order_relaxed)
            || (!force && now - last < AudioDiagnostics::kReportInterval)) return;
        const uint64_t n = pending.exchange(0, std::memory_order_relaxed);
        if (!n) return;
        last = now;
        logWarning(module) << n << text;
    };
    reportCount(d.unreportedUnderruns, d.lastUnderrunLog, "SoundStream",
                " stream underrun frames since the last report (decoder fell behind)");

    for (int r = 0; r < AudioDiagnostics::kDropReasons; ++r) {
        if (d.unreportedDrops[r].load(std::memory_order_relaxed) == 0) continue;
        if (!force && now - d.lastDropLog[r] < AudioDiagnostics::kReportInterval) continue;
        const uint64_t n = d.unreportedDrops[r].exchange(0, std::memory_order_relaxed);
        if (n == 0) continue;
        d.lastDropLog[r] = now;
        logWarning(dropModule(r)) << n << (n == 1 ? " play" : " plays")
                                  << " dropped since the last report: " << dropReasonText(r);
    }
}

void AudioEngine::resetMeters() {
    AudioDiagnostics& d = *diag_;
    d.running.store(false, std::memory_order_release);
    d.peak.store(0.0f, std::memory_order_relaxed);
    d.rms.store(0.0f, std::memory_order_relaxed);
    d.cpuUsage.store(0.0f, std::memory_order_relaxed);
    d.cpuUsagePeak.store(0.0f, std::memory_order_relaxed);
    d.winPeak = 0.0f;
    d.winSumSq = 0.0;
    d.winSamples = 0;
    d.winFrames = 0;
    d.loadBusy = 0.0;
    d.loadAudio = 0.0;
    d.loadWinMax = 0.0f;

    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& v : playingSounds_) {
        if (v) v->level.store(0.0f, std::memory_order_relaxed);
    }
}

AudioStats AudioEngine::getStats() const {
    const AudioDiagnostics& d = *diag_;
    auto get = [](const std::atomic<uint64_t>& a) { return a.load(std::memory_order_relaxed); };
    AudioStats s;
    const uint64_t failure = d.initFailure.load(std::memory_order_relaxed);
    s.initFailure = (AudioInitFailure)(failure & 0xff);
    s.initFailureResult = (int32_t)(failure >> 32);
    const int backend = (int)((failure >> 8) & 0xff) - 1;
    s.initFailureBackend = backend >= 0 ? ma_get_backend_name((ma_backend)backend) : "";
    s.droppedPolyphonyLimit = get(d.dropped[(int)DropReason::PolyphonyLimit]);
    s.droppedStreamLimit    = get(d.dropped[(int)DropReason::StreamLimit]);
    s.droppedDecoderError   = get(d.dropped[(int)DropReason::DecoderError]);
    s.droppedNotRunning     = get(d.dropped[(int)DropReason::NotRunning]);
    s.droppedPlays = s.droppedPolyphonyLimit + s.droppedStreamLimit
                   + s.droppedDecoderError + s.droppedNotRunning;
    s.clippedSamples = get(d.clippedSamples);
    s.underrunFrames = get(d.underrunFrames);
    s.voicesStoppedByReinit = get(d.voicesStoppedByReinit);
    s.stalled = d.isStalled();
    s.peak         = d.peak.load(std::memory_order_relaxed);
    s.rms          = d.rms.load(std::memory_order_relaxed);
    s.cpuUsage     = d.cpuUsage.load(std::memory_order_relaxed);
    s.cpuUsagePeak = d.cpuUsagePeak.load(std::memory_order_relaxed);
    if (s.stalled) s.peak = s.rms = s.cpuUsage = s.cpuUsagePeak = 0.0f;
    return s;
}

std::vector<PlayingSoundInfo> AudioEngine::getPlayingSounds() const {
    std::vector<PlayingSoundInfo> out;
    std::lock_guard<std::mutex> lock(mutex_);
    const bool stalled = diag_->isStalled();
    for (size_t i = 0; i < playingSounds_.size(); ++i) {
        const auto& v = playingSounds_[i];
        if (!v || !v->buffer || !v->playing) continue;  // paused voices keep playing = true
        const SoundSource& src = *v->buffer;
        PlayingSoundInfo info;
        info.slot      = (int)i;
        info.streaming = (src.kind() == SoundSource::Stream);
        const fs::path p = info.streaming ? static_cast<const SoundStream&>(src).getPath()
                                          : static_cast<const SoundBuffer&>(src).getPath();
        info.path     = p;  // resolved, same path as getPath() and the logs
        info.paused   = v->paused;
        info.loop     = v->loop;
        // positionF counts source frames for eager voices and, for streams,
        // frames at the voice's own position rate (the engine rate its
        // decoder outputs at, which a voice the re-init migration did not
        // rebuild keeps from before). Same rate as Sound::positionRate().
        const int rate = info.streaming ? v->positionRateHz_.load(std::memory_order_relaxed)
                                        : src.sampleRate;
        info.position = rate > 0 ? (float)(v->positionF / (double)rate) : 0.0f;
        info.duration = src.getDuration();
        info.volume   = v->volume;
        info.pan      = v->pan;
        info.speed    = v->speed;
        info.level    = (info.paused || stalled) ? 0.0f : v->level.load(std::memory_order_relaxed);
        out.push_back(std::move(info));
    }
    return out;
}

namespace internal {

void pumpAudioDiagnostics() {
    AudioEngine::getInstance().reportDiagnostics();
}

void flushAudioDiagnostics() {
    AudioEngine::getInstance().reportDiagnostics(true);
}

AudioDeviceReport audioDeviceReport(bool enumerate) {
    AudioDeviceReport r;
    AudioEngine& engine = AudioEngine::getInstance();
    r.initFailureDevice = engine.diag_->initFailureDevice;
    ma_context* ctx = static_cast<ma_context*>(engine.context_);
    if (ctx) r.backend = ma_get_backend_name(ctx->backend);

    if (engine.device_) {
        const ma_device* dev = static_cast<const ma_device*>(engine.device_);
        r.outputDevice     = dev->playback.name;
        r.outputIsDefault  = engine.diag_->deviceIsDefault;
        r.periodFrames     = (int)dev->playback.internalPeriodSizeInFrames;
        r.deviceSampleRate = (int)dev->playback.internalSampleRate;
        r.deviceChannels   = (int)dev->playback.internalChannels;
    }

    if (enumerate) {
        // Enumerate through the engine's context when it has one; otherwise
        // through a throwaway context, so asking never starts the engine.
        ma_context temp;
        bool tempInit = false;
        if (!ctx && initContext(&temp, true) == MA_SUCCESS) {
            ctx = &temp;
            tempInit = true;
            r.backend = ma_get_backend_name(temp.backend);
        }
        ma_device_info* playback = nullptr;
        ma_device_info* capture = nullptr;
        ma_uint32 playbackCount = 0;
        ma_uint32 captureCount = 0;
        if (ctx && ma_context_get_devices(ctx, &playback, &playbackCount,
                                          &capture, &captureCount) == MA_SUCCESS) {
            r.enumerated = true;
            for (ma_uint32 i = 0; i < playbackCount; ++i) {
                r.playbackDevices.push_back(audioDeviceInfo(ctx->backend, playback[i]));
            }
            for (ma_uint32 i = 0; i < captureCount; ++i) {
                r.captureDevices.push_back(audioDeviceInfo(ctx->backend, capture[i]));
            }
        }
        if (tempInit) ma_context_uninit(&temp);
    }
    return r;
}

} // namespace internal


// =============================================================================
// Streaming audio playback
//
// Each play() of a SoundStream allocates a StreamInstance: an ma_decoder
// configured to output at engine sample rate with the file's channel count
// (so the mixer can route + apply vol/pan without resampling), plus a small
// ring buffer fed by a dedicated worker thread.
//
// Ring is SPSC:
//   - producer = StreamWorker thread (writes at writeFrame_)
//   - consumer = audio callback / mixer (reads at readFrame_)
// Both indices are monotonic uint64; modulo RING_FRAMES on access. Power
// of 2 keeps the wrap to a bitwise AND.
//
// Sizing: RING_FRAMES = 16384 frames per channel at 96 kHz = ~170 ms latency
// budget. Worker polls every ~5 ms so underrun is unlikely under normal
// load. Bigger = more headroom + memory; smaller = less RAM but more
// vulnerable to long decode stalls.
//
// Seek (#280) keeps the ring SPSC: only the worker writes writeFrame, only
// the mixer writes readFrame, subFrame and the voice's positionF (besides
// play() and the re-init migration, which set up a voice the mixer does
// not run at that moment).
//   1. internal::seekVoice() stores the target, then bumps seekRequestSeq
//      (release). The request is pending while seekRequestSeq differs from
//      seekAppliedSeq.
//   2. The worker takes the latest request (once the mixer has applied the
//      previous seek), seeks the decoder and publishes where the post-seek
//      data starts: seekBaseFrame = the current writeFrame, the target and
//      the request's seq, then seekEpoch (release). Only then does it write
//      the post-seek data from that writeFrame on. Publishing first matters:
//      the mixer loads writeFrame before seekEpoch, so a writeFrame that
//      already covers post-seek data implies it also sees the new epoch,
//      and it never plays post-seek frames as if they were old ones.
//   3. The mixer, on a new epoch, sets readFrame = seekBaseFrame, subFrame
//      = 0 and positionF = target, then stores seekAppliedEpoch and
//      seekAppliedSeq (release). readFrame never moves backwards: a mixer
//      that had run past writeFrame (it can overshoot by up to ceil(speed)-1
//      frames on an underrun) keeps its readFrame, because the worker bounded
//      its writes by that value. While a request is still pending it plays
//      nothing, so a superseded position is never heard.
// =============================================================================

namespace internal {

// Immutable after load, shared by the source and every bound decoder. The
// worker can retain a decoder even after its PlayingSound releases the source.
struct Mp3StreamData {
    ma_uint64 nativeFrames = 0;
    ma_uint32 nativeRate = 0;
    std::vector<ma_dr_mp3_seek_point> seekPoints;
};

struct StreamInstance {
    // Bound (realtime): streamed file audio uses a finite ring to keep callback storage fixed. Overflow defers decoding until the mixer frees room.
    static constexpr size_t RING_FRAMES = 16384;          // power of 2
    static constexpr size_t RING_MASK   = RING_FRAMES - 1;
    static constexpr size_t CHUNK_FRAMES = 1024;
    int channels = 0; // immutable after openDecoder(), before publication
    ma_decoder decoder;
    bool decoderInitialized = false;
    std::shared_ptr<const Mp3StreamData> mp3Data;

    // Interleaved float storage, sized before registering with the worker.
    std::vector<float> ring;
    std::vector<float> scratch; // worker only; CHUNK_FRAMES * channels

    std::atomic<uint64_t> writeFrame{0};
    std::atomic<uint64_t> readFrame{0};
    std::atomic<bool>     endOfStream{false};
    std::atomic<bool>     looping{false};
    std::atomic<bool>     disposed{false};   // set by AudioEngine to retire
                                              // the instance from the worker

    // Seek protocol (see the section comment above).
    // Requester (internal::seekVoice()):
    std::atomic<double>   seekTargetFrame{0.0};   // latest requested target
    std::atomic<uint64_t> seekRequestSeq{0};      // bumped per request (release)
    // Worker -> mixer, stable until the mixer has applied them:
    std::atomic<uint64_t> seekBaseFrame{0};       // ring frame the post-seek data starts at
    std::atomic<double>   seekPublishedTarget{0.0};
    std::atomic<uint64_t> seekPublishedSeq{0};    // request this seek served
    std::atomic<uint64_t> seekEpoch{0};           // bumped after the three above (release)
    // Mixer -> worker / requester:
    std::atomic<uint64_t> seekAppliedEpoch{0};
    std::atomic<uint64_t> seekAppliedSeq{0};      // pending while != seekRequestSeq

    // Worker writes; atomic so test diagnostics can observe it safely.
    std::atomic<uint64_t> seekServedSeq{0};   // last request the worker took
    // Under the worker's mutex: whether the worker has looked at this
    // stream, and the read position it saw then (its poll interval, #550).
    bool workerSeen = false;
    uint64_t workerSeenReadFrame = 0;
    // The stream ended on an error (published with endOfStream, cleared by
    // an explicit seek request). The worker decodes nothing more for it
    // until then. The mixer ends the voice once the ring has drained,
    // including looping voices. Also set by the re-init migration before
    // registration. Atomic because the mixer reads it too (see halt()).
    std::atomic<bool> halted{false};
    // The decoder returned no frames on a non-looping stream: nothing more
    // to read until a seek request, or until the loop flag is set and the
    // worker starts the file over. Unlike endOfStream it is cleared when the
    // worker loops back, so a stream that looped after its end and then
    // stops looping is read on to its real end.
    std::atomic<bool> decoderAtEnd{false};   // worker writes; test diagnostics read

    // Under the engine lock (internal::seekVoice()): a seek on this voice
    // was refused because the length is unknown, and that was logged.
    bool unknownLengthSeekLogged = false;

    uint64_t totalFramesInFile = 0;           // decoder output (engine-rate) frames; 0 = unknown
    std::string pathUtf8;                     // for the worker's log lines

    // Sub-frame position inside the ring for setSpeed-aware linear interp.
    // Only touched by the mixer (audio callback thread) — single-writer, no
    // atomicity needed.
    double subFrame = 0.0;
    bool playbackStarted = false; // mixer only; initial/seek refill waits are not underruns

    // Open this voice's decoder for `src`, preserving its channels in f32 at the
    // engine rate `rate`, and read its length. play() and the re-init
    // migration, on the caller's thread.
    //
    // MP3 length and seek points are prepared once by loadStream(). Binding
    // them here does not scan the file, including during a rate migration.
    ma_result openDecoder(const SoundStream& src, ma_uint32 rate) {
        ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32, (ma_uint32)src.channels, rate);
        cfg.encodingFormat = (ma_encoding_format)src.encodingFormatHint_;
        auto* backend = static_cast<ma_decoding_backend_vtable*>(src.customBackend_);
        if (backend) { cfg.ppCustomBackendVTables = &backend; cfg.customBackendCount = 1; }
        cfg.seekPointCount = 0;
        const ma_result r = maDecoderInitPathA(src.path_, &cfg, &decoder);
        if (r != MA_SUCCESS) return r;
        decoderInitialized = true;
        channels = (int)decoder.outputChannels;
        size_t ringSamples = 0;
        if (!interleavedSampleCount(RING_FRAMES, channels, ring.max_size(), ringSamples)) {
            return MA_OUT_OF_MEMORY;
        }
        try {
            ring.resize(ringSamples, 0.0f);
            scratch.resize(CHUNK_FRAMES * (size_t)channels);
        } catch (const std::bad_alloc&) {
            return MA_OUT_OF_MEMORY;
        }
        uint32_t seekPoints = 0;
        if (decoder.pBackendVTable == &g_ma_decoding_backend_vtable_mp3 && decoder.pBackend) {
            mp3Data = src.mp3Data_;
            if (!mp3Data) return MA_INVALID_DATA;
            auto* mp3 = static_cast<ma_mp3*>(decoder.pBackend);
            seekPoints = (ma_uint32)mp3Data->seekPoints.size();
            // dr_mp3's binding API is non-const, but only reads the table.
            // Leave ma_mp3::pSeekPoints null: ma_mp3_uninit frees that field.
            if (!ma_dr_mp3_bind_seek_table(&mp3->dr, seekPoints,
                    const_cast<ma_dr_mp3_seek_point*>(mp3Data->seekPoints.data()))) {
                return MA_ERROR;
            }
            totalFramesInFile = ma_calculate_frame_count_after_resampling(
                rate, mp3Data->nativeRate, mp3Data->nativeFrames);
        } else {
            totalFramesInFile = streamDecoderLength(decoder);
        }
        g_lastStreamSeekPoints.store(seekPoints, std::memory_order_relaxed);
        pathUtf8 = internal::pathToDisplayUtf8(src.path_);
        return MA_SUCCESS;
    }

    // Sound::setCurrentTime() clamps to the float getDuration(), which on a
    // file of ~17 minutes or more can land a few frames past the last one;
    // dr_mp3 fails a seek past the end. Clamp to the last frame when the
    // length is known. The worker and the re-init migration.
    double clampSeekTarget(double target) const {
        if (totalFramesInFile > 0 && target > (double)(totalFramesInFile - 1)) {
            return (double)(totalFramesInFile - 1);
        }
        return target;
    }

    // Seek the decoder, with the test fault applied. The worker, and the
    // re-init migration before it registers the instance.
    ma_result seekDecoder(uint64_t frame) {
        if (g_streamFault.load(std::memory_order_relaxed)
                == (int)internal::StreamFaultForTests::SeekFails) {
            return MA_IO_ERROR;
        }
        return ma_decoder_seek_to_pcm_frame(&decoder, frame);
    }

    // The stream cannot go on: the worker decodes nothing more for it until
    // the next seek request. The mixer drains what the ring holds; then a
    // voice ends, whether looping or not.
    // Logged as an error once per halt: the audio stops for a reason the
    // app cannot see otherwise. The worker, or the re-init migration before
    // it registers the instance. endOfStream publishes halted to the mixer.
    void halt(const std::string& why) {
        halted.store(true, std::memory_order_relaxed);
        endOfStream.store(true, std::memory_order_release);
        logError("SoundStream") << pathUtf8 << ": " << why << "; the stream ends here";
    }

    // One seek point per second of audio, at least 1, at most 1024 (see
    // loadStream()).
    static ma_uint32 mp3SeekPointCount(float durationSec) {
        constexpr ma_uint32 kMax = 1024;
        if (!(durationSec > 1.0f)) return 1;
        if (durationSec >= (float)kMax) return kMax;
        return (ma_uint32)std::ceil(durationSec);
    }

    ~StreamInstance() {
        if (decoderInitialized) {
            ma_decoder_uninit(&decoder);
            decoderInitialized = false;
        }
    }

    // Frames available for read (monotonic, never overflows in practice
    // — uint64 at 96 kHz lasts ~6 million years).
    // Worker side. Acquire on readFrame: the mixer's reads of the slots it
    // released happen before the worker overwrites them.
    uint64_t available() const {
        return writeFrame.load(std::memory_order_relaxed)
             - readFrame.load(std::memory_order_acquire);
    }
    uint64_t space() const { return RING_FRAMES - available(); }
};

} // namespace internal

#if defined(_WIN32) && !defined(CREATE_WAITABLE_TIMER_HIGH_RESOLUTION)
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002   // Windows SDK 10.0.17134+
#endif

// Implementation detail: the rest of this TU refers to StreamInstance
// unqualified. (This is a .cpp, not a public header.)
using internal::StreamInstance;

// ---------------------------------------------------------------------------
// StreamWorker — single thread + condition variable; refills any registered
// StreamInstance whose ring has room for another chunk, and serves seek
// requests (#280).
//
// It sleeps while there is no such work (#447): its wait ends on stop, when
// some stream needs work (hasWork()), or after the poll interval, and it
// runs a pass at every timeout too. The poll is 5 ms while a stream is live
// (the mixer drained a ring, or a seek was pending, within the last
// kIdleAfter), so a refill is never more than 5 ms late, and 50 ms
// otherwise (#550), so an idle app does not wake the worker 200 times a
// second. A registration, a seek request and stop() notify it. The mixer
// notifies it once per seek it applies (the ring then turns from full of
// old data to empty at once, and the worker can only write the new data
// after that), when a callback takes a ring below half full, and when it
// drains a ring while the worker is on its idle poll (a voice that starts,
// resumes or leaves speed 0); that wait also ends when it sees a ring
// drained. It does not notify at each refill threshold: a ring that is due
// a refill (room for 1024 frames of 16384) still holds ~320 ms at 48 kHz,
// so the timeout picks it up in time. A disposed stream leaves the list at
// the worker's next look.
//
// On Windows the timed wait is a high-resolution waitable timer (Windows 10
// 1803+, as in internal::HeadlessSleeper and the sokol run loop, #488), so
// the 5 ms poll is 5 ms and not the 15.6 ms system timer tick that
// condition_variable::wait_for rounds it to. The worker then waits on the
// timer and an auto-reset event that the notifications set; without the
// timer it falls back to the condition variable.
// ---------------------------------------------------------------------------
class StreamWorker {
public:
    static StreamWorker& getInstance() {
        // Never destroyed, only stopped: the engine is never destroyed
        // either, and a device left running at exit (a headless app) still
        // calls the mixer, which may wake the worker (wakeFromMixer()) after
        // the static destructors ran. The Stopper joins the thread at the
        // point this static was destroyed before.
        static StreamWorker* instance = new StreamWorker();
        static Stopper stopper{*instance};
        return *instance;
    }

    void registerStream(std::weak_ptr<StreamInstance> w) {
        std::lock_guard<std::mutex> lock(mutex_);
        streams_.push_back(std::move(w));
        ensureRunningLocked();
        signal();
    }

    void shutdown() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
            cv_.notify_all();
            signalEvent();
        }
        if (thread_.joinable()) thread_.join();
    }

    // A stream has new work (a seek request was posted): end the worker's
    // wait. Taking the lock after the caller's store orders that store
    // before the worker's next look at hasWork(), so the wakeup is not lost
    // between its check and its wait. Do not call it under the engine lock.
    void wake() {
        { std::lock_guard<std::mutex> lock(mutex_); }
        signal();
    }

    // The mixer emptied a stream's ring (it applied a seek) or took it below
    // half full. From the audio callback, so without the lock (the worker
    // can hold it while it closes a stream's file): a wakeup that comes
    // between the worker's check and its wait is lost (not on Windows with
    // the timer: the event keeps it), and the poll covers it.
    void wakeFromMixer() { signal(); }

    // The mixer drained a stream's ring. From the audio callback, without
    // the lock: one atomic load while the worker is on its 5 ms poll. On
    // the idle poll, wake the worker once so that it switches to the 5 ms
    // poll now rather than up to 50 ms later (a lost wakeup is covered by
    // the half-full wake and then the 50 ms poll).
    void noteDrainedFromMixer() {
        if (idlePoll_.load(std::memory_order_relaxed)
            && idlePoll_.exchange(false, std::memory_order_relaxed)) {
            signal();
        }
    }

private:
    StreamWorker() {
#ifdef _WIN32
        // nullptr before Windows 10 1803, which rejects the flag: the
        // worker then waits on cv_ as elsewhere.
        timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                        TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (timer_) {
            event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);   // auto-reset
            if (!event_) {
                CloseHandle(timer_);
                timer_ = nullptr;
            }
        }
#endif
    }
    ~StreamWorker() = default;   // never called (see getInstance())

    // The poll while a stream is live, and while none is.
    static constexpr std::chrono::milliseconds kLivePoll{5};
    static constexpr std::chrono::milliseconds kIdlePoll{50};
    // A stream stays live this long after the worker last saw its ring
    // drained or a seek pending: longer than the callback period, so a
    // device that calls back every 10-20 ms keeps the 5 ms poll between
    // its callbacks.
    static constexpr std::chrono::milliseconds kIdleAfter{250};

    // End the worker's wait.
    void signal() {
        cv_.notify_one();
        signalEvent();
    }

    void signalEvent() {
#ifdef _WIN32
        if (event_) SetEvent(event_);
#endif
    }

    // Wait until pred() or for `timeout`, like cv_.wait_for(lock, timeout,
    // pred). On Windows on the high-resolution timer (see the class comment).
    template <class Pred>
    void waitFor(std::unique_lock<std::mutex>& lock, std::chrono::milliseconds timeout,
                 Pred pred) {
#ifdef _WIN32
        if (timer_) {
            if (pred()) return;
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)timeout.count() * 10000;   // relative, 100 ns units
            if (SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) {
                HANDLE handles[2] = {event_, timer_};
                while (true) {
                    lock.unlock();
                    const DWORD r = WaitForMultipleObjects(2, handles, FALSE, INFINITE);
                    lock.lock();
                    if (r == WAIT_OBJECT_0 + 1) return;   // timed out: run a pass
                    if (r != WAIT_OBJECT_0) break;        // the wait failed: cv_ below
                    if (pred()) return;
                }
            }
        }
#endif
        cv_.wait_for(lock, timeout, pred);
    }

    struct Stopper {
        StreamWorker& worker;
        ~Stopper() { worker.shutdown(); }
    };

    void ensureRunningLocked() {
        if (running_) return;
        stop_ = false;
        running_ = true;
        thread_ = std::thread([this] {
            trussc::setCurrentThreadName("audio-stream"); run(); });
    }

    // Decoder calls of the refill, with the test fault applied.
    static ma_result readFrames(StreamInstance& s, float* out, ma_uint64 frames,
                                ma_uint64* read) {
        const int fault = g_streamFault.load(std::memory_order_relaxed);
        if (fault == (int)internal::StreamFaultForTests::ReadFails) {
            *read = 0;
            return MA_IO_ERROR;
        }
        const ma_result r = ma_decoder_read_pcm_frames(&s.decoder, out, frames, read);
        if (fault == (int)internal::StreamFaultForTests::ReadFailsWithFrames && *read > 0) {
            return MA_IO_ERROR;
        }
        return r;
    }

    static ma_result seekDecoder(StreamInstance& s, uint64_t frame) {
        return s.seekDecoder(frame);
    }

    // See StreamInstance::halt().
    static void endOnError(StreamInstance& s, const std::string& why) {
        s.halt(why);
    }

    // Decoding goes in chunks of this many frames; a stream is due a refill
    // once its ring has room for one.
    // Bound (security): streamed file audio uses fixed reads to bound scratch storage. Overflow continues in later steps; decoding continues in later reads.
    static constexpr size_t kChunkFrames = StreamInstance::CHUNK_FRAMES;

    // refillOne() and hasWork() share these checks, so that hasWork() is
    // true only when a pass does something for the stream (a true result
    // with nothing to do would spin the worker).

    // Whether the worker may touch the stream at all.
    static bool serviceable(const StreamInstance& s) {
        if (s.disposed.load(std::memory_order_acquire)) return false;
        if (!s.decoderInitialized) return false;
        const int fault = g_streamFault.load(std::memory_order_relaxed);
        if (fault == (int)internal::StreamFaultForTests::Stalls) {
            return false;   // test: a worker that falls behind (slow storage)
        }
        if (fault == (int)internal::StreamFaultForTests::MixerLags
            && !g_mixerLagReleased.load(std::memory_order_acquire)) {
            return false;   // test: held until the mixer has read the write position
        }
        return true;
    }

    // A seek request the worker can take now: a new one, and the mixer has
    // applied the previous seek (the published fields stay put until then).
    static bool seekTakeable(const StreamInstance& s) {
        return s.seekRequestSeq.load(std::memory_order_acquire)
                   != s.seekServedSeq.load(std::memory_order_relaxed)
            && s.seekAppliedEpoch.load(std::memory_order_acquire)
                   == s.seekEpoch.load(std::memory_order_relaxed);
    }

    // Whether the decoder can give more frames (after any seek is taken).
    static bool readable(const StreamInstance& s) {
        if (s.halted.load(std::memory_order_relaxed)) return false;
        if (g_streamFault.load(std::memory_order_relaxed)
                == (int)internal::StreamFaultForTests::SeekRefillStalls) {
            return false;   // test: serve seeks, but hold back decoded frames
        }
        return !s.decoderAtEnd.load(std::memory_order_relaxed)
            || s.looping.load(std::memory_order_acquire);
    }

    // The wait predicate's test for one stream: a seek to take, or a ring
    // with room for a chunk that the decoder can fill. The worker thread,
    // under mutex_ (seekServedSeq and decoderAtEnd are the worker's;
    // the rest are atomics or fixed before registration).
    static bool hasWork(const StreamInstance& s) {
        if (!serviceable(s)) return false;
        if (seekTakeable(s)) return true;
        return readable(s) && s.space() >= kChunkFrames;
    }

    // Refill one stream up to roughly full. Honor seek requests first.
    void refillOne(StreamInstance& s) {
        if (!serviceable(s)) return;

        // True right after a seek to frame 0: a read that then returns no
        // frames means the stream is empty.
        bool atStart = false;

        // Take the latest seek request, once the mixer has applied the
        // previous one.
        if (seekTakeable(s)) {
            const uint64_t req = s.seekRequestSeq.load(std::memory_order_acquire);
            const uint64_t epoch = s.seekEpoch.load(std::memory_order_relaxed);
            const double target =
                s.clampSeekTarget(s.seekTargetFrame.load(std::memory_order_relaxed));
            const uint64_t frame = (uint64_t)target;
            s.seekServedSeq.store(req, std::memory_order_relaxed);
            s.halted.store(false, std::memory_order_relaxed);
            s.decoderAtEnd.store(false, std::memory_order_relaxed);
            const ma_result sr = seekDecoder(s, frame);
            // Publish before writing any post-seek data (see the section
            // comment). endOfStream is reset before the epoch, so a mixer
            // that sees the epoch does not see a stale end.
            s.endOfStream.store(false, std::memory_order_release);
            if (sr != MA_SUCCESS) {
                endOnError(s, "seek to frame " + std::to_string(frame) + " failed (result="
                              + std::to_string((int)sr) + ")");
            }
            s.seekBaseFrame.store(s.writeFrame.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
            s.seekPublishedTarget.store(target, std::memory_order_relaxed);
            s.seekPublishedSeq.store(req, std::memory_order_relaxed);
            s.seekEpoch.store(epoch + 1, std::memory_order_release);
            atStart = (frame == 0);
        }
        if (!readable(s)) return;

        // Decode in chunks of up to scratchFrames frames at a time.
        constexpr size_t scratchFrames = kChunkFrames;
        float* scratch = s.scratch.data();

        while (!s.disposed.load(std::memory_order_acquire)
               && !stop_.load(std::memory_order_relaxed)
               && s.space() >= scratchFrames) {
            ma_uint64 read = 0;
            const ma_result r = readFrames(s, scratch, scratchFrames, &read);
            const bool readFailed = (r != MA_SUCCESS && r != MA_AT_END);
            if (readFailed && read == 0) {
                endOnError(s, "decoder read failed (result=" + std::to_string((int)r) + ")");
                break;
            }
            if (read == 0) {
                if (atStart) {
                    endOnError(s, "no frames to read from the start of the file");
                    break;
                }
                if (s.looping.load(std::memory_order_acquire)) {
                    const ma_result sr = seekDecoder(s, 0);
                    if (sr != MA_SUCCESS) {
                        endOnError(s, "seek to the start for the loop failed (result="
                                      + std::to_string((int)sr) + ")");
                        break;
                    }
                    atStart = true;
                    s.decoderAtEnd.store(false, std::memory_order_relaxed);
                    continue;
                }
                s.decoderAtEnd.store(true, std::memory_order_relaxed);
                s.endOfStream.store(true, std::memory_order_release);
                break;
            }
            atStart = false;

            // Copy `read` frames into the ring, splitting on wrap.
            uint64_t w = s.writeFrame.load(std::memory_order_relaxed);
            size_t   start = (size_t)(w & StreamInstance::RING_MASK);
            size_t   first = std::min<size_t>(read, StreamInstance::RING_FRAMES - start);
            std::memcpy(&s.ring[start * s.channels],
                        scratch,
                        first * s.channels * sizeof(float));
            if (first < read) {
                std::memcpy(&s.ring[0],
                            scratch + first * s.channels,
                            (read - first) * s.channels * sizeof(float));
            }
            s.writeFrame.store(w + read, std::memory_order_release);
            if (readFailed) {
                // End only now that the frames this read returned are
                // published: an underrunning mixer that saw endOfStream first
                // would end the voice without playing them.
                endOnError(s, "decoder read failed (result=" + std::to_string((int)r) + ")");
                break;
            }

            if ((ma_uint64)read < (ma_uint64)scratchFrames) {
                // Short read = end of file. Next iteration's read=0 path
                // handles the EOS / loop bookkeeping; bail out for now.
                if (!s.looping.load(std::memory_order_acquire)) {
                    s.endOfStream.store(true, std::memory_order_release);
                }
                break;
            }
        }
    }

    // The wait predicate (besides stop): drop the entries of streams that
    // are gone or disposed, and say whether any other one has work. Under
    // mutex_.
    bool anyWorkLocked() {
        bool work = false;
        auto it = streams_.begin();
        while (it != streams_.end()) {
            auto sp = it->lock();
            if (!sp || sp->disposed.load(std::memory_order_acquire)) {
                it = streams_.erase(it);
                continue;
            }
            if (!work && hasWork(*sp)) work = true;
            ++it;
        }
        return work;
    }

    // Whether a stream was live since the last look: its ring was drained
    // (its read position moved) or a seek on it is pending. Also true for a
    // stream the worker sees for the first time. Updates what the worker
    // saw. Under mutex_.
    bool anyLiveLocked() {
        bool live = false;
        for (auto& w : streams_) {
            auto sp = w.lock();
            if (!sp) continue;
            StreamInstance& s = *sp;
            const uint64_t r = s.readFrame.load(std::memory_order_acquire);
            if (!s.workerSeen || r != s.workerSeenReadFrame
                || s.seekRequestSeq.load(std::memory_order_acquire)
                       != s.seekAppliedSeq.load(std::memory_order_acquire)) {
                live = true;
            }
            s.workerSeen = true;
            s.workerSeenReadFrame = r;
        }
        return live;
    }

    // The idle wait's extra predicate: a ring was drained since the last
    // look. Under mutex_.
    bool anyDrainedLocked() const {
        for (auto& w : streams_) {
            auto sp = w.lock();
            if (sp && sp->workerSeen
                && sp->readFrame.load(std::memory_order_acquire) != sp->workerSeenReadFrame) {
                return true;
            }
        }
        return false;
    }

    void run() {
        std::vector<std::shared_ptr<StreamInstance>> live;
        std::unique_lock<std::mutex> lock(mutex_);
        auto lastLive = std::chrono::steady_clock::now();
        while (true) {
            // Sleep until a stream has work, or for at most the poll: the
            // pass below then runs anyway (see the class comment).
            const auto now = std::chrono::steady_clock::now();
            if (anyLiveLocked()) lastLive = now;
            if (now - lastLive < kIdleAfter) {
                idlePoll_.store(false, std::memory_order_relaxed);
                waitFor(lock, kLivePoll, [this] { return stop_.load() || anyWorkLocked(); });
            } else {
                // Before the wait's first look, so that a drain after it
                // notifies (see noteDrainedFromMixer()).
                idlePoll_.store(true, std::memory_order_relaxed);
                waitFor(lock, kIdlePoll, [this] {
                    return stop_.load() || anyWorkLocked() || anyDrainedLocked();
                });
            }
            if (stop_.load()) break;
            g_streamWorkerPasses.fetch_add(1, std::memory_order_relaxed);

            // Snapshot strong refs while holding the lock, then drop the
            // lock for the actual decode work (which calls into miniaudio
            // and shouldn't block other registrations).
            live.reserve(streams_.size());
            for (auto& w : streams_) {
                if (auto sp = w.lock()) live.push_back(std::move(sp));
            }
            lock.unlock();

            for (auto& sp : live) {
                refillOne(*sp);
            }
            // Drop the refs before taking the lock again: a stream whose last
            // other owner let it go meanwhile closes its decoder here.
            live.clear();
            lock.lock();
        }
        running_ = false;
    }

    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<std::weak_ptr<StreamInstance>> streams_;
    std::atomic<bool> stop_{false};   // written under mutex_; refillOne() polls it
    bool running_ = false;            // under mutex_
    // The worker is on its idle poll; the mixer clears it when it wakes it.
    std::atomic<bool> idlePoll_{false};
#ifdef _WIN32
    HANDLE timer_ = nullptr;   // high-resolution waitable timer, or nullptr
    HANDLE event_ = nullptr;   // auto-reset; set with timer_
#endif
};

// ---------------------------------------------------------------------------
// SoundStream::loadStream — open the file once to validate format and
// query duration/channels/sampleRate. Per-voice decoders are opened
// lazily by AudioEngine::play().
// ---------------------------------------------------------------------------
LoadResult SoundStream::loadStream(const fs::path& path, int maxPolyphony) {
    internal::clearLoadName(path_);
    if (maxPolyphony < 1) maxPolyphony = 1;

    // Detect format by extension. We don't go through stb_vorbis here —
    // OGG support for streaming would need a separate code path. WAV /
    // MP3 / FLAC are routed through ma_decoder, which handles all three
    // with the same API.
    std::string ext = toLower(getFileExtension(path));

    ma_encoding_format fmt = ma_encoding_format_unknown;
    if (ext == "wav")       fmt = ma_encoding_format_wav;
    else if (ext == "mp3")  fmt = ma_encoding_format_mp3;
    else if (ext == "flac") fmt = ma_encoding_format_flac;
    else {
        // TODO(streaming): OGG Vorbis is reachable via stb_vorbis (already
        // bundled at core/include/stb_vorbis.c and used by SoundBuffer's
        // eager loader). To enable OGG streaming, register stb_vorbis as
        // a custom ma_decoder backend through ma_decoding_backend_vtable
        // (miniaudio provides reference impls in extras/miniaudio_libvorbis.h).
        // Roughly half a day of work; tracked separately from this refactor.
        // AAC is platform-specific (AudioToolbox / MediaFoundation / GStreamer)
        // and streaming would need per-platform plumbing — lower priority.
        auto entry = internal::checkLoadFile(internal::resolveLoadPath(path), "SoundStream");
        if (!entry) return entry;
        logError("SoundStream") << "unsupported extension for streaming '." << ext
                                << "' (use load() for full decode)";
        return LoadResult::fail(LoadError::UnsupportedFormat,
                                "unsupported extension for streaming '." + ext +
                                "' (use load() for full decode)");
    }

    return openStream(path, maxPolyphony, (int)fmt, nullptr);
}

LoadResult SoundStream::openStream(const fs::path& filePath, int maxPolyphony, int format, void* customBackend) {
    internal::clearLoadName(path_);
    // Internal custom decoders already receive resolved paths, or protocol
    // URLs such as FFmpeg's file: source. They own opening those sources.
    const bool backendOwnsPath = customBackend != nullptr;
    const auto path = internal::resolveLoadPath(filePath, backendOwnsPath);
    auto entry = internal::checkLoadFile(path, "SoundStream", backendOwnsPath);
    if (!entry) return entry;
    // Probe decode: open, query, close. Per-voice decoders re-open later.
    // The decoder is configured to output at the engine's runtime sample
    // rate so the mixer can memcpy without resampling.
    ma_decoder probe;
    ma_decoder_config cfg = ma_decoder_config_init(ma_format_f32,
                                                    0, // preserve native channel count
                                                    AudioEngine::getInstance().getSampleRate());
    cfg.encodingFormat = (ma_encoding_format)format;
    auto* backend = static_cast<ma_decoding_backend_vtable*>(customBackend);
    if (backend) { cfg.ppCustomBackendVTables = &backend; cfg.customBackendCount = 1; }
    cfg.seekPointCount = 0;
    ma_result r = maDecoderInitPathA(path, &cfg, &probe);
    if (r != MA_SUCCESS) {
        logError("SoundStream") << "failed to open " << path
                                << " (result=" << (int)r << ")";
        return LoadResult::fail(LoadError::DecodeFailed,
                                "failed to open " + internal::pathToDisplayUtf8(path) +
                                " (result=" + std::to_string((int)r) + ")");
    }

    ma_uint64 totalFrames = 0;
    std::shared_ptr<internal::Mp3StreamData> mp3Data;
    if ((ma_encoding_format)format == ma_encoding_format_mp3) {
        // An MP3 gets a seek table (#280): without one dr_mp3 seeks by
        // decoding from the start (or forward from the current frame), which
        // on a one-hour file took up to 2.5 s and blocked the single
        // StreamWorker, so every other stream underran. With one point per
        // second of audio a seek decodes at most ~1 s (~1 ms); the count is
        // capped at 1024 (past ~17 minutes the points spread out: a one-hour
        // file seeks in ~3 ms). Building it scans the frame headers once
        // (~75 ms for a one-hour 192 kbps file), so it is done here, once per
        // load, and shared by every voice and engine-rate re-init (#463).
        auto* mp3 = static_cast<ma_mp3*>(probe.pBackend);
        try {
            mp3Data = std::make_shared<internal::Mp3StreamData>();
            mp3Data->nativeRate = mp3->dr.sampleRate;
            mp3Data->nativeFrames = streamDecoderLength(probe, true);
            totalFrames = ma_calculate_frame_count_after_resampling(
                probe.outputSampleRate, mp3Data->nativeRate, mp3Data->nativeFrames);
            const float duration = (float)((double)totalFrames / probe.outputSampleRate);
            ma_uint32 count = StreamInstance::mp3SeekPointCount(duration);
            mp3Data->seekPoints.resize(count);
            g_streamMp3TableBuilds.fetch_add(1, std::memory_order_relaxed);
            if (!ma_dr_mp3_calculate_seek_points(&mp3->dr, &count, mp3Data->seekPoints.data())) {
                r = MA_ERROR;
            }
            mp3Data->seekPoints.resize(count);
        } catch (const std::bad_alloc&) {
            r = MA_OUT_OF_MEMORY;
        }
        if (r != MA_SUCCESS) {
            ma_decoder_uninit(&probe);
            logError("SoundStream") << "failed to prepare MP3 seek table: " << path;
            return LoadResult::fail(LoadError::DecodeFailed, "failed to prepare MP3 seek table: " +
                                    internal::pathToDisplayUtf8(path));
        }
    } else {
        totalFrames = streamDecoderLength(probe);
    }
    ma_uint64 probed = totalFrames;
    if (totalFrames == 0) {
        // A length of 0 can also mean "unknown" (a FLAC whose STREAMINFO
        // leaves the total at 0, e.g. one encoded to a pipe): decide on a
        // read. Such a file streams with a duration of 0.
        try {
            std::vector<float> frames((size_t)probe.outputChannels * 16);
            ma_decoder_read_pcm_frames(&probe, frames.data(), 16, &probed);
        } catch (const std::bad_alloc&) {
            ma_decoder_uninit(&probe);
            return LoadResult::fail(LoadError::DecodeFailed, "stream probe allocation failed");
        }
    }
    if (probed == 0) {
        // Nothing to play (e.g. a WAV with an empty data chunk), like an
        // eager load() that decodes no samples.
        ma_decoder_uninit(&probe);
        logError("SoundStream") << "no audio frames in " << path;
        return LoadResult::fail(LoadError::DecodeFailed,
                                "no audio frames in " + internal::pathToDisplayUtf8(path));
    }
    channels = (int)probe.outputChannels;
    sampleRate = (int)probe.outputSampleRate;
    duration_ = (sampleRate > 0)
                ? (float)((double)totalFrames / (double)sampleRate)
                : 0.0f;
    ma_decoder_uninit(&probe);

    mp3Data_ = std::move(mp3Data);
    internal::setLoadName(path_, path);
    maxPolyphony_ = maxPolyphony;
    encodingFormatHint_ = format;
    customBackend_ = customBackend;

    logVerbose("SoundStream") << "ready " << path << " (" << channels
                              << " ch, " << sampleRate << " Hz, " << duration_
                              << " s, maxPolyphony=" << maxPolyphony << ")";
    return LoadResult::success();
}

LoadResult internal::SoundStreamAccess::load(const fs::path& path, Sound& sound, void* backend) {
    auto& engine = AudioEngine::getInstance();
    if (!engine.isInitialized()) engine.init();
    auto stream = std::make_shared<SoundStream>();
    LoadResult result = stream->openStream(path, 1, (int)ma_encoding_format_unknown, backend);
    if (result) sound.buffer_ = std::move(stream);
    return result;
}

#if defined(__linux__) && !defined(__ANDROID__)
LoadResult internal::loadFFmpegAudioStream(const fs::path& path, Sound& sound) {
    return SoundStreamAccess::load(path, sound, &ffBackendVTable);
}
#endif

// ---------------------------------------------------------------------------
// AudioEngine::play(SoundSource) — unified entry point for both eager
// SoundBuffer and streaming SoundStream sources.
// ---------------------------------------------------------------------------
std::shared_ptr<PlayingSound> AudioEngine::play(std::shared_ptr<SoundSource> source) {
    return playImpl(std::move(source), false);
}

std::shared_ptr<PlayingSound> AudioEngine::playImpl(std::shared_ptr<SoundSource> source, bool paused) {
    if (!source) return nullptr;
    if (!isConnected()) {
        noteDroppedPlay(DropReason::NotRunning, source.get());
        return nullptr;
    }

    // For streams: also build a StreamInstance up-front so when we hand
    // the slot back the caller can already start consuming frames.
    std::shared_ptr<StreamInstance> stream;
    if (source->kind() == SoundSource::Stream) {
        auto* s = static_cast<SoundStream*>(source.get());

        // Count active stream voices for this same source — refuse to
        // exceed maxPolyphony. Walking the slot list is O(voices); the
        // mixer walks it every callback anyway.
        // Under the engine lock: another play() may be growing the slot list.
        int active = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            for (auto& slot : playingSounds_) {
                if (slot && slot->playing && slot->buffer.get() == s) ++active;
            }
        }
        if (active >= s->getMaxPolyphony()) {
            // Reject. A single Sound never gets here: Sound::play() stops its
            // own previous voice before calling us. Only copies of a Sound,
            // which share one SoundStream, can exceed its maxPolyphony.
            noteDroppedPlay(DropReason::StreamLimit, s);
            return nullptr;
        }

        // Open a fresh decoder for this voice.
        stream = std::make_shared<StreamInstance>();
        ma_result r = stream->openDecoder(*s, (ma_uint32)sampleRate_);
        if (r != MA_SUCCESS) {
            noteDroppedPlay(DropReason::DecoderError, s, (int)r);
            return nullptr;
        }
        // The stream's sampleRate is the rate its decoders output at: the
        // engine rate just used, which is a different one if a re-init
        // happened since loadStream() (#449). Only the caller's thread
        // reads it; the mixer and the worker never do. Written only when it
        // changes, so voices of a shared stream do not rewrite it.
        if (s->sampleRate != sampleRate_) s->sampleRate = sampleRate_;

        StreamWorker::getInstance().registerStream(stream);
    }

    // Build the whole voice before taking the engine lock: the mixer blocks
    // on that lock, so nothing under it may allocate or free.
    auto voice = std::make_shared<PlayingSound>();
    voice->buffer = source;
    voice->stream = stream;
    voice->positionF = 0.0;
    // A stream's positionF counts frames of its decoder's output,
    // at the engine rate; an eager voice's counts source frames.
    voice->positionRateHz_.store(
        source->kind() == SoundSource::Stream ? sampleRate_ : source->sampleRate,
        std::memory_order_relaxed);
    voice->volume = 1.0f;
    voice->pan = 0.0f;
    voice->speed = 1.0f;
    voice->loop = false;
    voice->playing = true;
    voice->paused = paused;
    // For streams the decoder already resampled to engine rate, so
    // rateRatio = 1.0 (no pitch adjust). For eager buffers, retain
    // the existing buffer/engine ratio compensation.
    if (source->kind() == SoundSource::Eager) {
        voice->rateRatio = (source->sampleRate > 0 && sampleRate_ > 0)
            ? ((float)source->sampleRate / (float)sampleRate_)
            : 1.0f;
    } else {
        voice->rateRatio = 1.0f;
    }

    // Declared before the lock, so they are destroyed after it is released:
    // the voice a reused slot held before, and the slot vector a growth
    // retired. Both are freed here, never by the mixer and never under the lock.
    std::shared_ptr<PlayingSound> retiredVoice;
    std::vector<std::shared_ptr<PlayingSound>> spare;   // growth storage, then the retired vector
    for (;;) {
        size_t wanted = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);

            // Reuse a finished slot: a pointer move and a shared_ptr copy.
            for (auto& slot : playingSounds_) {
                if (!slot || !slot->playing) {
                    retiredVoice = std::move(slot);
                    slot = voice;
                    return voice;
                }
            }
            // Every slot is in use. Refuse at the opt-in cap, else add one.
            if (maxPolyphony_ > 0 && (int)playingSounds_.size() >= maxPolyphony_) break;

            // Growth. The mixer takes this lock around its walk of
            // playingSounds_, so it sees the old vector or the new one. Under
            // the lock only pointers are moved: into spare capacity of the
            // current vector, or into `spare`, which was reserved outside the
            // lock and is then swapped in (O(1)). The old storage ends up in
            // `spare` and is freed after the unlock.
            if (playingSounds_.size() < playingSounds_.capacity()) {
                playingSounds_.push_back(voice);
                return voice;
            }
            if (spare.capacity() > playingSounds_.size()) {
                spare.insert(spare.end(), std::make_move_iterator(playingSounds_.begin()),
                             std::make_move_iterator(playingSounds_.end()));
                spare.push_back(voice);
                playingSounds_.swap(spare);
                return voice;
            }
            wanted = std::max<size_t>(8, playingSounds_.size() * 2);
            if (maxPolyphony_ > 0) wanted = std::min<size_t>(wanted, (size_t)maxPolyphony_);
        }
        // No spare room: allocate the bigger vector here, outside the lock,
        // and look again (the slots can have changed meanwhile).
        spare = std::vector<std::shared_ptr<PlayingSound>>();
        spare.reserve(wanted);
    }
    // Engine lock released: the drop is logged without stalling the mixer.

    // Mark the just-opened stream as disposed so the worker drops it.
    if (stream) stream->disposed.store(true, std::memory_order_release);
    noteDroppedPlay(DropReason::PolyphonyLimit, source.get());
    return nullptr;
}

// ---------------------------------------------------------------------------
// mixStreamVoice — consume frames from the per-voice ring buffer.
//
// The mixer is invoked with the global engine lock held (mutex_), so we
// don't need to lock the stream itself — the SPSC ring uses atomic
// indices for synchronization with the worker.
//
// speed support:
//   - [0, 10] is allowed. Sound::setSpeed already clamps negatives to 0
//     because reverse streaming isn't implemented yet (needs direction-
//     aware ring fill).
//   - subFrame (double) tracks the fractional ring position. Per output
//     frame we lerp ring[i] and ring[i+1] by subFrame, then advance
//     subFrame by `speed`. Each whole unit of subFrame consumes one
//     ring frame.
//   - speed = 0 keeps subFrame fixed → same sample emitted = freeze.
//   - speed > 1 consumes the ring N× faster, raising underrun risk on
//     slow hardware. Worker decode is far faster than realtime on
//     modern CPUs for WAV / MP3 / FLAC, so this is usually fine.
// ---------------------------------------------------------------------------
void AudioEngine::mixStreamVoice(PlayingSound& sound, SoundStream& src,
                                 float* buffer, int num_frames, int num_channels) {
    auto& stream = sound.stream;
    if (!stream) return;

    // Honor loop flag changes mid-playback (worker reads `looping` atomically).
    stream->looping.store(sound.loop.load(), std::memory_order_release);

    float vol  = sound.volume;
    float pan  = sound.pan;
    float panL = (pan <= 0.0f) ? 1.0f : (1.0f - pan);
    float panR = (pan >= 0.0f) ? 1.0f : (1.0f + pan);

    // Defensive: setSpeed clamps to [0, 10] for streams, but read again here
    // in case a stale value snuck through.
    double speed = (double)sound.speed.load();
    if (speed < 0.0) speed = 0.0;
    if (speed > 10.0) speed = 10.0;

    // Snapshot routing state for this callback, using the ring channel count.
    auto map = internal::sharedLoad(sound.channelMap);
    auto gains = internal::sharedLoad(sound.channelGains);
    int mm = sound.mixMode.load(std::memory_order_acquire);
    const int srcCh = stream->channels;
    const int mapSize = map ? (int)map->size() : 0;
    const int gainsSize = gains ? (int)gains->size() : 0;

    // writeFrame first, then the seek epoch: a writeFrame that covers
    // post-seek data implies the epoch that precedes it is visible (see the
    // seek protocol in the section comment).
    uint64_t writeFrame = stream->writeFrame.load(std::memory_order_acquire);
    if (g_streamFault.load(std::memory_order_relaxed)
            == (int)internal::StreamFaultForTests::MixerLags
        && stream->seekRequestSeq.load(std::memory_order_acquire)
            != stream->seekAppliedSeq.load(std::memory_order_relaxed)) {
        // Test: the audio thread preempted right here while the worker
        // serves the seek and writes on past the writeFrame just read, up
        // to the stream's end.
        g_mixerLagReleased.store(true, std::memory_order_release);
        // Bound (test): the injected mixer lag waits at most 50 ms (steady clock). Overflow resumes mixing with the current stream state.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(50);
        while (std::chrono::steady_clock::now() < deadline) {
            if (stream->seekEpoch.load(std::memory_order_acquire)
                    != stream->seekAppliedEpoch.load(std::memory_order_relaxed)
                && stream->endOfStream.load(std::memory_order_acquire)) {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    const uint64_t epoch = stream->seekEpoch.load(std::memory_order_acquire);
    if (epoch != stream->seekAppliedEpoch.load(std::memory_order_relaxed)) {
        // The worker seeked: skip what is left of the old data and play
        // from where the post-seek data starts. Never backwards: after an
        // underrun at speed > 1 readFrame can be a few frames past the base,
        // and the worker bounded its writes by that readFrame, so moving it
        // back would let the ring hold more than RING_FRAMES.
        const uint64_t base = stream->seekBaseFrame.load(std::memory_order_relaxed);
        const uint64_t current = stream->readFrame.load(std::memory_order_relaxed);
        stream->readFrame.store(std::max(base, current), std::memory_order_release);
        stream->subFrame = 0.0;
        stream->playbackStarted = false; // wait for the first post-seek decoded frame
        sound.positionF = stream->seekPublishedTarget.load(std::memory_order_relaxed);
        const uint64_t servedSeq = stream->seekPublishedSeq.load(std::memory_order_relaxed);
        stream->seekAppliedEpoch.store(epoch, std::memory_order_release);
        stream->seekAppliedSeq.store(servedSeq, std::memory_order_release);   // not pending
        // The ring is empty from here: the worker can write the new data now.
        StreamWorker::getInstance().wakeFromMixer();
    }
    if (stream->seekRequestSeq.load(std::memory_order_acquire)
            != stream->seekAppliedSeq.load(std::memory_order_relaxed)) {
        // A seek is on its way: play nothing more of the position it
        // replaces (nor end the voice at its end).
        sound.level.store(0.0f, std::memory_order_relaxed);
        return;
    }

    uint64_t readFrame  = stream->readFrame.load(std::memory_order_relaxed);
    const uint64_t readStart = readFrame;
    double   subFrame   = stream->subFrame;

    int produced = 0;
    uint64_t underruns = 0;
    float level = 0.0f;       // peak of this voice's contribution (diagnostics)
    double posAdvance = 0.0;  // sum of consumed ring frames this callback

    for (int frame = 0; frame < num_frames; ++frame) {
        // Need both readFrame and readFrame+1 for interpolation.
        if (readFrame + 1 >= writeFrame) {
            if (!stream->endOfStream.load(std::memory_order_acquire)
                || (sound.loop.load() && !stream->halted.load(std::memory_order_relaxed))) {
                // Underrun: emit nothing for this output frame, give the
                // worker a chance to catch up. subFrame state preserved.
                if (stream->playbackStarted) ++underruns;
                continue;
            }
            // The end. writeFrame was read at the top of the callback, and
            // the worker stores writeFrame before endOfStream, so a fresh
            // read sees every frame it wrote before it ended (the tail
            // after a seek near the end, say): play those first.
            const uint64_t latest = stream->writeFrame.load(std::memory_order_acquire);
            if (stream->seekEpoch.load(std::memory_order_acquire) != epoch) {
                // A later seek was served meanwhile, so the endOfStream seen
                // may be the one it reset and `latest` may cover its data:
                // stop here, the next callback applies the seek.
                break;
            }
            if (readFrame + 1 >= latest) {
                sound.playing = false;
                break;
            }
            writeFrame = latest;
        }

        size_t idx0 = (size_t)(readFrame & StreamInstance::RING_MASK)
                      * (size_t)srcCh;
        size_t idx1 = (size_t)((readFrame + 1) & StreamInstance::RING_MASK)
                      * (size_t)srcCh;
        float frac = (float)subFrame;

        // Pull interpolated sample for source channel s.
        auto srcAt = [&](int s) -> float {
            if (s < 0 || s >= srcCh) return 0.0f;
            float a = stream->ring[idx0 + (size_t)s];
            float b = stream->ring[idx1 + (size_t)s];
            return a + (b - a) * frac;
        };

        // Per-output-channel routing (same shape as mixEagerVoice).
        for (int c = 0; c < num_channels; c++) {
            float sample = 0.0f;

            if (mapSize > 0) {
                if (c < mapSize) {
                    for (int s : (*map)[c]) sample += srcAt(s);
                }
            } else if (mm == (int)MixMode::DownmixMono) {
                for (int s = 0; s < srcCh; s++) sample += srcAt(s);
                sample /= (float)srcCh;
            } else {
                // Auto: mono broadcasts, multi-ch 1:1 with truncation.
                sample = (srcCh == 1) ? srcAt(0) : ((c < srcCh) ? srcAt(c) : 0.0f);
            }

            float gain = (c < gainsSize) ? (*gains)[c] : 1.0f;
            float panMul = (c == 0) ? panL : ((c == 1) ? panR : 1.0f);

            float out = sample * gain * panMul * vol;
            buffer[frame * num_channels + c] += out;
            float mag = std::fabs(out);
            if (mag > level) level = mag;
        }

        subFrame += speed;
        // Each whole unit advances the integer ring read by 1.
        while (subFrame >= 1.0) {
            subFrame -= 1.0;
            readFrame += 1;
            posAdvance += 1.0;
        }
        ++produced;
        stream->playbackStarted = true;
    }

    stream->readFrame.store(readFrame, std::memory_order_release);
    stream->subFrame = subFrame;
    if (readFrame != readStart) StreamWorker::getInstance().noteDrainedFromMixer();

    // This callback took the ring below half full: wake the worker rather
    // than wait for its poll (which a coarse system timer stretches, 15.6 ms
    // on Windows without the high-resolution timer), e.g. at a high speed,
    // or for its 50 ms idle poll. Once per crossing, so a ring that stays
    // low (the end of the file) does not notify again.
    // Signed: after an underrun at speed > 1 readFrame can be past it.
    constexpr int64_t kLowWater = (int64_t)(StreamInstance::RING_FRAMES / 2);
    if ((int64_t)(writeFrame - readStart) >= kLowWater
        && (int64_t)(writeFrame - readFrame) < kLowWater) {
        StreamWorker::getInstance().wakeFromMixer();
    }
    sound.level.store(level, std::memory_order_relaxed);

    // positionF advances by the actual ring frames consumed (which equals
    // produced output frames * average speed). When speed = 0, posAdvance
    // stays 0 and the position freezes alongside the audio.
    //
    // When looping, wrap positionF by the file's total engine-rate frame
    // count so getCurrentTime() cycles like the eager path does.
    if (posAdvance > 0.0) {
        sound.positionF += posAdvance;
        if (sound.loop.load() && stream->totalFramesInFile > 0) {
            double total = (double)stream->totalFramesInFile;
            if (sound.positionF >= total) {
                sound.positionF = std::fmod(sound.positionF, total);
            }
        }
    }
    if (underruns) {
        diag_->underrunFrames.fetch_add(underruns, std::memory_order_relaxed);
        diag_->unreportedUnderruns.fetch_add(underruns, std::memory_order_relaxed);
    }
    (void)produced;
}

// ---------------------------------------------------------------------------
// Seek / position of a voice (Sound::setCurrentTime() / getCurrentTime())
// ---------------------------------------------------------------------------
namespace internal {

StreamSeekStateForTests streamSeekStateForTests(const Sound& sound) {
    StreamSeekStateForTests state;
    AudioEngine& engine = AudioEngine::getInstance();
    std::lock_guard<std::mutex> lock(engine.mutex_);
    state.workerPasses = g_streamWorkerPasses.load(std::memory_order_relaxed);
    if (!sound.playing_ || !sound.playing_->stream) return state;
    const StreamInstance& s = *sound.playing_->stream;
    state.hasStream = true;
    state.totalFrames = s.totalFramesInFile;
    state.mp3SeekTable = s.mp3Data
        ? static_cast<const ma_mp3*>(s.decoder.pBackend)->dr.pSeekPoints : nullptr;
    state.request = s.seekRequestSeq.load(std::memory_order_acquire);
    state.served = s.seekServedSeq.load(std::memory_order_relaxed);
    state.published = s.seekPublishedSeq.load(std::memory_order_relaxed);
    state.applied = s.seekAppliedSeq.load(std::memory_order_acquire);
    state.endOfStream = s.endOfStream.load(std::memory_order_acquire);
    state.decoderAtEnd = s.decoderAtEnd.load(std::memory_order_relaxed);
    return state;
}

void seekVoice(PlayingSound& voice, double frame) {
    if (!(frame >= 0.0)) frame = 0.0;   // also NaN
    AudioEngine& engine = AudioEngine::getInstance();
    std::string refusedPath;   // logged after the engine lock is released
    bool requested = false;    // the worker is woken after the engine lock is released
    {
        std::lock_guard<std::mutex> lock(engine.mutex_);
        if (!voice.buffer || voice.buffer->kind() != SoundSource::Stream) {
            voice.positionF = frame;
            return;
        }
        // A request only; the mixer moves positionF when it applies it.
        if (!voice.stream) return;   // the voice lost its decoder (re-init failed)
        StreamInstance& s = *voice.stream;
        if (s.totalFramesInFile > 0) {
            s.seekTargetFrame.store(frame, std::memory_order_relaxed);
            s.seekRequestSeq.fetch_add(1, std::memory_order_release);
            requested = true;
        } else {
            // The length is unknown (e.g. a FLAC whose STREAMINFO total is
            // 0): there is no known end to clamp the target to, so such a
            // stream does not seek. Logged once per voice.
            if (s.unknownLengthSeekLogged) return;
            s.unknownLengthSeekLogged = true;
            refusedPath = s.pathUtf8;
        }
    }
    if (requested) {
        // The worker sleeps while no stream needs it (#447).
        StreamWorker::getInstance().wake();
        return;
    }
    logWarning("SoundStream") << refusedPath
                              << ": setCurrentTime() is ignored, the stream's length is unknown";
}

double voicePosition(const PlayingSound& voice) {
    AudioEngine& engine = AudioEngine::getInstance();
    std::lock_guard<std::mutex> lock(engine.mutex_);
    if (voice.stream) {
        const StreamInstance& s = *voice.stream;
        if (s.seekRequestSeq.load(std::memory_order_acquire)
                != s.seekAppliedSeq.load(std::memory_order_acquire)) {
            return s.seekTargetFrame.load(std::memory_order_relaxed);
        }
    }
    return voice.positionF;
}

void releaseVoice(PlayingSound& voice) {
    AudioEngine& engine = AudioEngine::getInstance();
    std::shared_ptr<StreamInstance> stream;
    {
        // Under the engine lock: the mixer reads voice.stream under it.
        std::lock_guard<std::mutex> lock(engine.mutex_);
        voice.playing = false;
        voice.paused = false;
        stream = std::move(voice.stream);
        voice.stream.reset();
    }
    // The worker skips a disposed stream. The decoder and file close when
    // the last reference goes: here, or in the worker if it is refilling
    // this stream right now. Not under the engine lock, so the mixer does
    // not wait for the file to close.
    if (stream) stream->disposed.store(true, std::memory_order_release);
}

} // namespace internal

// ---------------------------------------------------------------------------
// Device loss
//
// A device opened as the system default follows the OS default and never
// reports a loss: its "stopped" notifications are ignored. WASAPI posts one
// before every reroute (stopped, rerouted, started), PulseAudio one when the
// sink is suspended, and when no output device is left the sound just stops
// until the OS has a default again.
//
// A device opened by name stops on a loss. miniaudio calls the notification
// callback on the device's own thread. That thread must neither block nor
// run app code (and miniaudio forbids uninit from it), so it only clears
// initialized_ (isConnected() is false from then on), marks the loss and
// posts a preallocated main-thread slot. The slot releases the device through
// shutdown(), as close() does, and then fires onDisconnect: a "stopped"
// device may still run (Core Audio moves an output unit opened by name to the
// default device when that device goes away) and must not keep playing on a
// device the app never chose. There is no automatic fallback to the default;
// the app calls setup() for that. The stop that init() / shutdown() cause
// themselves also comes through here, but those two clear the mark right
// after they have released the device (they run on the main thread, so the
// slot cannot run in between), and the slot then finds nothing to report. A
// rerouted notification is not a loss. Android restores Conservative below.
// ---------------------------------------------------------------------------
#if defined(__ANDROID__)
namespace {
internal::MainThreadSlot& profileRerouteSlot();
} // namespace

struct internal::AudioProfileReroute {
    static void notification(const ma_device_notification* notification) {
        AudioEngine& engine = AudioEngine::getInstance();
        if (!shouldReapplyProfileAfterReroute(notification->type, engine.performanceProfile_,
                !engine.diag_->openedByName.load(std::memory_order_acquire))) return;
        engine.diag_->reroutePending.store(true, std::memory_order_release);
        profileRerouteSlot().post(std::shared_ptr<void>(std::shared_ptr<void>(), &profileRerouteSlot()));
    }
    // Main thread. init() opens the default with retained settings; it does not emit rerouted.
    static void deliver() {
        AudioEngine& engine = AudioEngine::getInstance();
        if (!engine.diag_->reroutePending.exchange(false, std::memory_order_acq_rel)) return;
        if (engine.init()) {
            logNotice("AudioEngine") << "Conservative profile reapplied after a reroute";
        }
    }
};

namespace {
internal::MainThreadSlot& profileRerouteSlot() {
    static auto* slot = new internal::MainThreadSlot([](internal::MainThreadSlot&) {
        internal::AudioProfileReroute::deliver();
    });
    return *slot;
}
} // namespace
#endif

namespace {
void deviceNotificationCallback(const ma_device_notification* notification) {
    if (notification->type == ma_device_notification_type_stopped) internal::AudioDeviceLoss::stopped();
#if defined(__ANDROID__)
    internal::AudioProfileReroute::notification(notification);
#endif
}

// Leaked with the engine: the slot is queued only while the engine lives.
internal::MainThreadSlot& deviceLossSlot() {
    static auto* slot = new internal::MainThreadSlot([](internal::MainThreadSlot&) { internal::AudioDeviceLoss::deliver(); });
    return *slot;
}
} // namespace

void internal::AudioDeviceLoss::stopped() {
    AudioEngine& engine = AudioEngine::getInstance();
    AudioDiagnostics& d = *engine.diag_;
    // A default device follows the OS default: nothing to report
    if (!d.openedByName.load(std::memory_order_acquire)) return;
    // Once per device: a second stop notification finds it cleared already
    if (!engine.initialized_.exchange(false, std::memory_order_acq_rel)) return;
    d.running.store(false, std::memory_order_release);  // not a stall, a stop
    d.lossPending.store(true, std::memory_order_release);
    // The slot is static and the engine is never destroyed: nothing to keep alive
    deviceLossSlot().post(std::shared_ptr<void>(std::shared_ptr<void>(), &deviceLossSlot()));
}

void internal::AudioDeviceLoss::deliver() {
    AudioEngine& engine = AudioEngine::getInstance();
    // A setup() / init() / shutdown() since the notification has dropped the
    // loss: the device was reopened or closed on purpose, nothing to report.
    if (!engine.diag_->lossPending.exchange(false, std::memory_order_acq_rel)) return;
    DeviceDisconnectEventArgs args;
    const ma_context* ctx = static_cast<const ma_context*>(engine.context_);
    args.reason = std::string("the audio output device stopped")
        + (ctx ? std::string(" (") + ma_get_backend_name(ctx->backend) + ")" : std::string());
    // Release the device before anyone hears of the loss. isConnected() is
    // false already, so shutdown() logs no "shutdown" line.
    engine.shutdown();
    logWarning("AudioEngine") << args.reason << "; call setup() to reopen it";
    // Main thread already: inline, in the context of the listeners' Apps
    internal::ExternalEventDelivery<DeviceDisconnectEventArgs>::notify(engine.onDisconnect, args);
}

bool internal::AudioDeviceLoss::injectStopForTests() {
    AudioEngine& engine = AudioEngine::getInstance();
    auto* device = static_cast<ma_device*>(engine.device_);
    // The backend's "stopped" notification takes the same path as a device
    // the OS took away
    return device && ma_device_stop(device) == MA_SUCCESS;
}

// ---------------------------------------------------------------------------
// AudioEngine miniaudio callback
// ---------------------------------------------------------------------------
// Only synchronous miniaudio backends create a device worker owned by this
// core. Asynchronous backends (including CoreAudio) retain their system names.
static void nameAudioWorker(ma_device* device) {
    thread_local bool named = false;
    if (named || !device->pContext) return;
    const auto& callbacks = device->pContext->callbacks;
    if (!callbacks.onDeviceRead && !callbacks.onDeviceWrite && !callbacks.onDeviceDataLoop) return;
    // Some backends can prime buffers on the caller before starting. Only
    // rename the actual device worker, never that caller or a system callback.
#if defined(_WIN32)
    if (!device->thread || GetThreadId(device->thread) != GetCurrentThreadId()) return;
#elif defined(__linux__) || defined(__APPLE__)
    if (!device->thread || !pthread_equal(pthread_self(), device->thread)) return;
#else
    return;
#endif
    setCurrentThreadName("audio");
    named = true;
}

static void playbackDataCallback(ma_device* pDevice, void* pOutput, const void* pInput, ma_uint32 frameCount) {
    nameAudioWorker(pDevice);
    (void)pInput;  // Playback only, input not used

    AudioEngine* engine = static_cast<AudioEngine*>(pDevice->pUserData);
    if (engine && pOutput) {
        engine->mixAudio(static_cast<float*>(pOutput), frameCount, pDevice->playback.channels);
    }
}

// ---------------------------------------------------------------------------
// AudioEngine implementation
// ---------------------------------------------------------------------------

AudioEngine& AudioEngine::getInstance() {
    // Intentionally leaked. A plain function-local static registers its
    // destructor against the __dso_handle of the image whose code runs the
    // first call — under hot reload that used to be the guest dylib (when this
    // was header-inline), so dlclose() of an old guest destroyed the engine the
    // host was still using (the next listen() then died on the destroyed Event
    // mutex). The heap instance has no exit-time destructor; the framework
    // cleanup path calls shutdown() explicitly for a clean device stop on
    // normal exit.
    static AudioEngine* instance = new AudioEngine();
    return *instance;
}

bool AudioEngine::init() {
    // Zero-arg path: use whatever's currently in the runtime fields
    // (defaults unless someone wrote to them first via init(settings)).
    return init(AudioSettings{
        .sampleRate   = sampleRate_,
        .channels     = channels_,
        .bufferSize   = bufferSize_,
        .maxPolyphony = maxPolyphony_,
        .deviceName   = std::string(),
        .performanceProfile = performanceProfile_,
        .contentType = contentType_,
    });
}

bool AudioEngine::init(const AudioSettings& settings) {
    // Capture is independent of output, including when output init fails.
    inputNotifyEnabled_.store(true); // seq_cst, paired with capture admission
    // A device that stopped by itself is still allocated until its loss is
    // delivered: re-init releases it like a running one (voices move over the
    // same way).
    const bool reinit = initialized_ || device_;
    const int  oldRate = sampleRate_;

    if (reinit) {
        // Live re-init: stop the device, swap settings, migrate voices to
        // the new rate, then start a fresh device. The device-down window
        // is the source of a short audible gap (~30-100 ms) but voices
        // preserve their playback position.
        logNotice("AudioEngine") << "re-initializing (" << sampleRate_ << " Hz, " << channels_
                                 << " ch -> " << settings.sampleRate << " Hz, "
                                 << settings.channels << " ch, dev='"
                                 << (settings.device ? settings.device->name : settings.deviceName) << "')";

        if (device_) {
            ma_device* device = static_cast<ma_device*>(device_);
            // ma_device_uninit handles stopping internally and is more
            // reliable than the explicit stop+uninit dance on CoreAudio.
            // The second ma_device_stop in a tight re-init cycle hangs on
            // macOS waiting for the audio thread to join; uninit alone
            // releases everything in one shot.
            ma_device_uninit(device);
            delete device;
            device_ = nullptr;
            // Not running until the new device starts; a failed reopen
            // must not read as a stall next to initFailure.
            diag_->running.store(false, std::memory_order_release);
        }
        initialized_ = false;
    }
    // A loss not delivered yet belongs to the device released above (this
    // includes the stop its release just caused)
    diag_->lossPending.store(false, std::memory_order_release);
    diag_->reroutePending.store(false, std::memory_order_release);
    deviceLossSlot();  // created here, not on the notification thread
#if defined(__ANDROID__)
    profileRerouteSlot();
#endif

    // No device runs here: drop the previous device's meters (also when the
    // init below fails, so a dead engine never reports old output).
    resetMeters();

    // Commit settings to runtime fields BEFORE migration / device init so
    // anyone reading getSampleRate() during this window sees the new value.
    sampleRate_ = settings.sampleRate > 0 ? settings.sampleRate : DEFAULT_SAMPLE_RATE;
    channels_   = settings.channels   > 0 ? settings.channels   : DEFAULT_CHANNELS;
    bufferSize_ = settings.bufferSize  > 0 ? settings.bufferSize : DEFAULT_BUFFER_SIZE;
    performanceProfile_ = settings.performanceProfile;
    contentType_ = settings.contentType;
    {
        std::lock_guard<std::mutex> lock(analysisMutex_);
        analysisRing_ = std::make_unique<internal::AudioOutputRing>(sampleRate_, channels_);
        std::fill_n(analysisCopy_, ANALYSIS_BUFFER_SIZE, 0.0f);
    }

    {
        // The device is stopped, but diagnostics and other voice users can
        // still run. Keep container changes and migration under their lock.
        // Device stop/start must stay outside: the callback takes mutex_.
        std::lock_guard<std::mutex> lock(mutex_);

        // 0 (or less) = no cap; slots are added by play() as voices need them.
        maxPolyphony_ = settings.maxPolyphony > 0 ? settings.maxPolyphony : 0;
        if (maxPolyphony_ > 0 && (int)playingSounds_.size() > maxPolyphony_) {
            // A cap below the slots in use: keep existing slots up to the cap.
            // Truncating drops the extra voices (the same policy as play()
            // reusing dead slots — unavoidable if the user lowers the cap while
            // voices are active). The device is stopped here.
            playingSounds_.resize(maxPolyphony_);
        }

        // Migrate active voices so they continue from the same playback position
        // at the new engine rate. Done on every init, not only a live re-init
        // (#441): sampleRate_ is the rate the voices were last converted to, also
        // when the previous init failed after committing its rate, and after
        // shutdown(). The call returns at once when the rates are equal.
        migrateVoicesToNewRate(oldRate, sampleRate_);
    }

    // Lazily create a persistent ma_context. Sharing one context across
    // every device init/uninit cycle keeps CoreAudio's internal state
    // consistent on macOS — without it, the second ma_device_uninit in a
    // tight cycle hangs waiting for the audio thread to join.
    const AudioBackend requestedBackend = settings.device ? settings.device->backend : settings.backend;
    const auto* requestedDevice = settings.device ? &*settings.device : nullptr;
    const std::string requestedName = requestedDevice ? requestedDevice->name : settings.deviceName;
    if (context_ && requestedBackend != g_engineBackendRequested) {
        auto* ctx = static_cast<ma_context*>(context_);
        ma_context_uninit(ctx);
        delete ctx;
        context_ = nullptr;
    }
    if (!context_) {
        ma_context* ctx = new ma_context();
        ma_result ctxResult = initContext(ctx, false, requestedBackend);
        if (ctxResult != MA_SUCCESS) {
            delete ctx;
            diag_->recordInitFailure(AudioInitFailure::NoBackend, ctxResult, -1, requestedName);
            logWarning("AudioEngine") << "no audio backend available (ma_context_init result="
                                    << (int)ctxResult
                                    << (requestedName.empty() ? std::string()
                                        : ", requested device '" + requestedName + "'")
                                    << "); sounds will not play";
            return false;
        }
        context_ = ctx;
        g_engineBackendRequested = requestedBackend;
    }
    ma_context* ctxArg = static_cast<ma_context*>(context_);

    // Object selection owns its backend and wins over the legacy name.
    ma_device_id selectedDeviceID{};
    ma_device_id* deviceIDPtr = nullptr;
    if (requestedDevice || !settings.deviceName.empty()) {
        if (!internal::findAudioDevice(ctxArg, ma_device_type_playback, requestedDevice,
                                       settings.deviceName, selectedDeviceID)) {
            diag_->recordInitFailure(AudioInitFailure::DeviceOpen, MA_NO_DEVICE, ctxArg->backend, requestedName);
            // Log listeners can synchronously shut down and delete the context.
            logWarning("AudioEngine") << "output device '" << requestedName << "' not found; initialization failed";
            return false;
        }
        deviceIDPtr = &selectedDeviceID;
    }
    const std::string deviceDesc = requestedDevice || !requestedName.empty()
        ? "the output device '" + requestedName + "'" : "the output device";

    ma_device* device = new ma_device();
    // Before the device exists, so its notifications see the right value
    diag_->openedByName.store(deviceIDPtr != nullptr, std::memory_order_release);

    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    internal::applyAudioOutputPolicy(config, settings);
    config.playback.format     = ma_format_f32;
    config.playback.channels   = channels_;
    config.playback.pDeviceID  = deviceIDPtr;
    config.sampleRate          = sampleRate_;
    config.dataCallback        = playbackDataCallback;
    config.notificationCallback = deviceNotificationCallback;
    config.pUserData           = this;
    if (bufferSize_ > 0) {
        config.periodSizeInFrames = bufferSize_;
    }

    ma_result result = g_audioDeviceFault.load(std::memory_order_relaxed)
            == (int)internal::AudioDeviceFaultForTests::OpenFails
        ? MA_FAILED_TO_OPEN_BACKEND_DEVICE : ma_device_init(ctxArg, &config, device);
    if (result != MA_SUCCESS) {
        diag_->recordInitFailure(AudioInitFailure::DeviceOpen, result, ctxArg->backend, requestedName);
        logError("AudioEngine") << "failed to initialize " << deviceDesc << " (result="
                                << (int)result << "); sounds will not play";
        delete device;
        return false;
    }

    // Use the granted native period, including backend format conversion.
    const int64_t periodNs = device->playback.internalSampleRate > 0
        ? (int64_t)((uint64_t)device->playback.internalPeriodSizeInFrames * 1000000000
                    / device->playback.internalSampleRate)
        : 0;
    diag_->stallTimeout.store(std::max<int64_t>(250000000, 4 * periodNs), std::memory_order_relaxed);
    diag_->lastCallbackFinished.store(AudioDiagnostics::clockNow(), std::memory_order_relaxed);
    diag_->running.store(true, std::memory_order_release);
    result = ma_device_start(device);
    if (result != MA_SUCCESS) {
        diag_->running.store(false, std::memory_order_release);
        diag_->recordInitFailure(AudioInitFailure::DeviceStart, result, ctxArg->backend, requestedName);
        logError("AudioEngine") << "failed to start " << deviceDesc << " (result="
                                << (int)result << "); sounds will not play";
        ma_device_uninit(device);
        delete device;
        return false;
    }

    device_ = device;
    initialized_ = true;
    diag_->initFailureDevice.clear();
    diag_->initFailure.store(0, std::memory_order_relaxed);

    if (g_engineBackendRequested == AudioBackend::Null) {
        logNotice("AudioEngine") << "audio backend: Null (requested); output is silent";
    }
    logNotice("AudioEngine") << "initialized (" << sampleRate_ << " Hz, " << channels_ << " ch, "
                             << (maxPolyphony_ > 0 ? "max " + std::to_string(maxPolyphony_) + " voices, "
                                                   : std::string("no voice cap, "))
                             << ma_get_backend_name(ctxArg->backend) << ": "
                             << device->playback.name << ")";

    // miniaudio's default backend order ends with the null backend, so with
    // no real backend context init() still succeeds on a silent device.
    if (ctxArg->backend == ma_backend_null && g_engineBackendRequested != AudioBackend::Null) {
        logWarning("AudioEngine") << "no usable audio backend; output is silent (miniaudio Null device)";
    }

    // Fire audioDeviceChanged with the resolved device's real info.
    // ma_device's playback.name is populated by ma_device_init even when
    // the caller didn't specify a device name (system default path).
    AudioDeviceChangedArgs args;
    args.deviceName   = std::string(device->playback.name);
    args.sampleRate   = sampleRate_;
    args.channels     = channels_;
    // The period the device runs with, in engine-rate frames: miniaudio
    // reports it at the device's native rate, while the event's sampleRate
    // is the engine rate, so bufferSize / sampleRate is the period in seconds.
    {
        const ma_uint32 period = device->playback.internalPeriodSizeInFrames;
        const ma_uint32 deviceRate = device->playback.internalSampleRate;
        args.bufferSize = (deviceRate > 0 && deviceRate != (ma_uint32)sampleRate_)
            ? (int)(((uint64_t)period * (uint64_t)sampleRate_ + deviceRate / 2) / deviceRate)
            : (int)period;
    }
    args.maxPolyphony = maxPolyphony_;   // 0 = unlimited

    // Use the selection ID: playback.id may be zeroed for the default.
    {
        ma_device_info* infos = nullptr;
        ma_uint32 count = 0;
        if (deviceIDPtr && ma_context_get_devices(ctxArg, &infos, &count,
                                                NULL, NULL) != MA_SUCCESS) {
            infos = nullptr;
            count = 0;
        }
        args.isDefaultDevice = internal::openedDeviceIsDefault(deviceIDPtr, infos, count);
    }

    diag_->deviceIsDefault = args.isDefaultDevice;
    audioDeviceChanged.notify(args);

    return true;
}

namespace {
std::vector<AudioDeviceInfo> listAudioDevices(ma_context* context, ma_device_type direction,
                                               AudioBackend backend) {
    std::vector<AudioDeviceInfo> result;
#ifdef __EMSCRIPTEN__
    // miniaudio exposes default placeholders, not browser device identities.
    // Do not present them as selectable physical devices.
    (void)context; (void)direction; (void)backend;
#else
    ma_context temporary;
    const bool probe = !context || (backend != AudioBackend::Default &&
                                    internal::audioBackendToMA(backend) != context->backend);
    if (probe) {
        if (initContext(&temporary, true, backend) != MA_SUCCESS) {
            logWarning("Audio") << "cannot enumerate the requested audio backend";
            return result;
        }
        context = &temporary;
    }
    ma_device_info* infos = nullptr;
    ma_uint32 count = 0;
    const auto status = direction == ma_device_type_playback
        ? ma_context_get_devices(context, &infos, &count, nullptr, nullptr)
        : ma_context_get_devices(context, nullptr, nullptr, &infos, &count);
    if (status == MA_SUCCESS) {
        result.reserve(count);
        for (ma_uint32 i = 0; i < count; ++i) {
            ma_device_info details{};
            const bool detailed = ma_context_get_device_info(context, direction, &infos[i].id, &details) == MA_SUCCESS;
            // Some backends do not copy basic enumeration fields into details.
            details.id = infos[i].id;
            std::strcpy(details.name, infos[i].name);
            if (!detailed) {
                details.isDefault = infos[i].isDefault;
                details.nativeDataFormatCount = 0;
            }
            result.push_back(internal::audioDeviceInfo(context->backend, details));
        }
    } else {
        if (probe) ma_context_uninit(&temporary);
        logWarning("Audio") << "audio device enumeration failed (result=" << status << ")";
        return result;
    }
    if (probe) ma_context_uninit(&temporary);
#endif
    return result;
}
} // namespace
std::vector<AudioDeviceInfo> AudioEngine::listDevices(AudioBackend backend) {
    return listAudioDevices(static_cast<ma_context*>(getInstance().context_), ma_device_type_playback, backend);
}
std::vector<AudioDeviceInfo> MicInput::listDevices(AudioBackend backend) {
    return listAudioDevices(static_cast<ma_context*>(AudioEngine::getInstance().context_), ma_device_type_capture, backend);
}

// ---------------------------------------------------------------------------
// migrateVoicesToNewRate — keep active voices alive across an engine
// sample-rate change.
//
// Eager voices: positionF tracks source-rate frames, so it's unaffected
// by an engine rate change. We just recompute rateRatio = source_rate /
// new_engine_rate so each output frame advances posF by the right amount.
//
// Streaming voices: the per-voice ma_decoder was configured to OUTPUT at
// the old engine rate, and the ring holds samples at that rate. Both are
// stale. We rebuild the StreamInstance from scratch (new decoder
// configured at newRate), seek it to the same wall-clock playback time
// (a stream whose length is unknown restarts from the beginning instead),
// and rejoin the StreamWorker. The old StreamInstance is dropped — its
// destructor uninits the old decoder. Worker's weak_ptr to it stops
// locking and the entry self-evicts on the next iteration.
//
// A rebuilt stream voice also sets SoundStream::sampleRate to the new rate. A
// stream without a rebuilt voice gets it from its next play().
//
// Called with the device stopped and mutex_ held, excluding diagnostic
// readers and other voice users as well as the audio callback.
// ---------------------------------------------------------------------------
void AudioEngine::migrateVoicesToNewRate(int oldRate, int newRate) {
    if (oldRate == newRate || oldRate <= 0 || newRate <= 0) return;

    for (auto& slot : playingSounds_) {
        if (!slot || !slot->buffer) continue;
        if (!slot->playing && !slot->paused) {
            // An ended voice is not rebuilt (nothing plays it again). It
            // keeps positionF, a pending seek's target and positionRateHz_
            // at the old rate, so Sound::getCurrentTime() reads the same time,
            // like an ended voice whose slot another play() took, which this
            // loop never sees.
            continue;
        }

        if (slot->buffer->kind() == SoundSource::Eager) {
            // Pitch-preserving rate change. positionF is source-rate frames.
            slot->rateRatio = (slot->buffer->sampleRate > 0)
                ? ((float)slot->buffer->sampleRate / (float)newRate)
                : 1.0f;
        } else {
            // Streaming voice — rebuild the per-voice decoder.
            auto* src = static_cast<SoundStream*>(slot->buffer.get());

            // Current playback time in seconds, from the rate positionF
            // counts: a pending seek's target, else the position played. The
            // new StreamInstance starts at that time with no request pending.
            int rate = slot->positionRateHz_.load(std::memory_order_relaxed);
            if (rate <= 0) rate = oldRate;
            double pos = slot->positionF;
            if (slot->stream) {
                const StreamInstance& old = *slot->stream;
                if (old.seekRequestSeq.load(std::memory_order_acquire)
                        != old.seekAppliedSeq.load(std::memory_order_acquire)) {
                    pos = old.seekTargetFrame.load(std::memory_order_relaxed);
                }
            }
            if (pos < 0.0) pos = 0.0;
            const double tSec = pos / (double)rate;

            // Build a fresh StreamInstance + decoder at the new rate.
            auto newStream = std::make_shared<StreamInstance>();
            // This is the same voice, not a new play's startup wait.
            newStream->playbackStarted = slot->stream && slot->stream->playbackStarted;
            ma_result r = (g_streamFault.load(std::memory_order_relaxed)
                               == (int)internal::StreamFaultForTests::ReopenFails)
                ? MA_IO_ERROR
                : newStream->openDecoder(*src, (ma_uint32)newRate);
            if (r != MA_SUCCESS) {
                diag_->voicesStoppedByReinit.fetch_add(1, std::memory_order_relaxed);
                logWarning("AudioEngine") << "stream playback migration failed for "
                                          << src->getPath()
                                          << " (result=" << (int)r << "); stopping the playback";
                slot->playing = false;
                // The voice ends here and keeps its position at the old rate
                // (positionRateHz_ stays). The request dies with the stream,
                // so a pending target becomes the position getCurrentTime()
                // reports, as it did before the re-init.
                slot->positionF = pos;
                // Drop the stale stream so its old decoder is destroyed.
                slot->stream.reset();
                continue;
            }

            double startFrame = 0.0;
            if (newStream->totalFramesInFile > 0) {
                // Seek to the same time in the new decoder's output frames,
                // clamped to the last frame like the worker's seeks (a target
                // past the end fails in dr_mp3). A failed seek leaves the
                // decoder at an unknown frame: halt the stream as the worker
                // does (one error log; a later setCurrentTime() retries).
                startFrame = newStream->clampSeekTarget(tSec * (double)newRate);
                const ma_result sr = newStream->seekDecoder((uint64_t)startFrame);
                if (sr != MA_SUCCESS) {
                    newStream->halt("seek to frame " + std::to_string((uint64_t)startFrame)
                                    + " failed after an engine re-init (result="
                                    + std::to_string((int)sr) + ")");
                }
            }
            // An unknown length (e.g. a FLAC whose STREAMINFO total is 0)
            // does not seek (there is no end to clamp to, as in seekVoice()):
            // the new decoder starts the file from the beginning, and
            // positionF says so.

            newStream->subFrame = 0.0;
            // writeFrame / readFrame default to 0; ring will be filled fresh by worker.

            // Swap in the new stream. The old StreamInstance's shared_ptr
            // refcount drops; if the worker still holds it locally via
            // refillOne's `sp`, it survives until that call returns, then
            // ~StreamInstance kills the old decoder.
            slot->stream = newStream;
            StreamWorker::getInstance().registerStream(newStream);

            // The decoder now outputs at the new rate, and so does the
            // stream's sampleRate (#449). The device is stopped, so the
            // mixer is not running; it never reads this field anyway.
            src->sampleRate = newRate;

            // Re-express positionF in new engine-rate frames so the
            // existing loop-modulo logic in mixStreamVoice keeps working.
            slot->positionF = startFrame;
            slot->positionRateHz_.store(newRate, std::memory_order_relaxed);
        }
    }
}

void AudioEngine::shutdown() {
    inputNotifyEnabled_.store(false); // close admission before draining #256
    // Read before the device is released: for a device opened by name, the
    // stop that releasing causes reaches AudioDeviceLoss::stopped(), which
    // clears initialized_ (cleared below for any device).
    const bool wasRunning = initialized_;
    if (device_) {
        ma_device* device = static_cast<ma_device*>(device_);
        ma_device_uninit(device);
        delete device;
        device_ = nullptr;
    }
    waitForCallbacks(false);
    diag_->lossPending.store(false, std::memory_order_release);
    diag_->reroutePending.store(false, std::memory_order_release);
    if (context_) {
        ma_context* ctx = static_cast<ma_context*>(context_);
        ma_context_uninit(ctx);
        delete ctx;
        context_ = nullptr;
    }

    // The audio thread is gone: its last meter values describe nothing now.
    resetMeters();

    // Log the drops still held back by the rate limit, so the exit path
    // does not lose them. Main thread only, like every diagnostics line.
    if (isMainThread()) reportDiagnostics(true);

    // Only a running engine announces its shutdown: the app's exit path
    // calls this unconditionally, also when audio was never used.
    if (wasRunning) logNotice("AudioEngine") << "shutdown";
    initialized_ = false;
}

void AudioEngine::mixAudio(float* buffer, int num_frames, int num_channels) {
    const auto t0 = std::chrono::steady_clock::now();
    mixAudioInternal(buffer, num_frames, num_channels);
    const auto finished = std::chrono::steady_clock::now();
    const double busy = std::chrono::duration<double>(finished - t0).count();

    // Audio-thread CPU usage: time spent mixing (playing sounds + audioOut
    // listeners) relative to the audio time this callback produced.
    AudioDiagnostics& d = *diag_;
    d.lastCallbackFinished.store(std::chrono::duration_cast<std::chrono::nanoseconds>(
        finished.time_since_epoch()).count(), std::memory_order_relaxed);
    const int rate = sampleRate_ > 0 ? sampleRate_ : DEFAULT_SAMPLE_RATE;
    const double audio = (double)num_frames / (double)rate;
    if (audio <= 0.0) return;
    const float cbLoad = (float)(busy / audio);
    if (cbLoad > d.loadWinMax) d.loadWinMax = cbLoad;
    d.loadBusy  += busy;
    d.loadAudio += audio;
    if (d.loadAudio >= 0.5) {
        d.cpuUsage.store((float)(d.loadBusy / d.loadAudio), std::memory_order_relaxed);
        d.cpuUsagePeak.store(d.loadWinMax, std::memory_order_relaxed);
        d.loadBusy = 0.0;
        d.loadAudio = 0.0;
        d.loadWinMax = 0.0f;
    }
}

// ---------------------------------------------------------------------------
// Callbacks in flight and the teardown barrier (#256)
// ---------------------------------------------------------------------------
namespace {
// audioOut / audioIn notifies running on this thread (nested when one device
// callback fires both). Non-zero only on the audio thread inside a listener,
// where waitForAudioCallbacks() must not wait for itself.
thread_local int t_callbackDepth = 0;

// How long waitForAudioCallbacks() waits. A buffer lasts ~1-100 ms, so a
// callback still running after this is stuck, not slow.
// Bound (realtime): the public callback barrier waits at most 1 s (steady clock). Overflow logs one Warning and is reported by the false return; framework teardown logs one Error and keeps draining.
constexpr std::chrono::seconds kCallbackIdleTimeout{1};
} // namespace

int AudioEngine::beginCallback() {
    ++t_callbackDepth;
    // seq_cst, like the barrier's epoch advance and slot load, and ordered
    // before the notify's load of the listener list: for a listener removed
    // before a barrier, either the barrier counts this callback and waits
    // for it, or this callback's notify no longer sees the listener.
    const int slot = (int)(callbackEpoch_.load() & 1u);
    callbacksInFlight_[slot].fetch_add(1);
    return slot;
}

void AudioEngine::endCallback(int slot) {
    // Release: what the listeners did happens-before the barrier returns.
    callbacksInFlight_[slot].fetch_sub(1, std::memory_order_release);
    --t_callbackDepth;
}

bool AudioEngine::waitForAudioCallbacks() {
    return waitForCallbacks(true);
}

namespace internal {
bool isInsideAudioCallback() { return t_callbackDepth > 0; }

void waitForAudioCallbacksNoTimeout() {
    AudioEngine::getInstance().waitForCallbacks(false);
}
} // namespace internal

bool AudioEngine::waitForCallbacks(bool giveUp) {
    if (t_callbackDepth > 0) return true;   // audio thread, inside a listener

    auto warnGaveUp = [] {
        logWarning("AudioEngine") << "waitForAudioCallbacks: an audioOut / audioIn "
            "listener has been running for over "
            << kCallbackIdleTimeout.count() << " s; continuing without "
            "waiting for it. Is it waiting on this thread (a lock held here, "
            "or work queued to it)?";
    };
    std::unique_lock<std::timed_mutex> lock(callbackBarrierMutex_, std::defer_lock);
    auto deadline = std::chrono::steady_clock::now() + kCallbackIdleTimeout;
    if (giveUp) {
        // A framework teardown may hold the mutex while it waits for a stuck
        // listener: the one-second limit covers this wait too.
        if (!lock.try_lock_until(deadline)) { warnGaveUp(); return false; }
    } else {
        lock.lock();
        deadline = std::chrono::steady_clock::now() + kCallbackIdleTimeout;
    }
    bool reported = false;
    // Advance the epoch so new callbacks count in the other slot, then wait
    // for the old slot to drain. Twice, so both slots are drained after the
    // caller's disconnect: a callback that read the epoch just before an
    // advance still counts in the slot it read.
    for (int pass = 0; pass < 2; ++pass) {
        const int slot = (int)(callbackEpoch_.fetch_add(1) & 1u);
        while (callbacksInFlight_[slot].load() != 0) {
            if (std::chrono::steady_clock::now() < deadline) {
                std::this_thread::yield();
                continue;
            }
            if (giveUp) {
                lock.unlock();
                warnGaveUp();
                return false;
            }
            // Framework teardown: keep waiting (a use-after-free would be
            // worse than a hang), and say why the app is stuck, once.
            if (!reported) {
                reported = true;
                lock.unlock();
                {
                    internal::TeardownSteps steps;
                    steps.run("audio barrier warning", [&] {
                        logError("AudioEngine") << "an audioOut / audioIn listener has not "
                            "returned for " << kCallbackIdleTimeout.count() << " s; the "
                            "teardown keeps waiting for it before it destroys anything the "
                            "listener may use. The listener is most likely waiting on the "
                            "main thread or on a lock.";
                    });
                }
                lock.lock();
                // A diagnostic listener or another barrier may have advanced
                // the epoch while unlocked. Drain both slots again under the
                // barrier lock before allowing teardown to release its owners.
                pass = -1;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// MicInput implementation (Native only - Web version in platform/web/tcMicInput_web.cpp)
// ---------------------------------------------------------------------------
#ifndef __EMSCRIPTEN__

namespace internal {
namespace {
struct MicTestBackend {
    MicOpen open;
    MicClose close;
    MicAuthorizationQuery authorization;
    MicPermissionRequest requestPermission;
};
MicTestBackend& micTestBackend() {
    static auto* backend = new MicTestBackend;
    return *backend;
}
void micNotificationCallback(const ma_device_notification* notification) {
    if (notification->type == ma_device_notification_type_stopped)
        micStopped(*static_cast<MicState*>(notification->pDevice->pUserData));
}
void micDataCallback(ma_device* device, void*, const void* input, ma_uint32 frames) {
    nameAudioWorker(device);
    if (input) static_cast<MicState*>(device->pUserData)->capture(static_cast<const float*>(input), frames);
}
MicStartResult openMic(MicState& state) {
    ma_context_config contextConfig = ma_context_config_init();
    contextConfig.coreaudio.noAudioSessionDeactivate = MA_TRUE;
    // Synthetic silence is valid only when explicitly requested.
    std::vector<ma_backend> backends;
    if (state.selectedDevice)
        backends.push_back(audioBackendToMA(state.selectedDevice->backend));
    else if (state.backend >= 0) backends.push_back(static_cast<ma_backend>(state.backend));
    else for (int backend = 0; backend < ma_backend_null; ++backend)
        backends.push_back(static_cast<ma_backend>(backend));
    ma_device_id selectedID{};
    ma_context* context = nullptr;
    if (state.selectedDevice) {
        context = new ma_context();
        auto result = ma_context_init(backends.data(), static_cast<ma_uint32>(backends.size()), &contextConfig, context);
        if (result != MA_SUCCESS) {
            delete context;
            logWarning("MicInput") << "requested capture backend is unavailable";
            return {false, "No usable microphone backend (miniaudio result=" + std::to_string(result) + ")"};
        }
        if (!findAudioDevice(context, ma_device_type_capture, &*state.selectedDevice, {}, selectedID)) {
            const std::string name = state.selectedDevice->name;
            ma_context_uninit(context);
            delete context;
            state.startFailureLogged = true;
            logWarning("MicInput") << "capture device '" << name << "' not found; startup failed";
            return {false, "Selected capture device not found"};
        }
        state.context = context;
    }
    auto* device = new ma_device();
    ma_device_config config = ma_device_config_init(ma_device_type_capture);
    config.capture.format = ma_format_f32;
    config.capture.channels = 1;
    config.capture.pDeviceID = state.selectedDevice ? &selectedID : nullptr;
    config.sampleRate = state.sampleRate;
    config.dataCallback = micDataCallback;
    config.notificationCallback = micNotificationCallback;
    config.pUserData = &state;
    // Without a device selection, try each backend's context AND device open,
    // as before. A selected backend still supplies only one entry.
    auto result = context ? ma_device_init(context, &config, device)
        : ma_device_init_ex(backends.data(), static_cast<ma_uint32>(backends.size()),
                            &contextConfig, &config, device);
    if (result != MA_SUCCESS) {
        delete device;
        return {false, "No usable microphone capture device (miniaudio result=" + std::to_string(result) +
            "); connect or enable a microphone and check input permissions"};
    }
    state.device = device;
    // Publish the granted rate before capture callbacks can read it.
    state.sampleRate = static_cast<int>(device->sampleRate);
    result = ma_device_start(device);
    if (result != MA_SUCCESS)
        return {false, "Capture device start failed (miniaudio result=" + std::to_string(result) + ")"};
    state.name = device->capture.name;
    return {true, {}};
}
void closeMic(MicState& state) {
    if (auto* device = static_cast<ma_device*>(state.device)) {
        ma_device_stop(device);
        ma_device_uninit(device);
        delete device;
        state.device = nullptr;
    }
    if (auto* context = static_cast<ma_context*>(state.context)) {
        ma_context_uninit(context);
        delete context;
        state.context = nullptr;
    }
}
}
void MicState::capture(const float* input, size_t frames) {
    audio(input, frames); // Keep MicInput's existing ring, releasing its lock first.
    auto& engine = AudioEngine::getInstance();
    AudioInBuffer buffer{input, static_cast<int>(frames), 1, sampleRate, framePosition};
    // The borrowed block must stay inline, inside the existing #256 barrier.
    const int slot = engine.beginCallback();
    // Enter the slot FIRST, then read both seq_cst admission flags. A stop or
    // shutdown either drains this notify or prevents it from starting.
    if (!cancelled.load() && engine.inputNotifyEnabled_.load())
        GuardedEventDelivery<AudioInBuffer>::notify(engine.audioIn, buffer, [] { return true; });
    engine.endCallback(slot);
    framePosition += frames;
}
void setMicBackendForTests(MicOpen open, MicClose close) {
    micTestBackend().open = std::move(open); micTestBackend().close = std::move(close);
}
void setMicAuthorizationForTests(MicAuthorizationQuery query, MicPermissionRequest request) {
    micTestBackend().authorization = std::move(query);
    micTestBackend().requestPermission = std::move(request);
}
void cancelMic(const std::shared_ptr<MicState>& state) {
    {
        std::lock_guard<std::mutex> lock(state->lifecycle);
        state->cancelled = true;
        // stop() passes any older unfinished cleanup past this workerless
        // state, rather than retaining it as part of the dependency chain.
        if (!state->lifecycleStarted) state->done = true;
    }
    state->changed.notify_all();
}
namespace {
void startMicLifecycle(const std::shared_ptr<MicState>& state, bool asynchronous) {
    { std::lock_guard<std::mutex> lock(state->lifecycle); state->lifecycleStarted = true; }
    startResourceLoad([state, asynchronous, open = micTestBackend().open, close = micTestBackend().close] {
        auto previous = std::move(state->predecessor);
        while (previous) {
            std::shared_ptr<MicState> earlier;
            {
                std::unique_lock<std::mutex> lock(previous->lifecycle);
                previous->changed.wait(lock, [&] { return previous->done; });
                // A failed thread launch leaves its predecessor here. Do not
                // bypass that older run's still-pending device cleanup.
                earlier = std::move(previous->predecessor);
            }
            previous = std::move(earlier);
        }
        if (state->runBound && !appRunIsAlive(state->run)) state->cancelled = true;
        MicStartResult result;
        try {
            if (!state->cancelled) {
                // Permission-only attempts never need a sample ring.
                state->ring.resize(MicInput::BUFFER_SIZE, 0.0f);
                result = open ? open(*state) : openMic(*state);
            }
        } catch (const std::exception& e) { result = {false, e.what()}; }
        if (state->runBound && !appRunIsAlive(state->run)) state->cancelled = true;
        const bool started = result.success; // listeners may edit the delivered result
        {
            std::lock_guard<std::mutex> lock(state->lifecycle);
            state->result = std::move(result);
            state->startupDone = true;
        }
        state->changed.notify_all();
        if (asynchronous) { completeMic(state); probeResourceLoad("mic-ready", {}); }
        if (started) {
            std::unique_lock<std::mutex> lock(state->lifecycle);
            state->changed.wait(lock, [&] { return state->cancelled.load(); });
        }
        // This SAME lifecycle thread owns every partial and successful cleanup.
        if (close) close(*state); else closeMic(*state);
        {
            std::lock_guard<std::mutex> lock(state->ringMutex);
            std::vector<float>().swap(state->ring);
        }
        {
            std::lock_guard<std::mutex> lock(state->lifecycle);
            state->done = true;
        }
        state->changed.notify_all();
    });
}
void failMicStart(const std::shared_ptr<MicState>& state, bool asynchronous, std::string message) {
    {
        std::lock_guard<std::mutex> lock(state->lifecycle);
        state->result = {false, std::move(message)};
        state->startupDone = state->done = true;
    }
    state->changed.notify_all();
    if (asynchronous) { completeMic(state); probeResourceLoad("mic-ready", {}); }
}
constexpr const char* micDenied = "Microphone access denied (System Settings → Privacy & Security → Microphone)";
} // namespace
void launchMic(const std::shared_ptr<MicState>& state, bool asynchronous) {
    // Device selection overrides the playback engine's backend, as in openMic.
    // Null capture never accesses a microphone and needs no platform consent.
    const bool nullCapture = state->selectedDevice
        ? state->selectedDevice->backend == AudioBackend::Null
        : state->backend == static_cast<int>(ma_backend_null);
    if (nullCapture) {
        startMicLifecycle(state, asynchronous);
        return;
    }
    // Query BEFORE even creating a capture context/device: CoreAudio can block
    // inside ma_device_init while the system consent dialog remains unanswered.
    const auto& backend = micTestBackend();
    const auto authorization = backend.authorization ? backend.authorization() :
#ifdef __APPLE__
        micAuthorizationPlatform();
#else
        MicAuthorization::Authorized;
#endif
    if (authorization == MicAuthorization::Denied || authorization == MicAuthorization::Restricted) {
        failMicStart(state, asynchronous, micDenied);
        return;
    }
    if (authorization == MicAuthorization::NotDetermined) {
        if (asynchronous) logNotice("MicInput") << "waiting for microphone permission (System Settings → Privacy & Security → Microphone)";
        // Neither the OS block nor the mailbox retains MicState/the user object.
        // Only main-thread delivery can launch a worker; exit discards delivery.
        auto completion = [weak = std::weak_ptr(state), asynchronous](bool granted) {
            if (!asynchronous) return; // sync start() requires an explicit retry
            auto pending = weak.lock();
            if (!pending || pending->cancelled || (pending->runBound && !appRunIsAlive(pending->run))) return;
            enqueueResourceLoad([weak, granted] {
                auto live = weak.lock();
                if (!live || live->cancelled || (live->runBound && !appRunIsAlive(live->run))) return;
                try {
                    if (granted) startMicLifecycle(live, true);
                    else failMicStart(live, true, micDenied);
                } catch (const std::exception& e) { failMicStart(live, true, e.what()); }
            });
        };
        if (backend.requestPermission) backend.requestPermission(std::move(completion));
#ifdef __APPLE__
        else requestMicPermissionPlatform(std::move(completion));
#endif
        if (!asynchronous) failMicStart(state, false, "permission requested; call start() again after granting");
        return;
    }
    startMicLifecycle(state, asynchronous);
}
} // namespace internal
int MicInput::selectedBackend() {
    const auto* context = static_cast<const ma_context*>(AudioEngine::getInstance().context_);
    // The playback engine can itself fall back to Null without an explicit
    // request. That must not turn a real microphone request into fake capture.
    return context && (context->backend != ma_backend_null || g_engineBackendRequested == AudioBackend::Null)
        ? static_cast<int>(context->backend) : -1;
}

#endif // !__EMSCRIPTEN__

} // namespace trussc
