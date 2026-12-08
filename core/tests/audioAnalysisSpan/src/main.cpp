#include <TrussC.h>
#include "tc/sound/tcMicInputInternal.h"
#include "../../common/tcCoreTest.h"
#include <array>
#include <cstdio>
#include <list>
namespace {
using namespace tc;
using namespace std;
int failures = 0;
void check(const char* label, bool ok) {
    printf("%s: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
#define CHECK_MEMBER(Owner, Name) \
    template<class R> concept Can##Owner = requires(Owner& b, R&& r) { b.Name(std::forward<R>(r)); }; \
    static_assert(Can##Owner<vector<float>&> && Can##Owner<array<float, 4>&>); \
    static_assert(Can##Owner<span<float>> && Can##Owner<span<float, 4>> && Can##Owner<const span<float>&>); \
    static_assert(!Can##Owner<const vector<float>&> && !Can##Owner<const array<float, 4>&>); \
    static_assert(!Can##Owner<span<const float>> && !Can##Owner<span<const float, 4>>); \
    static_assert(!Can##Owner<vector<uint8_t>&> && !Can##Owner<list<float>&>); \
    static_assert(is_same_v<decltype(static_cast<size_t (Owner::*)(float*, size_t)>(&Owner::Name)), size_t (Owner::*)(float*, size_t)>); \
    static_assert(is_same_v<decltype(declval<Owner&>().Name(nullptr, 0)), size_t>); \
    static_assert(is_same_v<decltype(declval<Owner&>().Name(declval<float*>(), 4)), size_t>);
CHECK_MEMBER(AudioEngine, getAnalysisBuffer)
CHECK_MEMBER(MicInput, getBuffer)
#undef CHECK_MEMBER
#define CHECK_GLOBAL(Name) \
    template<class R> concept Can##Name = requires(R&& r) { Name(std::forward<R>(r)); }; \
    static_assert(Can##Name<vector<float>&> && Can##Name<array<float, 4>&>); \
    static_assert(Can##Name<span<float>> && Can##Name<span<float, 4>> && Can##Name<const span<float>&>); \
    static_assert(!Can##Name<const vector<float>&> && !Can##Name<const array<float, 4>&>); \
    static_assert(!Can##Name<span<const float>> && !Can##Name<span<const float, 4>>); \
    static_assert(!Can##Name<vector<uint8_t>&> && !Can##Name<list<float>&>); \
    static_assert(is_same_v<decltype(static_cast<size_t (*)(float*, size_t)>(&Name)), size_t (*)(float*, size_t)>); \
    static_assert(is_same_v<decltype(Name(nullptr, 0)), size_t>); \
    static_assert(is_same_v<decltype(Name(declval<float*>(), 4)), size_t>);
CHECK_GLOBAL(getAudioAnalysisBuffer)
CHECK_GLOBAL(getMicAnalysisBuffer)
#undef CHECK_GLOBAL
// Const output pointers, char buffers and literals never compiled for these
// writable-float pointer APIs; they remain rejected by the container APIs.
template<class Pointer> concept CanOutputPointer = requires(Pointer p) {
    getAudioAnalysisBuffer(p, 4); getMicAnalysisBuffer(p, 4);
    declval<AudioEngine&>().getAnalysisBuffer(p, 4); declval<MicInput&>().getBuffer(p, 4);
};
static_assert(!CanOutputPointer<const float*> && !CanOutputPointer<char*> && !CanOutputPointer<const char*>);

template<class Read> void compare(const char* label, Read read, size_t cap, bool running) {
    vector<float> expected(cap + 3, 42), actual = expected;
    const size_t count = read(expected.data(), expected.size());
    check(label, count == (running ? cap : 0) && read(actual) == count && actual == expected && actual[cap] == 42);
    array<float, 4> small{42, 42, 42, 42}, reference = small;
    const size_t smallCount = read(reference.data(), reference.size());
    check("array equals pointer", read(small) == smallCount && small == reference);
    small.fill(42);
    check("fixed span equals pointer", read(span<float, 4>(small)) == smallCount && small == reference);
    small.fill(42);
    const span<float> view(small);
    check("const view with writable elements equals pointer", read(view) == smallCount && small == reference);
    vector<float> empty;
    check("empty and nullptr zero return zero", read(empty) == 0 && read(span<float>(empty)) == 0 && read(nullptr, 0) == 0);
}
}
TC_CORE_TEST_MAIN() {
    getMainThreadId();
    auto& engine = AudioEngine::getInstance();
    auto output = [&]<class... Args>(Args&&... args) { return engine.getAnalysisBuffer(std::forward<Args>(args)...); };
    auto globalOutput = []<class... Args>(Args&&... args) { return getAudioAnalysisBuffer(std::forward<Args>(args)...); };
    auto& mic = getMicInput();
    auto input = [&]<class... Args>(Args&&... args) { return mic.getBuffer(std::forward<Args>(args)...); };
    auto globalInput = []<class... Args>(Args&&... args) { return getMicAnalysisBuffer(std::forward<Args>(args)...); };
    engine.shutdown();
    mic.stop();
    compare("stopped engine preserves destination", output, AudioEngine::ANALYSIS_BUFFER_SIZE, false);
    compare("stopped global output preserves destination", globalOutput, AudioEngine::ANALYSIS_BUFFER_SIZE, false);
    compare("stopped mic preserves destination", input, MicInput::BUFFER_SIZE, false);
    compare("stopped global mic preserves destination", globalInput, MicInput::BUFFER_SIZE, false);
    AudioSettings settings;
    settings.backend = AudioBackend::Null;
    check("Null output starts without hardware", engine.init(settings));
    if (engine.isInitialized()) {
        // Null output is silent: consecutive snapshots are deterministic even
        // while the callback runs. The oversized suffix must stay untouched.
        compare("engine caps count and matches pointer", output, AudioEngine::ANALYSIS_BUFFER_SIZE, true);
        compare("global output caps count and matches pointer", globalOutput, AudioEngine::ANALYSIS_BUFFER_SIZE, true);
    }
    engine.shutdown();
    compare("shutdown output returns zero", globalOutput, AudioEngine::ANALYSIS_BUFFER_SIZE, false);
#ifndef __EMSCRIPTEN__
    internal::setMicAuthorizationForTests([] { return internal::MicAuthorization::Authorized; }, {});
    internal::setMicBackendForTests([](internal::MicState&) { return MicStartResult{true, {}}; }, [](internal::MicState&) {});
    check("fake mic starts without hardware", mic.start(8000));
    if (mic.isRunning()) {
        vector<float> signal(MicInput::BUFFER_SIZE + 7);
        for (size_t i = 0; i < signal.size(); ++i) signal[i] = float(i) / 8192;
        mic.onAudioData(signal.data(), signal.size());
        compare("mic caps count and matches pointer", input, MicInput::BUFFER_SIZE, true);
        compare("global mic caps count and matches pointer", globalInput, MicInput::BUFFER_SIZE, true);
        array<float, 4> latest{};
        check("mic copies latest samples in order", mic.getBuffer(latest) == 4 && equal(latest.begin(), latest.end(), signal.end() - 4));
    }
    mic.stop();
    internal::setMicBackendForTests({}, {});
    internal::setMicAuthorizationForTests({}, {});
#endif
    compare("stopped mic after capture returns zero", globalInput, MicInput::BUFFER_SIZE, false);
    return failures ? 1 : 0;
}
