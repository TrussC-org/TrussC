#include <TrussC.h>
#include "../../common/tcCoreTest.h"

#include <cmath>
#include <cstdio>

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
} // namespace

TC_CORE_TEST_MAIN() {
    bool ok = true;
    for (int channelCount : {1, 2, 4}) {
        ok = checkEnvelope(channelCount) && ok;
    }
    return ok ? 0 : 1;
}
