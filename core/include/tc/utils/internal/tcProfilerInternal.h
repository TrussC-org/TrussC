#pragma once
#include "../tcProfiler.h"
#include <atomic>
#include <deque>
#include <typeinfo>
#include <unordered_map>
#include <limits>
#include <span>

namespace trussc::internal {

// SplitMix64 state belongs only to the sampler thread. Returns seconds in
// [0.5, 1.5] * baseSeconds; zero is also a valid seed.
double drawProfileInterval(uint64_t& state, double baseSeconds) noexcept;

// One host-owned slot, also used by inline Node dispatch in reload guests.
struct ProfileScope;
std::atomic<const ProfileScope*>& currentProfileScope() noexcept;
static_assert(std::atomic<const ProfileScope*>::is_always_lock_free);
struct ProfileScope {
    uint64_t instanceId;
    const std::type_info* type;
    ProfilePhase phase;
    const ProfileScope* prev;
    ProfileScope(uint64_t id, const std::type_info* ti, ProfilePhase p) noexcept
        : instanceId(id), type(ti), phase(p), prev(nullptr) {
        auto& current = currentProfileScope();
        prev = current.load(std::memory_order_relaxed);
        current.store(this, std::memory_order_release);
    }
    ~ProfileScope() { currentProfileScope().store(prev, std::memory_order_release); }
    ProfileScope(const ProfileScope&) = delete;
    ProfileScope& operator=(const ProfileScope&) = delete;
};

// Fixed depth is a crash guard, shared with deterministic frame-walk tests.
struct ProfileStack {
    std::array<uintptr_t, 256> addresses{};
    size_t count = 0;
    size_t lrSlot = std::numeric_limits<size_t>::max(); // No inserted LR by default.
    bool truncated = false;
};
// Capture owns no dynamic storage. Both backends publish these fields before
// the sampler resolves RTTI or symbols and enters the shared sample store.
struct RawProfileSample : ProfileStack {
    uint64_t id = 0;
    const std::type_info* type = nullptr;
    ProfilePhase phase = ProfilePhase::None;
    bool dropped = false;
};
enum class ProfileCaptureStatus { Idle, Requested, Complete };
struct ProfileCaptureSlot {
    RawProfileSample raw;
    std::atomic<ProfileCaptureStatus> status{ProfileCaptureStatus::Idle};
    std::atomic<unsigned> generation{0}; // Zero disables capture.
    unsigned requestGeneration = 0;
};
static_assert(std::atomic<ProfileCaptureStatus>::is_always_lock_free);
static_assert(std::atomic<unsigned>::is_always_lock_free);
bool profileStackContains(uintptr_t address, size_t bytes, uintptr_t begin, uintptr_t end) noexcept;
struct ProfileCodeRange { uintptr_t begin, end; };
void walkProfileStack(ProfileStack& stack, uintptr_t fp, uintptr_t begin, uintptr_t end,
    uintptr_t lr = 0, std::span<const ProfileCodeRange> executable = {}) noexcept;
#if defined(_WIN32) && defined(_MSC_VER) && defined(_M_X64) && !defined(_M_ARM64EC)
// Zeroed bytes after the copied stack; a corrupt unwind reads zeros, not other heap.
inline constexpr size_t winProfileCopySlack = 64 * 1024;
// Windows x64: unwinds a copy of the stack [originalRsp, originalRsp + bytes)
// with RtlVirtualUnwind. context points to a CONTEXT captured at originalRsp;
// stack-pointing registers and copied words are rewritten into the copy first,
// so the unwinder never reads the live stack. The leaf PC must already be in
// stack.addresses[0]. Call only while the source thread is running normally.
void unwindProfileStackCopy(ProfileStack& stack, const void* context, uint8_t* copy,
    size_t bytes, uintptr_t originalRsp) noexcept;
#endif
// Empty means missing/rejected. Validate the file range before touching bytes.
std::vector<uintptr_t> parseProfileFunctionStarts(std::span<const uint8_t> linkedit,
    uint64_t fileOffset, uint64_t dataOffset, uint64_t dataSize,
    uintptr_t textBegin, uintptr_t textEnd);
// Inputs are already demangled; also used by Linux synthetic tests.
ProfileFunction nameProfileFunction(uintptr_t lookup, const std::string& module,
    uintptr_t base, const std::string& symbol, uintptr_t symbolAddress, bool stub,
    std::span<const uintptr_t> functionStarts = {});

// Session-owned symbol tables. Only cache misses resolve names after resume.
// Samples retain indices instead of copying strings for every captured frame.
struct ProfileSymbols {
    static constexpr size_t noType = std::numeric_limits<size_t>::max();
    std::vector<ProfileFunction> functions;
    std::vector<std::string> types;
    std::unordered_map<uintptr_t, size_t> lookups;
    std::unordered_map<const std::type_info*, size_t> typeLookups;

    template<class Resolve>
    size_t function(uintptr_t pc, bool returnAddress, Resolve&& resolve) {
        // Return PCs point after the call; pc - 1 stays in the caller.
        const uintptr_t lookup = pc - (returnAddress && pc != 0 ? 1 : 0);
        if (auto it = lookups.find(lookup); it != lookups.end()) return it->second;
        const size_t index = functions.size();
        functions.push_back(resolve(lookup));
        lookups.emplace(lookup, index);
        return index;
    }
    template<class Resolve>
    size_t type(const std::type_info* ti, Resolve&& resolve) {
        if (!ti) return noType;
        if (auto it = typeLookups.find(ti); it != typeLookups.end()) return it->second;
        const size_t index = types.size();
        types.push_back(resolve(ti->name()));
        typeLookups.emplace(ti, index);
        return index;
    }
};

// Retirement records share the sample window; no Node ownership is needed.
struct ProfileSample {
    double time = 0;
    uint64_t id = 0;
    size_t type = ProfileSymbols::noType;
    ProfilePhase phase = ProfilePhase::None;
    bool retired = false, dropped = false, truncated = false;
    std::vector<size_t> frames; // Leaf-first indices into ProfileSymbols::functions.
};
// Internal benchmark diagnostics; all fields reset with the session.
struct ProfileStats {
    uint64_t suspends = 0, totalSuspendNs = 0, maxSuspendNs = 0;
    size_t retainedSampleBytes = 0, symbolBytes = 0, retainedSamples = 0;
    size_t maxStackCopyBytes = 0; // Windows: largest stack copy taken while suspended.
};
// Capacity accounting, excluding deque block slack and allocator metadata.
size_t profileSampleStorageBytes(const std::deque<ProfileSample>& samples) noexcept;
// Call on the main thread. Takes the store lock and computes storage on demand.
ProfileStats getProfileStats();

// After resume and symbolization, discard a stale LR pointing into the PC's function.
void dropProfileLinkRegister(ProfileSample& sample, const ProfileStack& stack, const ProfileSymbols& symbols);
void retireProfileNode(uint64_t id) noexcept;
void expireProfileSamples(std::deque<ProfileSample>& samples, double cutoff);
Profile aggregateProfile(const std::deque<ProfileSample>& samples, const ProfileSymbols& symbols, double begin, double end);

} // namespace trussc::internal
