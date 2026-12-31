#include <TrussC.h>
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
bool same(const SoundBuffer& a, const SoundBuffer& b) {
    return a.samples == b.samples && a.channels == b.channels &&
        a.sampleRate == b.sampleRate && a.numSamples == b.numSamples;
}
bool same(const LoadResult& a, const LoadResult& b) {
    return a.error == b.error && a.message == b.message;
}
#define CHECK_LOADER(Name) \
    template<class R> concept Can##Name = requires(SoundBuffer& b, R&& r) { b.Name(std::forward<R>(r)); }; \
    static_assert(Can##Name<vector<uint8_t>&> && Can##Name<const vector<uint8_t>&>); \
    static_assert(Can##Name<array<uint8_t, 4>&> && Can##Name<const array<uint8_t, 4>&>); \
    static_assert(Can##Name<span<uint8_t>> && Can##Name<span<const uint8_t>>); \
    static_assert(Can##Name<span<uint8_t, 4>> && Can##Name<span<const uint8_t, 4>>); \
    static_assert(!Can##Name<vector<char>&> && !Can##Name<vector<bool>&> && !Can##Name<list<uint8_t>&>); \
    static_assert(is_same_v<decltype(static_cast<LoadResult (SoundBuffer::*)(const void*, size_t)>(&SoundBuffer::Name)), LoadResult (SoundBuffer::*)(const void*, size_t)>); \
    static_assert(is_same_v<decltype(declval<SoundBuffer&>().Name(nullptr, 0)), LoadResult>); \
    static_assert(is_same_v<decltype(declval<SoundBuffer&>().Name(declval<uint8_t*>(), 4)), LoadResult>); \
    static_assert(is_same_v<decltype(declval<SoundBuffer&>().Name(declval<const uint8_t*>(), 4)), LoadResult>); \
    static_assert(is_same_v<decltype(declval<SoundBuffer&>().Name("bad", 3)), LoadResult>); \
    static_assert(is_same_v<decltype(declval<SoundBuffer&>().Name(declval<char*>(), 3)), LoadResult>);
CHECK_LOADER(loadWavFromMemory)
CHECK_LOADER(loadMp3FromMemory)
CHECK_LOADER(loadFlacFromMemory)
CHECK_LOADER(loadOggFromMemory)
CHECK_LOADER(loadAacFromMemory)
#undef CHECK_LOADER

template<class R> concept CanPcm = requires(SoundBuffer& b, R&& r) { b.loadPcmFromMemory(std::forward<R>(r), 1, 8000); };
static_assert(CanPcm<vector<uint8_t>&> && CanPcm<const vector<uint8_t>&>);
static_assert(CanPcm<array<uint8_t, 4>&> && CanPcm<const array<uint8_t, 4>&>);
static_assert(CanPcm<span<uint8_t>> && CanPcm<span<const uint8_t>>);
static_assert(CanPcm<span<uint8_t, 4>> && CanPcm<span<const uint8_t, 4>>);
static_assert(!CanPcm<vector<char>&> && !CanPcm<vector<float>&> && !CanPcm<list<uint8_t>&>);
// With no array range specialization and no non-template span overload, the
// legacy multi-argument array/brace expressions can only select the pointer API.
static_assert(!CanPcm<uint8_t (&)[4]> && !CanPcm<const uint8_t (&)[4]>);
template<class R> concept HasPcmRangeOverload = requires {
    static_cast<LoadResult (SoundBuffer::*)(R&&, int, int, int, bool)>(&SoundBuffer::loadPcmFromMemory<R>);
};
static_assert(HasPcmRangeOverload<vector<uint8_t>&> && HasPcmRangeOverload<span<const uint8_t>>);
static_assert(!HasPcmRangeOverload<uint8_t (&)[4]> && !HasPcmRangeOverload<const uint8_t (&)[4]>);
template<class B> concept HasPcmSpanOverload = requires {
    static_cast<LoadResult (B::*)(span<const uint8_t>, int, int, int, bool)>(&B::loadPcmFromMemory);
};
static_assert(!HasPcmSpanOverload<SoundBuffer>);
using PcmPointer = LoadResult (SoundBuffer::*)(const void*, size_t, int, int, int, bool);
static_assert(is_same_v<decltype(static_cast<PcmPointer>(&SoundBuffer::loadPcmFromMemory)), PcmPointer>);
static_assert(is_same_v<decltype(declval<SoundBuffer&>().loadPcmFromMemory(nullptr, 0, 1, 8000)), LoadResult>);
static_assert(is_same_v<decltype(declval<SoundBuffer&>().loadPcmFromMemory("\0\0", 2, 1, 8000)), LoadResult>);
static_assert(is_same_v<decltype(declval<SoundBuffer&>().loadPcmFromMemory(declval<char*>(), 2, 1, 8000)), LoadResult>);
static_assert(is_same_v<decltype(declval<SoundBuffer&>().loadPcmFromMemory(declval<uint8_t*>(), 2, 1, 8000)), LoadResult>);
static_assert(is_same_v<decltype(declval<SoundBuffer&>().loadPcmFromMemory(declval<const uint8_t*>(), 2, 1, 8000)), LoadResult>);
}
TC_CORE_TEST_MAIN() {
    const array<uint8_t, 48> wav{
        'R','I','F','F',40,0,0,0,'W','A','V','E','f','m','t',' ',
        16,0,0,0,1,0,1,0,0x40,0x1f,0,0,0x80,0x3e,0,0,2,0,16,0,
        'd','a','t','a',4,0,0,0,0,0x20,0,0xe0};
    SoundBuffer pointer, container;
    auto expected = pointer.loadWavFromMemory(wav.data(), wav.size());
    check("tiny WAV pointer decodes known PCM", expected && pointer.channels == 1 &&
          pointer.sampleRate == 8000 && pointer.numSamples == 2 && pointer.samples == vector<float>({0.25f, -0.25f}));
    vector<uint8_t> bytes(wav.begin(), wav.end());
    check("WAV vector equals pointer", same(container.loadWavFromMemory(bytes), expected) && same(pointer, container));
    check("WAV const array equals pointer", same(container.loadWavFromMemory(wav), expected) && same(pointer, container));
    check("WAV writable span equals pointer", same(container.loadWavFromMemory(span<uint8_t>(bytes)), expected) && same(pointer, container));
    check("WAV fixed const span equals pointer", same(container.loadWavFromMemory(span<const uint8_t, 48>(wav)), expected) && same(pointer, container));
    check("WAV mutable pointer equals const pointer", same(container.loadWavFromMemory(bytes.data(), bytes.size()), expected) && same(pointer, container));
    array<uint8_t, 4> pcm{0,0x20,0,0xe0};
    expected = pointer.loadPcmFromMemory(pcm.data(), pcm.size(), 1, 8000);
    bytes.assign(pcm.begin(), pcm.end());
    check("PCM vector equals pointer", expected && same(container.loadPcmFromMemory(bytes, 1, 8000), expected) && same(pointer, container));
    check("PCM array equals pointer", same(container.loadPcmFromMemory(pcm, 1, 8000), expected) && same(pointer, container));
    check("PCM span equals pointer", same(container.loadPcmFromMemory(span<const uint8_t>(pcm), 1, 8000), expected) && same(pointer, container));
    uint8_t legacyPcm[4]{0,0x20,0,0xe0};
    const uint8_t constLegacyPcm[4]{0,0x20,0,0xe0};
    check("PCM pointer baseline has main's channels, rate, and sample count", expected &&
          pointer.channels == 1 && pointer.sampleRate == 8000 && pointer.numSamples == 2);
#define LEGACY_PCM(Data) \
    check("PCM " #Data " int byte count selects pointer", same(container.loadPcmFromMemory(Data, 4, 1, 8000), expected) && same(pointer, container)); \
    check("PCM " #Data " sizeof byte count selects pointer", same(container.loadPcmFromMemory(Data, sizeof(Data), 1, 8000), expected) && same(pointer, container)); \
    check("PCM " #Data " explicit bit depth selects pointer", same(container.loadPcmFromMemory(Data, 4, 1, 8000, 16), expected) && same(pointer, container));
    LEGACY_PCM(legacyPcm)
    LEGACY_PCM(constLegacyPcm)
#undef LEGACY_PCM
    const array<uint8_t, 4> big{0x20,0,0xe0,0};
    check("PCM explicit bit depth and byte order forwarded", container.loadPcmFromMemory(big, 1, 8000, 16, true) && same(pointer, container));
    const array<uint8_t, 4> floating{0,0,0x80,0x3e};
    expected = pointer.loadPcmFromMemory(floating.data(), floating.size(), 1, 8000, 32);
    check("PCM float bytes forwarded", same(container.loadPcmFromMemory(floating, 1, 8000, 32), expected) && same(pointer, container));
    bytes.pop_back();
    expected = pointer.loadPcmFromMemory(bytes.data(), bytes.size(), 1, 8000);
    check("PCM incomplete frame preserves samples", !expected && same(container.loadPcmFromMemory(bytes, 1, 8000), expected) && same(pointer, container));
    vector<uint8_t> empty;
    expected = pointer.loadPcmFromMemory(nullptr, 0, 1, 8000);
    check("PCM empty equals nullptr zero", same(container.loadPcmFromMemory(empty, 1, 8000), expected) && same(pointer, container));
    check("PCM braced null selects pointer and matches empty baseline",
          same(container.loadPcmFromMemory({}, 0, 1, 8000), expected) && same(pointer, container) &&
          container.channels == 1 && container.sampleRate == 8000 && container.numSamples == 0);
    char chars[2]{};
    expected = pointer.loadPcmFromMemory(chars, sizeof(chars), 1, 8000);
    check("PCM char buffer and literal remain pointer calls", same(container.loadPcmFromMemory("\0\0", 2, 1, 8000), expected) && same(pointer, container));
#define INVALID(Name) \
    expected = pointer.Name(nullptr, 0); \
    check(#Name " empty equals nullptr zero", same(container.Name(empty), expected) && same(pointer, container)); \
    expected = pointer.Name("bad", 3); \
    bytes = {'b','a','d'}; \
    check(#Name " invalid vector equals pointer", same(container.Name(bytes), expected) && same(pointer, container)); \
    check(#Name " invalid array equals pointer", same(container.Name(array<uint8_t, 3>{'b','a','d'}), expected) && same(pointer, container)); \
    check(#Name " invalid span equals pointer", same(container.Name(span<const uint8_t>(bytes)), expected) && same(pointer, container)); \
    char bad[] = "bad"; \
    check(#Name " char buffer equals literal pointer", same(container.Name(bad, 3), expected) && same(pointer, container));
    { INVALID(loadWavFromMemory) }
    { INVALID(loadMp3FromMemory) }
    { INVALID(loadFlacFromMemory) }
    { INVALID(loadOggFromMemory) }
#ifndef __EMSCRIPTEN__
    { INVALID(loadAacFromMemory) }
#endif
#undef INVALID
    return failures ? 1 : 0;
}
