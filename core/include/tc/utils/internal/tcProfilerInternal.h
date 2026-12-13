#pragma once
#include "tcProfileScope.h"
#if TC_PROFILER
#include "../tcJson.h"
#include <atomic>
#include <chrono>
#include <deque>
#include <functional>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <limits>
#include <memory>
#include <span>
#include <iosfwd>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

namespace trussc::internal {

std::string shortProfileName(std::string_view name);

void recordProfileFrame(std::chrono::steady_clock::time_point start = {});

// SplitMix64 state belongs only to the sampler thread. Returns seconds in
// [0.5, 1.5] * baseSeconds; zero is also a valid seed.
double drawProfileInterval(uint64_t& state, double baseSeconds) noexcept;
// Preserve phase for small overruns; discard a backlog exceeding one interval.
std::chrono::steady_clock::time_point nextProfileDeadline(
    std::chrono::steady_clock::time_point deadline, std::chrono::steady_clock::time_point now,
    std::chrono::steady_clock::duration interval) noexcept;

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
    ProfilePhase phase = ProfilePhase::Count;
    bool scoped = false, dropped = false;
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
// No main scope/ambient reads. Unknown bounds retain only PC, marked truncated.
// macOS requires caller-owned copy storage; other platforms ignore it.
void captureProfileOtherContext(RawProfileSample& raw, uintptr_t pc, uintptr_t fp,
    uintptr_t lr, uintptr_t begin, uintptr_t end,
    std::span<const ProfileCodeRange> executable, std::span<uint8_t> copy = {}) noexcept;
#if defined(_WIN32) && defined(_MSC_VER) && defined(_M_X64) && !defined(_M_ARM64EC)
// Counts actual NT system-query calls (including buffer growth retries).
extern std::atomic<uint64_t> profileWindowsNtQueries;
extern std::atomic<double> profileWindowsSecondsPerCycleForTest;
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
// Non-ILT names pass through; malformed ILT names return nullopt.
std::optional<std::string_view> parseProfileIltTarget(std::string_view symbol);
// Internal symbol provenance; public function rows keep their existing layout.
struct ProfileResolvedFunction : ProfileFunction {
    bool knownSymbol;
    ProfileResolvedFunction(ProfileFunction row = {}, bool known = true)
        : ProfileFunction(std::move(row)), knownSymbol(known) {}
};
// Null for unknown/runtime rows. One immutable owning name per published symbol,
// shared by detached read snapshots, including across reset/restart.
std::shared_ptr<const std::string> profileEntrySymbol(const ProfileFunction& row, bool knownSymbol = true);
// Inputs are already demangled; also used by Linux synthetic tests.
ProfileResolvedFunction nameProfileFunction(uintptr_t lookup, const std::string& module,
    uintptr_t base, const std::string& symbol, uintptr_t symbolAddress, bool stub,
    std::span<const uintptr_t> functionStarts = {});

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && \
    (defined(__x86_64__) || defined(__aarch64__))
// Production state predicate, also used by the headless cost probe.
bool profileLinuxThreadRunning(int fd) noexcept;
// Sampler-owned, bound only after validating a pinned task directory. Numeric
// CPU clocks are advisory; capture still validates the retained incarnation.
struct ProfileLinuxCpuClock {
    int clockId = 0;
    uint64_t previous = 0;
    bool active = false, observed = false, lastReadValid = false;
    void bind(int tid) noexcept;
    void retire() noexcept { active = false; observed = false; }
    bool advanced() noexcept;
    bool observe(bool success, uint64_t value) noexcept;
};
// Shared stream path for procfs collection and deterministic maps fixtures.
std::vector<ProfileCodeRange> parseLinuxProfileMappings(std::istream& input);
struct ProfileElfSymbol {
    uintptr_t start = 0, end = 0;
    std::string name;
};
struct ProfileElfPlt {
    uintptr_t start = 0, end = 0;
    size_t headerSize = 0;
    std::vector<size_t> targets; // Indices into pltNames; empty means section fallback.
};
struct ProfileElfImage {
    std::vector<ProfileElfPlt> plt;
    std::vector<std::string> pltNames; // One demangled name per distinct dynamic st_name.
    std::vector<ProfileElfSymbol> symbols;
    std::vector<uintptr_t> starts; // Decoded .eh_frame_hdr initial locations.
    size_t bytesRead = 0; // Internal read-path diagnostics, including section headers.
};
size_t profileElfStorageBytes(const ProfileElfImage& image);
// One-shot cold-read hook for deterministic sampler/store-lock tests.
extern std::atomic<void(*)()> profileElfBeforeReadForTest;
// Empty table means missing/rejected. ELF values are translated by load bias.
ProfileElfImage parseProfileElf(std::span<const uint8_t> bytes, uintptr_t bias);
std::vector<uintptr_t> parseProfileElfStarts(std::span<const uint8_t> bytes, uintptr_t address);
std::optional<ProfileFunction> nameProfileElfStub(const ProfileElfImage& image, uintptr_t lookup,
    const std::string& module, uintptr_t base);
const ProfileElfSymbol* findProfileElfSymbol(const ProfileElfImage& image, uintptr_t lookup);
#endif

#if defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))
struct ProfileMachImage {
    uintptr_t textBegin = 0, textEnd = 0;
    std::vector<uintptr_t> starts;
};
// One-shot cold-lookup hook for deterministic sampler/store-lock tests.
extern std::atomic<void(*)()> profileMachBeforeResolveForTest;
// Optional benchmark observer, called for non-main samples after resume.
extern std::atomic<void(*)(uint64_t, size_t, bool)> profileMachSampleForTest;
inline constexpr size_t machProfileStackCopyBytes = 32 * 1024;
// No locks or allocation: usable immediately after a failed resume.
bool profileMachThreadGone(uint32_t port, int resumeError) noexcept;
#endif

// One-shot sampler discovery hook; runs outside suspend windows and the store lock.
extern std::atomic<void(*)()> profileSamplerDiscoveryForTest;

// Loader notifications never touch profiler state or initialize the sampler.
void profileImagesChanged() noexcept;
uint64_t profileImageEpoch() noexcept;
size_t profileStringBytes(const std::string& text);

// Session-owned symbol tables. Only cache misses resolve names after resume.
// Samples retain indices instead of copying strings for every captured frame.
struct ProfileSymbols {
    static constexpr size_t noType = std::numeric_limits<size_t>::max();
    std::vector<ProfileFunction> functions;
    std::vector<std::shared_ptr<const std::string>> entrySymbols; // Parallel immutable eligible names.
    uint64_t imageEpoch = 0;
    std::vector<std::string> types;
    std::unordered_map<uintptr_t, size_t> lookups;
    std::unordered_map<const std::type_info*, size_t> typeLookups;
    // Append-only rows retain their string allocations across image refreshes.
    // Container capacities/buckets are read in O(1); only nested storage is summed.
    size_t stringBytes = 0;
    void accountFunction(size_t index) {
        const auto& fn = functions[index];
        stringBytes += profileStringBytes(fn.name) + profileStringBytes(fn.module);
        if (const auto& entry = entrySymbols[index])
            stringBytes += sizeof(std::string) + profileStringBytes(*entry);
    }
    void accountType(size_t index) { stringBytes += profileStringBytes(types[index]); }
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && \
    (defined(__x86_64__) || defined(__aarch64__))
    // First mapped PT_LOAD address distinguishes concurrently retained guests.
    std::unordered_map<uintptr_t, ProfileElfImage> elfImages;
    size_t elfBytes = 0;
    void addElfImage(uintptr_t base, ProfileElfImage image) {
        const auto [it, inserted] = elfImages.emplace(base, std::move(image));
        if (inserted) elfBytes += profileElfStorageBytes(it->second);
    }
#endif
#if defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))
    std::unordered_map<uintptr_t, ProfileMachImage> machImages;
#endif

