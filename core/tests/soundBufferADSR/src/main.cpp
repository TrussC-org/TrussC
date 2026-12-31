#include <TrussC.h>
#include "../../common/tcCoreTest.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
using namespace tc;

bool checkEnvelope(int channelCount) {
    SoundBuffer buffer;
    buffer.channels = channelCount;
    buffer.sampleRate = 1000;
    buffer.numSamples = 1000;
    buffer.samples.assign(buffer.numSamples * channelCount, 1.0f);
    buffer.applyADSR(0.1f, 0.1f, 0.5f, 0.2f);

    // One second: attack [0,100), decay [100,200), sustain [200,800),
    // release [800,1000). All channels must follow this frame clock.
    const struct { size_t frame; float expected; } probes[] = {
        {0, 0.0f}, {50, 0.5f}, {100, 1.0f}, {150, 0.75f},
        {200, 0.5f}, {600, 0.5f}, {800, 0.5f}, {900, 0.25f},
        {999, 0.0025f}
    };
    for (const auto& probe : probes) {
        for (int channel = 0; channel < channelCount; ++channel) {
            const float actual = buffer.samples[probe.frame * channelCount + channel];
            if (std::abs(actual - probe.expected) > 0.00001f) {
                std::printf("FAIL: %d channels, frame %zu, channel %d: %g != %g\n",
                            channelCount, probe.frame, channel, actual, probe.expected);
                return false;
            }
        }
    }
    for (size_t frame = 0; frame < buffer.numSamples; ++frame) {
        for (int channel = 1; channel < channelCount; ++channel) {
            if (buffer.samples[frame * channelCount + channel] !=
                buffer.samples[frame * channelCount]) {
                std::printf("FAIL: channels differ at frame %zu\n", frame);
                return false;
            }
        }
    }
    std::printf("PASS: ADSR shapes all frames of a %d-channel buffer\n", channelCount);
    return true;
}
// Preserve the pre-optimization frame/channel implementation as a sample oracle.
void referenceADSR(SoundBuffer& buffer, float attack, float decay, float sustainLevel, float release) {
    if (buffer.samples.empty() || buffer.sampleRate == 0) return;
    float duration = (float)buffer.numSamples / buffer.sampleRate;
    float sustainTime = duration - attack - decay - release;
    if (sustainTime < 0) sustainTime = 0;
    for (size_t frame = 0; frame < buffer.numSamples; ++frame) {
        float t = (float)frame / buffer.sampleRate;
        float envelope = 0.0f;
        if (t < attack) envelope = t / attack;
        else if (t < attack + decay) {
            float dt = t - attack;
            envelope = 1.0f - (1.0f - sustainLevel) * (dt / decay);
        } else if (t < attack + decay + sustainTime) envelope = sustainLevel;
        else {
            float dt = t - (attack + decay + sustainTime);
            envelope = sustainLevel * (1.0f - dt / release);
            if (envelope < 0) envelope = 0;
        }
        for (int channel = 0; channel < buffer.channels; ++channel)
            buffer.samples[frame * buffer.channels + channel] *= envelope;
    }
}
bool exactChecks(FILE* capture) {
    int cases = 0;
    for (int channelCount : {1,2,4,8}) for (size_t frames : {size_t(0),size_t(1),size_t(64)})
        for (float attack : {0.0f,0.008f,0.016f,0.08f})
            for (float decay : {0.0f,0.008f,0.016f,0.08f})
                for (float release : {0.0f,0.008f,0.016f,0.08f})
                    for (float sustain : {0.0f,0.37f,1.0f}) {
                        SoundBuffer actual;
                        actual.channels = channelCount;
                        actual.sampleRate = 1000;
                        actual.numSamples = frames;
                        actual.samples.resize(frames * channelCount);
                        for (size_t i = 0; i < actual.samples.size(); ++i)
                            actual.samples[i] = float(int(i % 31) - 15) / 17.0f;
                        SoundBuffer expected(actual);
                        referenceADSR(expected,attack,decay,sustain,release);
                        actual.applyADSR(attack,decay,sustain,release);
                        const size_t bytes = actual.samples.size() * sizeof(float);
                        if (bytes && std::memcmp(actual.samples.data(),expected.samples.data(),bytes)) {
                            std::printf("FAIL: ADSR bit comparison: channels=%d frames=%zu A=%g D=%g S=%g R=%g\n",
                                channelCount,frames,attack,decay,sustain,release);
                            return false;
                        }
                        if (capture && bytes && std::fwrite(actual.samples.data(),1,bytes,capture) != bytes) return false;
                        ++cases;
                    }
    std::printf("PASS: %d ADSR cases bit-identical to frame/channel oracle\n",cases);
    return true;
}
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
    FILE* capture = nullptr;
    if (argc == 3 && std::strcmp(argv[1],"--capture") == 0) {
        capture = std::fopen(argv[2],"wb");
        if (!capture) return 1;
    }
    bool ok = exactChecks(capture);
    if (capture && std::fclose(capture) != 0) ok = false;
    for (int channelCount : {1, 2, 4}) {
        ok = checkEnvelope(channelCount) && ok;
    }
    return ok ? 0 : 1;
}
