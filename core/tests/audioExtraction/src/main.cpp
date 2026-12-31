#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cstdio>

namespace {
struct ExtractionPlayer : tc::VideoPlayer {
    mutable int calls = 0;
    std::vector<uint8_t> extractAudioData() const override {
        ++calls;
        return {1, 2, 3};
    }
};

// The compatibility call is intentional; all production callers use the new name.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
bool compatibilityCheck(const tc::VideoPlayerBase& player) {
    return player.getAudioData() == std::vector<uint8_t>{1, 2, 3};
}
#if defined(_MSC_VER)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif
} // namespace

TC_CORE_TEST_MAIN() {
    ExtractionPlayer player;
    const tc::VideoPlayerBase& base = player;
    const bool passed = base.extractAudioData() == std::vector<uint8_t>{1, 2, 3} &&
        compatibilityCheck(base) && player.calls == 2;
    std::printf("extraction and deprecated forwarder dispatch virtually: %s\n", passed ? "PASS" : "FAIL");
    return passed ? 0 : 1;
}