    // Sampler only, after resume and before any store lock. Retain resolved rows.
    bool refreshImages() {
        const auto epoch = profileImageEpoch();
        if (epoch == imageEpoch) return false;
        lookups.clear();
        typeLookups.clear(); // Guest RTTI addresses can also be reused.
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && \
    (defined(__x86_64__) || defined(__aarch64__))
        elfImages.clear();
        elfBytes = 0;
#endif
#if defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))
        machImages.clear();
#endif
        imageEpoch = epoch;
        return true;
    }
    template<class Resolve>
    size_t function(uintptr_t pc, bool returnAddress, Resolve&& resolve) {
        // Return PCs point after the call; pc - 1 stays in the caller.
        const uintptr_t lookup = pc - (returnAddress && pc != 0 ? 1 : 0);
        if (auto it = lookups.find(lookup); it != lookups.end()) return it->second;
        const size_t index = functions.size();
        auto row = resolve(lookup);
        bool known = true; // Synthetic/public rows have no resolver provenance.
        if constexpr (requires { row.knownSymbol; }) known = row.knownSymbol;
        auto entry = profileEntrySymbol(row, known);
        functions.push_back(std::move(row));
        try { entrySymbols.push_back(std::move(entry)); }
        catch (...) { functions.pop_back(); throw; }
        accountFunction(index);
        lookups.emplace(lookup, index);
        return index;
    }
    template<class Resolve>
    size_t type(const std::type_info* ti, Resolve&& resolve) {
        if (!ti) return noType;
        if (auto it = typeLookups.find(ti); it != typeLookups.end()) return it->second;
        const size_t index = types.size();
        types.push_back(resolve(ti->name()));
        accountType(index);
        typeLookups.emplace(ti, index);
        return index;
    }
};
size_t profileSymbolStorageBytes(const ProfileSymbols& symbols);
// Reference traversal for storage-accounting regression tests.
size_t recountProfileSymbolStorageBytes(const ProfileSymbols& symbols);

#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && \
    (defined(__x86_64__) || defined(__aarch64__))
ProfileResolvedFunction symbolizeProfileElf(uintptr_t lookup, ProfileSymbols& cache);
#endif

// Entries have stable addresses across table rehashes. Only retained samples
// own references; readers copy selected stacks before releasing the store lock.
struct ProfileStackEntry {
    std::vector<size_t> frames; // Leaf-first symbol indices.
    bool truncated = false;
    size_t hash = 0;
    mutable size_t references = 0;
};
struct ProfileStackKey { std::span<const size_t> frames; bool truncated; size_t hash; };
struct ProfileStackHash {
    using is_transparent = void;
    size_t operator()(const ProfileStackEntry& entry) const noexcept { return entry.hash; }
    size_t operator()(const ProfileStackKey& key) const noexcept { return key.hash; }
};
struct ProfileStackEqual {
    using is_transparent = void;
    bool operator()(const ProfileStackEntry& a, const ProfileStackEntry& b) const noexcept;
    bool operator()(const ProfileStackEntry& a, const ProfileStackKey& b) const noexcept;
    bool operator()(const ProfileStackKey& a, const ProfileStackEntry& b) const noexcept { return (*this)(b, a); }
};
struct ProfileStacks {
    std::unordered_set<ProfileStackEntry, ProfileStackHash, ProfileStackEqual> entries;
    const ProfileStackEntry* intern(std::vector<size_t>&& frames, bool truncated);
    void release(const ProfileStackEntry* entry) noexcept;
};
// Retirement/dropped records have no stack and require no interning.
struct ProfileSample {
    double time = 0;
    uint64_t id = 0;
    size_t type = ProfileSymbols::noType;
    ProfilePhase phase = ProfilePhase::Count;
    bool scoped = false, retired = false, dropped = false;
    const ProfileStackEntry* stack = nullptr;
};
// Temporary post-resume symbolization buffer, never retained in the deque.
struct ProfileCapturedSample : ProfileSample {
    bool truncated = false;
    std::vector<size_t> frames;
};
// Intern + push is transactional: a failed deque allocation releases its reference.
void storeProfileSample(std::deque<ProfileSample>& samples, ProfileStacks& stacks, ProfileCapturedSample&& sample);
// Internal benchmark diagnostics; all fields reset with the session.
struct ProfileLinuxStatReads {
    uint64_t skipped = 0, performed = 0;
};
struct ProfileStats {
    uint64_t suspends = 0, totalSuspendNs = 0, maxSuspendNs = 0;
    size_t retainedSampleBytes = 0, symbolBytes = 0, retainedSamples = 0;
    size_t maxStackCopyBytes = 0; // Windows: largest stack copy taken while suspended.
    std::unordered_map<uint64_t, ProfileLinuxStatReads> linuxStatReads; // By profiler thread ID.
};
// Sample objects + unique entry objects/frame capacities + hash bucket capacity.
// Excludes deque block slack and implementation-specific node/allocator overhead.
size_t profileSampleStorageBytes(const std::deque<ProfileSample>& samples, const ProfileStacks& stacks) noexcept;
// Call on the main thread. Takes the store lock and computes storage on demand.
ProfileStats getProfileStats();

// After resume and symbolization, discard a stale LR pointing into the PC's function.
void dropProfileLinkRegister(ProfileCapturedSample& sample, const ProfileStack& stack, const ProfileSymbols& symbols);
void retireProfileNode(uint64_t id) noexcept;
void expireProfileSamples(std::deque<ProfileSample>& samples, ProfileStacks& stacks, double cutoff);
// Reset/restart discard records and their stack table together.
void clearProfileSamples(std::deque<ProfileSample>& samples, ProfileStacks& stacks);

struct ProfileCountedStack {
    std::vector<size_t> frames; // Indices into the snapshot's compact symbol rows.
    uint64_t samples = 0;
    std::array<uint64_t, static_cast<size_t>(ProfilePhase::Count)> byPhase{};
};
struct ProfileLifecycleStack {
    std::vector<ProfileFunction> frames; // Leaf first, resolved by the existing symbolizer.
    std::array<uint64_t, 6> byPhase{}; // Setup, update, draw, events, audio, threads.
};
struct ProfileEntryCount {
    size_t function = ProfileSymbols::noType; // Outermost eligible function, or none.
    uint64_t samples = 0;
};
struct ProfileThreadEntries {
    std::vector<ProfileEntryCount> stacks; // Unique retained stacks and live counts; no sample scan.
};
struct ProfileReadSnapshot {
    std::vector<ProfileLifecycleStack> lifecycleStacks; // All threads, independent of selected profiler view.
    std::vector<ProfileThreadEntries> threadEntries; // Parallel to profile.threads; whole retained window.
    std::vector<std::shared_ptr<const std::string>> entrySymbols; // Needed names, owned once at publish.
    bool main = true; // Non-main snapshots suppress main-only edges.
    Profile profile; // Quality and attribution counts; functions/edges computed later.
    std::vector<ProfileCountedStack> stacks; // First selected occurrence order.
    std::vector<ProfileFunction> functions; // Only referenced symbol rows, no store pointers.
};
// Add main phase counts (threadSlot=-1), or audio/thread samples (4/5).
void appendProfileLifecycle(ProfileReadSnapshot& target, const ProfileReadSnapshot& source, int threadSlot);
// Dense rows ordered by (address, module, name); identical functions share a row.
// This view borrows only from its owning snapshot, never from the store.
struct ProfileDenseFunctions {
    std::vector<uint32_t> indices;
    std::vector<const ProfileFunction*> functions;
    explicit ProfileDenseFunctions(const ProfileReadSnapshot& snapshot);
};
double profileCpuTimestampForTest(uint64_t thread);
std::deque<std::pair<double, double>> profileCpuPointsForTest(uint64_t thread);
double profileCpuSeconds(const std::deque<std::pair<double, double>>& cpu, bool alive, double begin, double end);

// Main-stage snapshot only; aggregation remains independent of profiler state.
ProfileReadSnapshot snapshotProfile(double seconds, uint64_t thread = 0, bool lifecycle = false);
// Main-stage validation, before a control action such as stop.
void validateProfileThread(uint64_t thread);
// Platform discovery supplies an incarnation token that changes when a native
// ID is reused. Rows persist until start replaces the run; reset keeps IDs.
uint64_t registerProfileThread(uint64_t native, uint64_t incarnation, std::string name);
// Post-capture seam: timestamps must be chronological for each thread. Symbols
// are interned into the shared session tables; all Node attribution is stripped.
void appendProfileThreadSample(uint64_t thread, ProfileCapturedSample sample,
    std::span<const ProfileFunction> functions);
Json profileSnapshotToJson(const ProfileReadSnapshot&, bool supported, int topN, bool tree, uint64_t minSamples);
// Count records/attribution and copy only selected unique paths and symbols.
ProfileReadSnapshot countProfileSamples(const std::deque<ProfileSample>& samples,
    const ProfileSymbols& symbols, double begin, double end);
Profile aggregateProfile(const ProfileReadSnapshot& snapshot);
Json profileCallTree(const ProfileReadSnapshot& snapshot, uint64_t minSamples);
Profile aggregateProfile(const std::deque<ProfileSample>& samples, const ProfileSymbols& symbols, double begin, double end);

// The visitor and all function/edge/tree computation run AFTER releasing the lock.
using ProfileFramesVisitor = std::function<void(const ProfileReadSnapshot&)>;
Profile readProfile(double seconds, const ProfileFramesVisitor& visitor = {});

} // namespace trussc::internal

#else
#include <typeinfo>
namespace trussc::internal {
inline void retireProfileNode(uint64_t) noexcept {}
inline void profileImagesChanged() noexcept {}
} // namespace trussc::internal
#endif // TC_PROFILER
