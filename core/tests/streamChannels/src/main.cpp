#include <TrussC.h>
#include "../../common/tcCoreTest.h"

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <random>
#include <stdexcept>
#include <vector>

namespace {
using namespace tc;
constexpr int kRate = 48000;
int failures = 0;
void check(const char* name, bool ok) {
    std::printf("%s: %s\n", name, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}

// Exact, distinct PCM levels expose channel loss or an incorrect ring stride.
bool fixture(const fs::path& path, int channels) {
    constexpr int frames = 22000;
    std::ofstream f(path, std::ios::binary);
    auto u16 = [&](uint16_t v) { f.put((char)v); f.put((char)(v >> 8)); };
    auto u32 = [&](uint32_t v) { u16((uint16_t)v); u16((uint16_t)(v >> 16)); };
    const uint32_t bytes = frames * channels * 2;
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVEfmt ", 8);
    u32(16); u16(1); u16((uint16_t)channels); u32(kRate);
    u32(kRate * channels * 2); u16((uint16_t)(channels * 2)); u16(16);
    f.write("data", 4); u32(bytes);
    for (int i = 0; i < frames; ++i)
        for (int c = 0; c < channels; ++c) u16((uint16_t)((c + 1) * 2048));
    return (bool)f;
}

void verify(Sound& sound, const std::vector<float>& expected, int framesNeeded = 512, bool resume = false) {
    auto& engine = AudioEngine::getInstance();
    std::mutex mutex;
    std::condition_variable ready;
    int frames = 0;
    bool started = false;
    bool correct = true;
    auto listener = engine.audioOut.listen([&](AudioOutBuffer& block) {
        std::lock_guard<std::mutex> lock(mutex);
        int audibleFrames = 0;
        bool blockCorrect = block.channels == (int)expected.size();
        for (int i = 0; i < block.frameCount; ++i) {
            const float* p = block.data + i * block.channels;
            bool audible = false;
            for (int c = 0; c < block.channels; ++c) audible |= p[c] != 0.0f;
            if (!audible) continue; // worker startup / refill can emit silence
            ++audibleFrames;
            for (int c = 0; c < block.channels && c < (int)expected.size(); ++c)
                blockCorrect &= std::fabs(p[c] - expected[c]) < 0.0001f;
        }
        if (!started) {
            // A block mixed before play/seek can still arrive here. After a
            // rate change, the decoder's resampler also has a startup transient.
            // Wait for an audible, correctly routed block before auditing;
            // once started, every subsequent audible sample must match.
            if (!audibleFrames || !blockCorrect) return;
            started = true;
        }
        frames += audibleFrames;
        correct &= blockCorrect;
        ready.notify_one();
    });
    if (resume) {
        sound.resume();
        internal::setStreamFaultForTests(internal::StreamFaultForTests::None);
    }
    else sound.play();
    {
        std::unique_lock<std::mutex> lock(mutex);
        const bool received = ready.wait_for(lock, std::chrono::seconds(5), [&] {
            return frames >= framesNeeded;
        });
        check("expected routed samples received", received && correct);
        if (!received || !correct) {
            std::printf("  received %d/%d frames; routing correct: %s\n",
                        frames, framesNeeded, correct ? "yes" : "no");
        }
    }
    sound.stop();
    listener.disconnect();
    engine.waitForAudioCallbacks();
}

// Only a successful atomic creation establishes ownership for cleanup.
class FixtureDirectory {
public:
    fs::path path;
    FixtureDirectory() {
        std::random_device random;
        for (int attempt = 0; attempt < 100; ++attempt) {
            auto candidate = fs::temp_directory_path() /
                ("streamChannels-" + std::to_string(random()) + "-" + std::to_string(random()));
            if (fs::create_directory(candidate)) {
                path = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("Cannot create streamChannels fixture directory");
    }
    ~FixtureDirectory() {
        std::error_code error;
        fs::remove_all(path, error);
    }
    FixtureDirectory(const FixtureDirectory&) = delete;
    FixtureDirectory& operator=(const FixtureDirectory&) = delete;
};
} // namespace

TC_CORE_TEST_MAIN() {
    auto& engine = AudioEngine::getInstance();
    AudioSettings settings;
    settings.backend = AudioBackend::Null;
    settings.sampleRate = kRate;
    settings.channels = 6;
    settings.bufferSize = 256;
    check("six-channel null engine", engine.init(settings));
    const FixtureDirectory fixtures;
    const auto& dir = fixtures.path;
    for (int channels : {1, 2, 4}) {
        const auto path = dir / (std::to_string(channels) + ".wav");
        check("PCM fixture", fixture(path, channels));
        Sound eager, stream;
        check("eager loads", (bool)eager.load(path));
        check("stream loads", (bool)stream.loadStream(path));
        eager.setLoop(true);
        stream.setLoop(true);
        std::vector<float> expected(6, 0.0f);
        for (int c = 0; c < 6; ++c)
            expected[c] = channels == 1 ? 0.0625f : (c < channels ? (c + 1) * 0.0625f : 0.0f);
        verify(eager, expected);
        // More than two ring capacities, and one file length: wrap and loop.
        verify(stream, expected, 40000);
        eager.setMixMode(MixMode::DownmixMono);
        stream.setMixMode(MixMode::DownmixMono);
        expected.assign(6, (channels + 1) * 0.03125f);
        verify(eager, expected);
        verify(stream, expected);
        if (channels == 4) {
            const std::vector<std::vector<int>> map{{2}, {3}, {0, 1}, {-1, 4}, {}, {3}};
            eager.setChannelMap(map);
            stream.setChannelMap(map);
            eager.setChannelGains({1, 0.5f, 1, 1, 1, 1});
            stream.setChannelGains({1, 0.5f, 1, 1, 1, 1});
            eager.setPan(0.5f);
            stream.setPan(0.5f);
            expected = {0.09375f, 0.125f, 0.1875f, 0, 0, 0.25f};
            verify(eager, expected);
            verify(stream, expected);
            // Reopen the same multi-channel source at a different engine rate.
            stream.play();
            stream.pause();
            settings.sampleRate = 44100;
            settings.channels = 2;
            // Hold the migrated decoder's first refill until verify listens,
            // so its resampling startup transient cannot escape observation.
            internal::setStreamFaultForTests(internal::StreamFaultForTests::Stalls);
            check("two-channel engine reinit", engine.init(settings));
            expected.resize(2);
            stream.setCurrentTime(0.1f);
            verify(stream, expected, 40000, true);
        }
    }
    engine.shutdown();
    return failures ? 1 : 0;
}
