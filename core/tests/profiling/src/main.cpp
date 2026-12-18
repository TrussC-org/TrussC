#include <TrussC.h>
#include "tc/utils/internal/tcProfilerInternal.h"
#include "tc/utils/internal/tcProfilerWinState.h"
#include "../../common/tcCoreTest.h"
#include <cstdio>
#include <cmath>
#include <stdexcept>
#include <random>
#include <map>
#include <set>
#include <tuple>
#include <condition_variable>
#include <ctime>
#include "tc/utils/internal/tcProfileClassify.h"

#if defined(__linux__)
#include <fstream>
#include <sstream>
#include <sys/syscall.h>
#include <unistd.h>
namespace naming_fixture {
static std::string comm() {
    std::ifstream file("/proc/self/task/" + std::to_string(syscall(SYS_gettid)) + "/comm");
    std::string name; std::getline(file, name); return name;
}
class OscReceiver : public tc::Thread {
public:
    using Thread::Thread;
    std::promise<std::string> result;
    ~OscReceiver() { waitForThread(); }
    void threadedFunction() override { result.set_value(comm()); }
};
template<class Check> void run(Check check) {
    for (const auto& name : {std::string(), std::string("img-loader"), std::string("12345678901234567890"), std::string("abcdefghijklmnあ")}) {
        OscReceiver worker(name);
        const auto expected = name.empty() ? "OscReceiver" : name == "abcdefghijklmnあ" ? "abcdefghijklmn" : name.substr(0, 15);
        int warnings = 0;
        auto log = tc::getLogger().onLog.listen([&](tc::LogEventArgs& e) {
            if (e.level == tc::LogLevel::Warning && e.message.find("Thread name truncated") != std::string::npos) ++warnings;
        });
        auto result = worker.result.get_future(); worker.startThread();
        check(result.get() == expected && worker.getThreadName() == expected, "Thread name: native comm and recorded name");
        worker.waitForThread();
        check(warnings == (name.size() > 15 ? 1 : 0), "one warning per truncated naming call");
    }
    OscReceiver worker("initial"); worker.setThreadName("loader");
    check(worker.getThreadName() == "loader", "set/getThreadName before start");
    auto result = worker.result.get_future(); worker.startThread();
    check(result.get() == "loader", "configured name applied by worker"); worker.waitForThread();
    std::promise<std::string> raw; auto value = raw.get_future();
    std::thread thread([&] { tc::setCurrentThreadName("osc-recv"); raw.set_value(comm()); });
    check(value.get() == "osc-recv", "raw std::thread calling-thread name"); thread.join();
    check(tc::internal::defaultThreadName("Thread") == "tc-thread", "stable empty/base default");
}
}
#endif

#if TC_PROFILER

namespace trussc::internal { bool checkGuestProfileScope(const ProfileScope*); }

#if defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))
#include <pthread.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#define TC_TEST_MACH_PROFILER 1
#else
#define TC_TEST_MACH_PROFILER 0
#endif

#if (defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && (defined(__aarch64__) || defined(__x86_64__)))
#define TC_TEST_LINUX_PROFILER 1
#include <sys/resource.h>
#include <sched.h>
#include <cerrno>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <filesystem>
#include <fstream>
#include <bit>
#include <csignal>
#include <poll.h>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/syscall.h>
#include <unistd.h>

// Internal linkage deliberately excludes this function from dladdr.
static __attribute__((noinline)) uint64_t tcProfilerLinuxBusy(uint64_t value) {
    for (unsigned i = 0; i < 2000000; ++i) {
        value = value * 1664525 + 1013904223;
        asm volatile("" : "+r"(value));
    }
    return value;
}
#else
#define TC_TEST_LINUX_PROFILER 0
#endif

#if defined(_WIN32) && defined(_MSC_VER) && defined(_M_X64) && !defined(_M_ARM64EC)
#define TC_TEST_WIN_PROFILER 1
#include <windows.h>
#include <intrin.h>
#include <filesystem>
#include <thread>
// Fixtures for real main-thread sampling. Each function does work after its
// call so the optimizer cannot turn the chain into tail calls.
extern "C" __declspec(noinline) uint64_t tcProfilerWinLeaf(uint64_t value) {
    // No calls and no stack use: x64 MSVC emits no unwind data for it in
    // optimized builds, exercising the [RSP] return-address path.
    for (unsigned i = 0; i < 4000000; ++i) value = (value * 1664525 + 1013904223) ^ (value >> 7);
    return value;
}
extern "C" __declspec(noinline) uint64_t tcProfilerWinChainC(uint64_t value) {
    volatile uint64_t sink = value;
    for (unsigned i = 0; i < 4000000; ++i) sink = sink * 1664525 + 1013904223;
    return sink;
}
extern "C" __declspec(noinline) uint64_t tcProfilerWinChainB(uint64_t value) {
    volatile uint64_t after = tcProfilerWinChainC(value);
    return after ^ (after >> 3);
}
extern "C" __declspec(noinline) uint64_t tcProfilerWinChainA(uint64_t value) {
    volatile uint64_t after = tcProfilerWinChainB(value + 1);
    return after ^ (after >> 5);
}
extern "C" __declspec(noinline) uint64_t tcProfilerWinLeafCaller(uint64_t value) {
    volatile uint64_t after = tcProfilerWinLeaf(value);
    return after + 3;
}
// Captures the current context and stack, then unwinds the copy.
extern "C" __declspec(noinline) size_t tcProfilerWinCopyUnwind(tc::internal::ProfileStack& stack,
    std::vector<uint8_t>& copy) {
    CONTEXT context{};
    RtlCaptureContext(&context);
    const auto* tib = reinterpret_cast<const NT_TIB*>(NtCurrentTeb());
    const uintptr_t base = reinterpret_cast<uintptr_t>(tib->StackBase);
    const size_t bytes = base - context.Rsp;
    copy.assign(bytes + tc::internal::winProfileCopySlack, 0);
    std::memcpy(copy.data(), reinterpret_cast<const void*>(context.Rsp), bytes);
    stack.addresses[stack.count++] = context.Rip;
    tc::internal::unwindProfileStackCopy(stack, &context, copy.data(), bytes, context.Rsp);
    return bytes;
}
extern "C" __declspec(noinline) size_t tcProfilerWinCopyUnwindCaller(tc::internal::ProfileStack& stack,
    std::vector<uint8_t>& copy) {
    volatile size_t bytes = tcProfilerWinCopyUnwind(stack, copy);
    return bytes + 0;
}
#else
#define TC_TEST_WIN_PROFILER 0
#endif
#if TC_TEST_LINUX_PROFILER || TC_TEST_MACH_PROFILER || TC_TEST_WIN_PROFILER
#include "../fixtures/reloadHost.h"
#endif

namespace {
using namespace tc;
using namespace tc::internal;
int failures = 0;
void check(bool ok, const char* description) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", description);
    if (!ok) ++failures;
}
#if TC_TEST_LINUX_PROFILER
// Linux ASan's use-after-return instrumentation moves local ProfileScope objects to
// a fake stack (confirmed with GCC in the Weekly configuration). Native capture
// deliberately accepts only the target's OS stack or the static ambient scope:
// relaxing that validation, or calling ASan runtime helpers from a signal handler
// / suspended-thread window, would break its safety contract. Exclude only the
// real-capture stack-scope attribution expectations; direct scope, aggregation,
// function/stack capture, ambient Idle and worker checks still run under ASan.
#if defined(__SANITIZE_ADDRESS__)
constexpr bool sampledScopeExpected = false;
#elif defined(__has_feature)
#if __has_feature(address_sanitizer)
constexpr bool sampledScopeExpected = false;
#else
constexpr bool sampledScopeExpected = true;
#endif
#else
constexpr bool sampledScopeExpected = true;
#endif
void checkSampledScope(bool ok, const char* description) {
    if (sampledScopeExpected) check(ok, description);
    else std::printf("SKIP (ASan fake stack): %s\n", description);
}
template<class Predicate> bool waitForProfile(Predicate predicate) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    do {
        if (predicate(getProfile())) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}
#endif
ProfileSymbols symbols;
// Construction helpers retain the old, convenient frame-vector syntax. Every
// read below goes through the real intern/store/count/compute path.
using SyntheticSample = ProfileCapturedSample;
struct SyntheticStore {
    ProfileStacks stacks;
    std::deque<ProfileSample> samples;
    explicit SyntheticStore(const std::deque<SyntheticSample>& input) {
        for (auto entry : input) storeProfileSample(samples, stacks, std::move(entry));
    }
};
Profile readSyntheticProfile(const std::deque<SyntheticSample>& samples, const ProfileSymbols& symbols, double begin, double end) {
    SyntheticStore store(samples);
    return aggregateProfile(store.samples, symbols, begin, end);
}
Json syntheticTree(const std::deque<SyntheticSample>& samples, const ProfileSymbols& symbols, double begin, double end, uint64_t min) {
    SyntheticStore store(samples);
    return profileCallTree(store.samples, symbols, begin, end, min);
}
void expireSyntheticSamples(std::deque<SyntheticSample>& samples, double cutoff) {
    SyntheticStore store(samples);
    expireProfileSamples(store.samples, store.stacks, cutoff);
    samples.erase(samples.begin(), samples.begin() + (samples.size() - store.samples.size()));
}
void measurementStats() {
    ProfileStacks stacks;
    std::deque<ProfileSample> samples;
    check(profileSampleStorageBytes(samples, stacks) == 0, "empty sample storage is zero");
    ProfileCapturedSample a; a.frames = {1, 2};
    ProfileCapturedSample b; b.frames.reserve(9); b.frames.push_back(3);
    storeProfileSample(samples, stacks, std::move(a));
    storeProfileSample(samples, stacks, std::move(b));
    storeProfileSample(samples, stacks, ProfileCapturedSample{});
    size_t frameCapacity = 0;
    for (const auto& entry : stacks.entries) frameCapacity += entry.frames.capacity();
    const size_t stackBytes = stacks.entries.size() * sizeof(ProfileStackEntry) + frameCapacity * sizeof(size_t)
        + stacks.entries.bucket_count() * sizeof(void*);
    check(profileSampleStorageBytes(samples, stacks) == 3 * sizeof(ProfileSample) + stackBytes,
        "sample bytes include unique frame capacity, entries and hash buckets");
    samples.back().time = 1;
    expireProfileSamples(samples, stacks, 0.5);
    check(samples.size() == 1 && stacks.entries.size() == 1 && samples.front().stack->frames.empty(),
        "sample bytes exclude expired samples and freed frame entries");
    ProfileStats stats{7, 123, 40, 1000, 2000, 10, 0, {}};
    stats = {};
    check(stats.suspends == 0 && stats.totalSuspendNs == 0 && stats.maxSuspendNs == 0 &&
        stats.retainedSampleBytes == 0 && stats.symbolBytes == 0 && stats.retainedSamples == 0,
        "session stats reset all counters and storage fields");
    resetProfiling();
    const auto reset = getProfileStats();
    check(reset.suspends == 0 && reset.totalSuspendNs == 0 && reset.maxSuspendNs == 0 &&
        reset.retainedSampleBytes == 0 && reset.retainedSamples == 0, "profiler reset clears measurement stats");
}
void interning() {
    ProfileStacks stacks;
    std::deque<ProfileSample> samples;
    auto append = [&](double time, std::vector<size_t> frames, bool truncated = false) {
        ProfileCapturedSample entry; entry.time = time; entry.frames = std::move(frames); entry.truncated = truncated;
        storeProfileSample(samples, stacks, std::move(entry));
    };
    append(1, {0, 1}); append(2, {0, 1});
    const auto* shared = samples[0].stack;
    check(shared == samples[1].stack && shared->references == 2 && stacks.entries.size() == 1,
        "equal frame sequences share one entry with two retained references");
    append(3, {1, 0}); append(4, {0, 1}, true);
    check(stacks.entries.size() == 3 && samples[2].stack != shared && samples[3].stack != shared,
        "frame order and truncation distinguish stack entries");
    expireProfileSamples(samples, stacks, 2);
    check(stacks.entries.size() == 3 && samples.front().stack == shared && shared->references == 1,
        "expiry keeps shared stack while one retained sample remains");
    ProfileSymbols cache; cache.functions = {{"leaf", {}, "app", 1}, {"root", {}, "app", 2}};
    const auto snapshot = countProfileSamples(samples, cache, 2, 4);
    expireProfileSamples(samples, stacks, 3);
    check(stacks.entries.size() == 2, "expiry frees shared entry when its last sample expires");
    expireProfileSamples(samples, stacks, 5);
    check(samples.empty() && stacks.entries.empty(), "expiry frees every last retained stack");
    cache = {};
    check(aggregateProfile(snapshot).samples == 3 && profileCallTree(snapshot, 1).size() == 2,
        "snapshot owns frames and names after source expiry and symbol reset");
    append(6, {0}); append(7, {1}); append(8, {0});
    clearProfileSamples(samples, stacks); // The helper called by reset/restart.
    check(samples.empty() && stacks.entries.empty() && profileSampleStorageBytes(samples, stacks) == 0,
        "reset clears samples, all stack entries and bucket capacity");
    ProfileCapturedSample dropped; dropped.dropped = true; dropped.frames = {0};
    storeProfileSample(samples, stacks, std::move(dropped));
    ProfileCapturedSample retired; retired.retired = true;
    storeProfileSample(samples, stacks, std::move(retired));
    check(stacks.entries.empty() && !samples[0].stack && !samples[1].stack,
        "dropped and retirement records need no stack entry");
}
using ReferenceFunctionKey = std::tuple<uintptr_t, std::string, std::string>;
ReferenceFunctionKey referenceFunctionKey(const ProfileFunction& function) {
    return {function.address, function.module, function.name};
}
Profile referenceProfile(const std::deque<SyntheticSample>& samples, const ProfileSymbols& symbols, double begin, double end) {
    Profile out;
    out.seconds = std::max(0.0, end - begin);
    std::map<ReferenceFunctionKey, ProfileFunction> functions;
    using EdgeKey = std::pair<ReferenceFunctionKey, ReferenceFunctionKey>;
    std::map<EdgeKey, ProfileEdge> edges;
    std::map<uint64_t, ProfileNode> nodes;
    std::map<std::string, ProfileClass> classes;
    std::map<std::string, std::set<uint64_t>> instances;
    std::set<uint64_t> retired;
    // Death after a selected subwindow still determines current liveness.
    for (const auto& sample : samples) if (sample.retired) retired.insert(sample.id);
    for (const auto& sample : samples) {
        if (sample.retired || sample.time < begin || sample.time > end) continue;
        if (sample.dropped) { ++out.dropped; continue; }
        ++out.samples;
        if (!sample.scoped) ++out.unattributed;
        if (sample.truncated) ++out.truncated;
        std::set<ReferenceFunctionKey> seen;
        std::set<EdgeKey> seenEdges;
        for (size_t i = 0; i < sample.frames.size(); ++i) {
            const auto& frame = symbols.functions[sample.frames[i]];
            auto [it, added] = functions.try_emplace(referenceFunctionKey(frame), frame);
            auto& fn = it->second;
            if (added) { fn.self = fn.total = 0; fn.shortName = shortProfileName(fn.name); }
            if (i == 0) ++fn.self;
            if (seen.insert(referenceFunctionKey(frame)).second) ++fn.total;
            if (i + 1 < sample.frames.size()) {
                const auto& caller = symbols.functions[sample.frames[i + 1]];
                const EdgeKey key{referenceFunctionKey(caller), referenceFunctionKey(frame)};
                if (seenEdges.insert(key).second) {
                    auto [edge, inserted] = edges.try_emplace(key,
                        ProfileEdge{caller.name, frame.name, shortProfileName(caller.name), shortProfileName(frame.name), caller.address, frame.address, 0});
                    ++edge->second.samples;
                }
            }
        }
        if (sample.type == ProfileSymbols::noType) continue; // Includes Present with no current Node.
        const auto& type = symbols.types[sample.type];
        const auto phase = static_cast<size_t>(sample.phase);
        auto& cls = classes[type];
        cls.type = type;
        ++cls.samples;
        ++cls.byPhase[phase];
        instances[type].insert(sample.id);
        if (retired.contains(sample.id)) continue; // Fold into class only.
        auto& node = nodes[sample.id];
        node.id = sample.id;
        node.type = type;
        ++node.samples;
        ++node.byPhase[phase];
    }
    for (auto& [address, fn] : functions) out.functions.push_back(std::move(fn));
    for (auto& [key, edge] : edges) out.edges.push_back(std::move(edge));
    for (auto& [id, node] : nodes) out.nodes.push_back(std::move(node));
    for (auto& [type, cls] : classes) {
        cls.instances = instances[type].size();
        out.classes.push_back(std::move(cls));
    }
    std::stable_sort(out.functions.begin(), out.functions.end(), [](const auto& a, const auto& b) {
        return a.self != b.self ? a.self > b.self : a.total > b.total;
    });
    std::stable_sort(out.edges.begin(), out.edges.end(), [](const auto& a, const auto& b) {
        if (a.samples != b.samples) return a.samples > b.samples;
        if (a.caller != b.caller) return a.caller < b.caller;
        return a.callee < b.callee;
    });
    std::stable_sort(out.nodes.begin(), out.nodes.end(), [](const auto& a, const auto& b) { return a.samples > b.samples; });
    std::stable_sort(out.classes.begin(), out.classes.end(), [](const auto& a, const auto& b) { return a.samples > b.samples; });
    return out;
}
Json referenceTree(const std::deque<SyntheticSample>& samples, const ProfileSymbols& symbols,
    double begin, double end, uint64_t minSamples) {
    struct TreeNode {
        const ProfileFunction* function = nullptr;
        uint64_t samples = 0, self = 0;
        std::map<ReferenceFunctionKey, TreeNode> children;
    };
    TreeNode root;
    // Match the first retained occurrence used for names/modules by aggregateProfile.
    std::map<ReferenceFunctionKey, const ProfileFunction*> functions;
    for (const auto& sample : samples) {
        if (sample.retired || sample.dropped || sample.time < begin || sample.time > end) continue;
        for (auto index : sample.frames) {
            const auto& function = symbols.functions[index];
            functions.try_emplace(referenceFunctionKey(function), &function);
        }
        auto* node = &root;
        for (auto it = sample.frames.rbegin(); it != sample.frames.rend(); ++it) {
            const auto address = referenceFunctionKey(symbols.functions[*it]);
            node = &node->children[address];
            node->function = functions.at(address);
            ++node->samples;
        }
        if (!sample.frames.empty()) ++node->self;
    }
    auto emit = [&](auto&& emit, const TreeNode& parent) -> Json {
        Json siblings = Json::array();
        uint64_t otherSamples = 0, otherSelf = 0;
        for (const auto& [address, node] : parent.children) {
            if (node.samples < minSamples) {
                otherSamples += node.samples;
                otherSelf += node.self;
                continue;
            }
            std::ostringstream hex; hex << "0x" << std::hex << node.function->address;
            siblings.push_back({{"name", node.function->name}, {"module", node.function->module},
                {"address", hex.str()}, {"samples", node.samples}, {"self", node.self},
                {"children", emit(emit, node)}});
        }
        if (otherSamples) siblings.push_back({{"name", "(other)"}, {"module", ""}, {"address", "0x0"},
            {"samples", otherSamples}, {"self", otherSelf}, {"children", Json::array()}});
        std::sort(siblings.begin(), siblings.end(), [](const Json& a, const Json& b) {
            if (a["samples"] != b["samples"]) return a["samples"] > b["samples"];
            if (a["name"] != b["name"]) return a["name"] < b["name"];
            return a["address"] < b["address"];
        });
        return siblings;
    };
    return emit(emit, root);
}

void equivalence() {
    ProfileSymbols cache;
    for (size_t i = 0; i < 80; ++i)
        cache.functions.push_back({"name" + std::to_string(i), {}, "module" + std::to_string(i % 3),
            0x100 + (i % 37) * 16, 999, 888}); // Aliases deliberately disagree on names.
    cache.types = {"A", "B", "A", "C"};
    std::mt19937 rng(712345);
    std::vector<std::vector<size_t>> paths(180);
    for (auto& path : paths) {
        const size_t depth = rng() % 45;
        for (size_t j = 0; j < depth; ++j) path.push_back(rng() % 80);
        if (path.size() > 3) path[2] = path[1]; // Recursion and repeated edges.
    }
    std::deque<SyntheticSample> input;
    for (size_t i = 0; i < 4000; ++i) {
        SyntheticSample entry;
        entry.time = (i + 1) / 100.0;
        entry.scoped = rng() % 2;
        entry.id = rng() % 200;
        entry.type = rng() % 5;
        if (entry.type == 4) entry.type = ProfileSymbols::noType;
        entry.phase = static_cast<ProfilePhase>(rng() % static_cast<size_t>(ProfilePhase::Count));
        entry.frames = paths[rng() % paths.size()];
        entry.truncated = rng() % 9 == 0;
        entry.dropped = rng() % 17 == 0;
        entry.retired = rng() % 41 == 0;
        input.push_back(std::move(entry));
    }
    // Include retained out-of-order records, exact endpoints, and deaths after a subwindow.
    input[300].time = 0;
    for (auto [begin, end] : {std::pair{0.0, 40.0}, {8.0, 29.0}, {10.0, 10.0}, {50.0, 60.0}}) {
        SyntheticStore store(input);
        const auto snapshot = countProfileSamples(store.samples, cache, begin, end);
        const auto actual = aggregateProfile(snapshot), expected = referenceProfile(input, cache, begin, end);
        check(profileToJson(actual, true, 100000).dump() == profileToJson(expected, true, 100000).dump(),
            "fixed-seed weighted read equals per-sample reference for all flat rows, counts and order");
        for (uint64_t min : {1, 2, 5, 20})
            check(profileCallTree(snapshot, min).dump() == referenceTree(input, cache, begin, end, min).dump(),
                "fixed-seed weighted tree equals per-sample reference including canonical names and folding");
        check(profileToJson(actual, true, 3).dump() == profileToJson(expected, true, 3).dump(),
            "fixed-seed reference also preserves topN and schema");
    }
    // Many unique paths reuse the same small dense table, with long recursive
    // runs and repeated A->B / B->A edges in each sample.
    std::deque<SyntheticSample> shared;
    for (size_t i = 0; i < 1200; ++i) {
        SyntheticSample sample;
        sample.time = 1;
        sample.frames = {i % 80, (i / 80) % 80};
        for (size_t j = 0; j < 128; ++j) sample.frames.push_back(j % 2 ? 1 : 0);
        sample.frames.insert(sample.frames.end(), 64, 0);
        shared.push_back(std::move(sample));
    }
    SyntheticStore sharedStore(shared);
    const auto sharedSnapshot = countProfileSamples(sharedStore.samples, cache, 0, 2);
    check(sharedSnapshot.stacks.size() == shared.size(), "dense stamp fixture has many unique stacks sharing functions");
    check(profileToJson(aggregateProfile(sharedSnapshot), true, 100000).dump() ==
        profileToJson(referenceProfile(shared, cache, 0, 2), true, 100000).dump(),
        "dense function and edge stamps preserve deep recursion and once-per-sample counts");
    for (uint64_t min : {1, 2, 20})
        check(profileCallTree(sharedSnapshot, min).dump() == referenceTree(shared, cache, 0, 2, min).dump(),
            "dense tree preserves shared functions, deep recursion and folding");
    // A reader's callback must be able to reacquire the store lock.
    readProfile(0, [](const ProfileReadSnapshot&) { resetProfiling(); });
    check(true, "read visitor runs after releasing the store lock");
}
void samplingIntervals() {
    constexpr double base = 0.01;
    constexpr size_t draws = 100000;
    uint64_t first = 0, repeat = 0, second = 1;
    double sum = 0;
    bool bounded = true, reproducible = true, different = false;
    for (size_t i = 0; i < draws; ++i) {
        const double interval = drawProfileInterval(first, base);
        bounded &= interval >= 0.5 * base && interval <= 1.5 * base;
        reproducible &= interval == drawProfileInterval(repeat, base);
        different |= interval != drawProfileInterval(second, base);
        sum += interval;
    }
    check(bounded, "randomized intervals stay within 0.5 to 1.5 times base");
    check(std::abs(sum / draws - base) < 0.02 * base, "randomized interval mean stays within 2 percent of base");
    check(reproducible, "same interval seed reproduces sequence including zero seed");
    check(different, "different interval seeds produce different sequences");
}
void samplingCadence() {
    using Clock = std::chrono::steady_clock;
    using namespace std::chrono;
    const Clock::time_point origin{};
    check(nextProfileDeadline(origin, origin + microseconds(1100), milliseconds(1)) == origin + milliseconds(1),
        "small overrun retains the next deadline");
    check(nextProfileDeadline(origin, origin + milliseconds(2), milliseconds(1)) == origin + milliseconds(1),
        "exactly one interval behind retains cadence");
    const auto afterStall = nextProfileDeadline(origin, origin + milliseconds(50), milliseconds(1));
    check(afterStall == origin + milliseconds(51) &&
        nextProfileDeadline(afterStall, afterStall + microseconds(200), milliseconds(1)) == origin + milliseconds(52),
        "long stall resynchronizes to a future tick without a catch-up burst");

    // Virtual clock: real randomized intervals, sub-interval work, and periodic
    // wake latency sufficient to overrun a short interval. No scheduler noise.
    uint64_t seed = 0;
    auto step = [&] { return duration_cast<Clock::duration>(duration<double>(drawProfileInterval(seed, .001))); };
    auto deadline = origin + step(), now = origin;
    constexpr int ticks = 100000;
    for (int i = 0; i < ticks; ++i) {
        now = std::max(now, deadline) + microseconds(i % 4 == 0 ? 550 : 0);
        now += microseconds(200);
        deadline = nextProfileDeadline(deadline, now, step());
    }
    const double hz = ticks / duration<double>(now - origin).count();
    std::printf("CADENCE virtual_hz=%.3f requested_hz=1000 work_us=200 periodic_wake_delay_us=550\n", hz);
    check(std::abs(hz - 1000) < 20, "sub-interval work with small overruns preserves requested cadence within 2 percent");
}

void cpuTimelineWindows() {
    using internal::profileCpuSeconds;
    for (double duty : {1.0, 0.5}) {
        std::deque<std::pair<double, double>> points;
        for (int i = 0; i <= 60; ++i) {
            const double t = 10 + i * 0.1 + ((i * 17 % 41) - 20) * 0.001;
            points.emplace_back(t, duty * t);
        }
        for (double tail : {0.007, 0.043, 0.119}) {
            const double end = points.back().first + tail;
            for (double window : {0.25, 1.0, 3.0}) {
                const double begin = end - window;
                const double actual = profileCpuSeconds(points, true, begin, end);
                std::printf("CPU_TIMELINE duty=%.2f window=%.2f tail=%.3f actual=%.9f expected=%.9f\n",
                    duty, window, tail, actual, duty * window);
                check(std::abs(actual - duty * window) <= 0.001,
                    "interpolated CPU window matches synthetic duty within 1 ms");
                check(actual <= window + 1e-12, "synthetic CPU never exceeds one CPU second per second");
            }
        }
        const double begin = points.front().first - 0.3;
        const double end = points.back().first + 0.043;
        check(std::abs(profileCpuSeconds(points, true, begin, end) - duty * (end - points.front().first)) <= 0.001,
            "thread born mid-window excludes CPU before its first read");
        const double exitBegin = points.front().first + 0.037;
        check(std::abs(profileCpuSeconds(points, false, exitBegin, end) - duty * (points.back().first - exitBegin)) <= 0.001,
            "thread exited mid-window interpolates start and freezes at last read");
    }
    const std::deque<std::pair<double, double>> points{{2, 10}, {3, 10.5}};
    check(profileCpuSeconds(points, true, 0, 4) == 1, "thread first seen inside window is never extrapolated backwards");
    check(profileCpuSeconds(points, false, 0, 4) == 0.5 && profileCpuSeconds(points, false, 0, 5) == 0.5,
        "exited CPU timeline never extrapolates its tail");
    check(profileCpuSeconds({{2, 10}}, true, 0, 4) == 0 && profileCpuSeconds(points, true, 0, 1) == 0,
        "single CPU point and window before birth have no extrapolation");
    check(profileCpuSeconds({{2, 10}, {3, 12}}, true, 0, 4) == 3 &&
        profileCpuSeconds({{2, 10}, {3, 9}}, true, 0, 4) == 0, "CPU tail rate is clamped to zero through one");
    check(profileCpuSeconds({{2, 10}, {3, 10.5}}, true, 3.75, 4) == 0.125,
        "CPU tail extrapolation counts only the part inside a window that starts after the last point");
    check(profileCpuSeconds(points, true, 0, 2.5) == 0.25, "CPU end boundary interpolates between bracketing points");
}

#if TC_TEST_LINUX_PROFILER || TC_TEST_MACH_PROFILER || TC_TEST_WIN_PROFILER
void knownDutyWorkers() {
    using Clock = std::chrono::steady_clock;
    constexpr double hz = 1000;
    const std::array<const char*, 3> names{"duty-spin", "duty-20pct", "duty-sleep"};
    std::atomic<bool> quit{false};
    std::array<std::promise<void>, 3> ready;
    std::array<std::thread, 3> workers;
    std::array<std::atomic<uint64_t>, 3> sinks{};
#if TC_TEST_WIN_PROFILER
    std::array<DWORD, 3> nativeIds{};
#endif
    std::mutex mutex;
    std::condition_variable wake;
    for (size_t i = 0; i < workers.size(); ++i) workers[i] = std::thread([&, i] {
        setCurrentThreadName(names[i]);
#if TC_TEST_WIN_PROFILER
        nativeIds[i] = GetCurrentThreadId();
#endif
        ready[i].set_value();
        if (i == 2) {
            std::unique_lock lock(mutex);
            wake.wait(lock, [&] { return quit.load(); });
            return;
        }
        uint64_t value = 1;
        while (!quit.load()) {
            const auto until = Clock::now() + std::chrono::milliseconds(2);
            do {
                for (int n = 0; n < 256; ++n) value = (value * 1664525 + 1013904223) ^ (value >> 7);
                sinks[i].store(value, std::memory_order_relaxed);
            } while (Clock::now() < until && !quit.load());
            if (i == 1) std::this_thread::sleep_for(std::chrono::milliseconds(8));
        }
    });
    for (auto& worker : ready) worker.get_future().wait();
#if TC_TEST_WIN_PROFILER
    std::array<HANDLE, 3> cpuHandles{};
    for (size_t i = 0; i < workers.size(); ++i)
        cpuHandles[i] = OpenThread(THREAD_QUERY_INFORMATION, FALSE, nativeIds[i]);
#endif
    const auto cpuSeconds = [&](size_t i, double& value) {
#if TC_TEST_WIN_PROFILER
        ULONG64 cycles = 0;
        if (!QueryThreadCycleTime(cpuHandles[i], &cycles)) return false;
        value = static_cast<double>(cycles); // Convert using the whole-window TSC reference below.
#elif TC_TEST_MACH_PROFILER
        thread_basic_info_data_t info{};
        mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
        if (thread_info(pthread_mach_thread_np(workers[i].native_handle()), THREAD_BASIC_INFO,
                reinterpret_cast<thread_info_t>(&info), &count) != KERN_SUCCESS) return false;
        value = info.user_time.seconds + info.system_time.seconds +
            (info.user_time.microseconds + info.system_time.microseconds) * 1e-6;
#else
        clockid_t clock{};
        timespec time{};
        if (pthread_getcpuclockid(workers[i].native_handle(), &clock) || clock_gettime(clock, &time)) return false;
        value = time.tv_sec + time.tv_nsec * 1e-9;
#endif
        return true;
    };
    check(startProfiling(hz, 10), "known-duty worker capture starts at 1000 Hz");
    std::this_thread::sleep_for(std::chrono::milliseconds(150)); // Discover and warm symbol caches.
#if TC_TEST_LINUX_PROFILER
    const auto discovered = getProfile();
    const auto spinner = std::find_if(discovered.threads.begin(), discovered.threads.end(),
        [&](const auto& t) { return t.name == names[0]; });
    check(spinner != discovered.threads.end(), "CPU reference spinner is discovered before measurement");
    const auto nextCpuPoint = [&] {
        const auto id = spinner == discovered.threads.end() ? uint64_t(0) : spinner->id;
        if (!id) return Clock::now();
        const double previous = internal::profileCpuTimestampForTest(id);
        double time = previous;
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        const auto fresh = [&] {
            return time > previous && std::chrono::duration<double>(Clock::now().time_since_epoch()).count() - time < 0.005;
        };
        while (!fresh() && Clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            time = internal::profileCpuTimestampForTest(id);
        }
        check(fresh(), "CPU reference starts beside a fresh discovery point");
        return Clock::time_point(std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(time)));
    };
#else
    const auto nextCpuPoint = [] { return Clock::now(); };
#endif
    resetProfiling();
    const auto begin = nextCpuPoint();
    std::array<double, 3> cpuBegin{}, cpuOneBegin{}, cpuEnd{}, cpuOneEnd{};
    bool clocks = true;
    for (size_t i = 0; i < workers.size(); ++i) clocks &= cpuSeconds(i, cpuBegin[i]);
#if TC_TEST_WIN_PROFILER
    const auto ntBegin = profileWindowsNtQueries.load();
    _mm_lfence();
    const auto tscBegin = __rdtsc();
#endif
    std::this_thread::sleep_until(begin + std::chrono::seconds(2));
    const auto oneBegin = nextCpuPoint();
    for (size_t i = 0; i < workers.size(); ++i) clocks &= cpuSeconds(i, cpuOneBegin[i]);
    std::this_thread::sleep_until(oneBegin + std::chrono::seconds(1));
    const double seconds = std::chrono::duration<double>(Clock::now() - begin).count();
#if TC_TEST_WIN_PROFILER
    _mm_lfence();
    const auto tscEnd = __rdtsc();
#endif
    for (size_t i = 0; i < workers.size(); ++i) clocks &= cpuSeconds(i, cpuEnd[i]);
    // Match the actual clock span, including scheduler oversleep, at both boundaries.
    const auto fullSnapshot = internal::snapshotProfile(seconds);
    for (size_t i = 0; i < workers.size(); ++i) clocks &= cpuSeconds(i, cpuOneEnd[i]);
    const double oneSeconds = std::chrono::duration<double>(Clock::now() - oneBegin).count();
    const auto oneSnapshot = internal::snapshotProfile(oneSeconds);
#if TC_TEST_WIN_PROFILER
    // Independent long-window reference: thread cycles / elapsed TSC cycles.
    const double sessionSecondsPerCycle = internal::profileWindowsSecondsPerCycleForTest.load();
    std::array<double, 3> oneCycleReference{};
    for (size_t i = 0; i < workers.size(); ++i)
        oneCycleReference[i] = (cpuOneEnd[i] - cpuOneBegin[i]) * sessionSecondsPerCycle;
    for (size_t i = 0; i < workers.size(); ++i) {
        cpuBegin[i] *= seconds / double(tscEnd - tscBegin);
        cpuEnd[i] *= seconds / double(tscEnd - tscBegin);
        cpuOneBegin[i] *= seconds / double(tscEnd - tscBegin);
        cpuOneEnd[i] *= seconds / double(tscEnd - tscBegin);
    }
#endif
#if TC_TEST_WIN_PROFILER
    const auto ntCalls = profileWindowsNtQueries.load() - ntBegin;
#endif
    const auto profile = internal::aggregateProfile(fullSnapshot);
    const auto subwindow = internal::aggregateProfile(oneSnapshot);
    // Main sleeps through this window; OS accounting can legitimately round its tiny CPU use to zero.
    check(!profile.threads.empty() && profile.threads.front().cpuSeconds >= 0 && profile.threads.front().alive,
        "sleeping main has nonnegative OS CPU time and remains alive");
    check(clocks, "known-duty worker CPU clocks are readable");
    const char* platform = TC_TEST_WIN_PROFILER ? "WINDOWS" : TC_TEST_MACH_PROFILER ? "MACOS" : "LINUX";
    std::array<double, 3> shares{};
    for (size_t i = 0; i < workers.size(); ++i) {
        const auto row = std::find_if(profile.threads.begin(), profile.threads.end(), [&](const auto& t) { return t.name == names[i]; });
        check(row != profile.threads.end(), "known-duty worker is discovered, including the sleeper");
        if (row == profile.threads.end()) continue;
        const uint64_t samples = row == profile.threads.end() ? 0 : row->samples;
        shares[i] = samples / (hz * seconds);
        const double fraction = (cpuEnd[i] - cpuBegin[i]) / seconds;
        const double relativeError = clocks && fraction > 0 ? (shares[i] - fraction) / fraction : std::numeric_limits<double>::quiet_NaN();
        const double cpu = row == profile.threads.end() ? 0 : row->cpuSeconds;
        check(row != profile.threads.end() && row->alive, "live worker reports alive=true");
        if (i == 0) check(cpu > 0, "spinner has positive OS CPU time");
        if (i == 2) check(cpu <= 0.002, "sleeper OS CPU time is approximately zero");
#if TC_TEST_LINUX_PROFILER
        if (i == 0) {
            const double fullReference = cpuEnd[i] - cpuBegin[i];
            const double oneReference = cpuOneEnd[i] - cpuOneBegin[i];
            check(std::abs(cpu - fullReference) <= 0.05 * fullReference,
                "three-second spinner CPU matches its OS clock at window boundaries within 5 percent");
            check(std::abs(subwindow.threads[static_cast<size_t>(row - profile.threads.begin())].cpuSeconds - oneReference) <= 0.05 * oneReference,
                "one-second spinner CPU matches its OS clock at window boundaries within 5 percent");
            std::printf("CPU_REFERENCE seconds=%.6f profile=%.6f reference=%.6f seconds=%.6f profile=%.6f reference=%.6f\n",
                seconds, cpu, fullReference, oneSeconds, subwindow.threads[static_cast<size_t>(row - profile.threads.begin())].cpuSeconds, oneReference);
        }
#endif
        std::printf("DUTY_%s worker=%s samples=%llu hz=%.0f seconds=%.6f share=%.6f cpu_fraction=%.6f cpuSeconds=%.6f sub_cpuSeconds=%.6f relative_error=%+.6f\n",
            platform, names[i], static_cast<unsigned long long>(samples), hz, seconds, shares[i], fraction, cpu,
            subwindow.threads[static_cast<size_t>(row - profile.threads.begin())].cpuSeconds, relativeError);
        std::printf("DUTY_%s_CPU_REFERENCE worker=%s window=%.6f cpuSeconds=%.6f reference_cpuSeconds=%.6f\n",
            platform, names[i], profile.seconds, cpu, cpuEnd[i] - cpuBegin[i]);
#if TC_TEST_WIN_PROFILER
        std::printf("DUTY_WINDOWS_ONE_CPU_REFERENCE worker=%s oneSeconds=%.6f cpuSeconds=%.6f cycle_reference_cpuSeconds=%.6f session_seconds_per_cycle=%.12g\n",
            names[i], oneSeconds, subwindow.threads[static_cast<size_t>(row - profile.threads.begin())].cpuSeconds,
            oneCycleReference[i], sessionSecondsPerCycle);
#endif
    }
    std::printf("DUTY_%s main_hz=%.3f cpu_source=%s\n", platform, profile.samples / seconds,
        TC_TEST_WIN_PROFILER ? "QueryThreadCycleTime(session-TSC-calibration); cpu_fraction=whole-window-thread-cycles/TSC-cycles" : TC_TEST_MACH_PROFILER ? "THREAD_BASIC_INFO" : "CLOCK_THREAD_CPUTIME_ID");
#if TC_TEST_WIN_PROFILER
    std::printf("DUTY_WINDOWS nt_query_calls=%llu nt_queries_per_second=%.3f\n",
        static_cast<unsigned long long>(ntCalls), ntCalls / seconds);
    // Shares and main Hz depend on scheduler capacity: printed above, not asserted.
    check(shares[0] > 0, "Windows known-duty spinner is sampled");
    check(shares[2] * hz * seconds <= 2, "Windows known-duty sleeper has approximately zero samples");
    for (auto handle : cpuHandles) if (handle) CloseHandle(handle);
#endif
    { std::lock_guard lock(mutex); quit.store(true); }
    wake.notify_all();
    for (auto& worker : workers) worker.join();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto exited = getProfile();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const auto later = getProfile();
    for (const auto& row : exited.threads) {
        if (row.name != names[0]) continue;
        const auto last = std::find_if(later.threads.begin(), later.threads.end(), [&](const auto& t) { return t.id == row.id; });
        check(!row.alive && last != later.threads.end() && !last->alive, "exited worker reports alive=false");
        check(row.cpuSeconds > 0 && last != later.threads.end() && last->cpuSeconds == row.cpuSeconds,
            "exited worker preserves its last cumulative CPU value");
        std::printf("DUTY_%s exited_cpuSeconds=%.6f later_cpuSeconds=%.6f alive=%d main_cpuSeconds=%.6f\n",
            platform, row.cpuSeconds, last == later.threads.end() ? 0 : last->cpuSeconds, row.alive, exited.threads.front().cpuSeconds);
    }
    stopProfiling();
}
#endif
SyntheticSample sample(double time, uint64_t id, const char* type, ProfilePhase phase) {
    SyntheticSample entry;
    entry.scoped = true;
    entry.time = time; entry.id = id; entry.type = ProfileSymbols::noType;
    // Synthetic classes have independent names, unlike the real RTTI cache.
    if (*type) { entry.type = symbols.types.size(); symbols.types.push_back(type); }
    entry.phase = phase;
    auto resolve = [](uintptr_t pc) { return ProfileFunction{pc == 100 ? "leaf" : "parent", {}, "app", pc, 0, 0}; };
    entry.frames = {symbols.function(100, false, resolve), symbols.function(200, false, resolve), symbols.function(100, false, resolve)};
    return entry;
}
void scopes() {
    const auto* original = currentProfileScope().load();
    {
        ProfileScope outer(0, &typeid(Node), ProfilePhase::Update);
        check(currentProfileScope().load() == &outer, "ID zero scope published while disabled");
        check(checkGuestProfileScope(&outer) && currentProfileScope().load() == &outer,
            "guest scope uses and restores the host slot");
        try {
            ProfileScope inner(42, &typeid(App), ProfilePhase::Draw);
            check(inner.prev == &outer && currentProfileScope().load() == &inner, "nested override");
            throw std::runtime_error("restore");
        } catch (const std::runtime_error&) {}
        check(currentProfileScope().load() == &outer, "exception restores outer scope");
        {
            ProfileScope inherited(43, &typeid(int));
            check(inherited.phase == ProfilePhase::Update && inherited.instanceId == 43,
                  "unphased inner scope inherits phase while its Node wins");
        }
        resetProfiling();
        check(currentProfileScope().load() == &outer, "reset leaves active scope intact");
    }
    check(currentProfileScope().load() == original, "outer restores original scope");
}
void checkDispatchScope(const Node& node, ProfilePhase phase) {
    const auto* scope = currentProfileScope().load();
    check(scope && scope->instanceId == node.getInstanceId() && scope->type == &typeid(node) && scope->phase == phase,
          "tree callback publishes its own ID, dynamic type and phase");
}
struct DispatchChild : Node {
    bool cleaned = false;
    void setup() override { checkDispatchScope(*this, ProfilePhase::Setup); }
    void update() override { checkDispatchScope(*this, ProfilePhase::Update); }
    void cleanup() override { checkDispatchScope(*this, ProfilePhase::Cleanup); cleaned = true; }
};
struct DispatchRoot : App {
    std::shared_ptr<DispatchChild> child = std::make_shared<DispatchChild>();
    void setup() override {
        checkDispatchScope(*this, ProfilePhase::Setup);
        addChild(child);
        checkDispatchScope(*this, ProfilePhase::Setup);
    }
    void update() override { checkDispatchScope(*this, ProfilePhase::Update); }
};
void treeDispatch() {
    auto& context = currentWindowContext();
    auto previousRoot = context.rootNode;
    const auto* previousScope = currentProfileScope().load();
    {
        auto root = makeConstructedAppAt<DispatchRoot>(&context);
        AppOwnerScope owner(appOwner(*root));
        context.rootNode = root;
        const std::array entries{
            std::pair{AppEntry::Setup, ProfilePhase::Setup},
            std::pair{AppEntry::Prelude, ProfilePhase::Prelude},
            std::pair{AppEntry::Event, ProfilePhase::Event},
            std::pair{AppEntry::Update, ProfilePhase::Update},
            std::pair{AppEntry::Draw, ProfilePhase::Draw},
            std::pair{AppEntry::AfterFrame, ProfilePhase::Event},
            std::pair{AppEntry::Exit, ProfilePhase::Cleanup}};
        for (const auto& [entry, phase] : entries) {
            EntryStackGuard guard(entry);
            checkDispatchScope(*root, phase);
        }
        root->handleUpdate();
        check(currentProfileScope().load() == previousScope, "real tree update restores caller scope");
        root->child->destroy();
        root->handleUpdate();
        check(root->child->cleaned && currentProfileScope().load() == previousScope,
              "real child cleanup restores the parent and caller scopes");
    }
    context.rootNode = previousRoot;
}
void frameWalking() {
    alignas(16) std::array<uintptr_t, 520> memory{};
    const auto begin = reinterpret_cast<uintptr_t>(memory.data());
    const auto end = begin + sizeof(memory);
    memory[0] = begin + 2 * sizeof(uintptr_t); memory[1] = 101;
    memory[2] = 0; memory[3] = 202;
    ProfileStack stack;
    walkProfileStack(stack, begin, begin, end);
    check(stack.count == 2 && stack.addresses[0] == 101 && stack.addresses[1] == 202 && !stack.truncated,
          "valid frame chain terminates normally");
    for (auto invalid : {begin - sizeof(uintptr_t), begin + 1, end - sizeof(uintptr_t), end}) {
        stack = {};
        walkProfileStack(stack, invalid, begin, end);
        check(stack.count == 0 && stack.truncated, "bounds and alignment reject invalid frame before reading");
    }
    memory[0] = begin;
    stack = {}; walkProfileStack(stack, begin, begin, end);
    check(stack.count == 1 && stack.truncated, "non-increasing frame link stops the walk");
    for (size_t i = 0; i < memory.size(); i += 2) {
        memory[i] = i + 2 < memory.size() ? begin + (i + 2) * sizeof(uintptr_t) : 0;
        memory[i + 1] = 303;
    }
    stack = {}; walkProfileStack(stack, begin, begin, end);
    check(stack.count == stack.addresses.size() && stack.truncated, "fixed-depth guard truncates long frame chains");
    for (size_t i = 1; i < memory.size(); i += 2) memory[i] = 0;
    stack = {}; walkProfileStack(stack, begin, begin, end);
    check(stack.count == 0 && stack.truncated, "zero return addresses cannot bypass the fixed walk-depth guard");
}
void otherContext() {
    std::array<uint8_t, 1024> copy{};
    ProfileScope scope(123, &typeid(DispatchChild), ProfilePhase::Draw);
    alignas(16) std::array<uintptr_t, 2> frame{0, 0x1200};
    const auto begin = reinterpret_cast<uintptr_t>(frame.data());
    const std::array<ProfileCodeRange, 1> executable{{{0x1000, 0x2000}}};
    RawProfileSample raw;
    captureProfileOtherContext(raw, 0x1100, begin, 0x1300, begin, begin + sizeof(frame), executable, copy);
    check(raw.count == 3 && raw.addresses[0] == 0x1100 && raw.addresses[1] == 0x1300 &&
        raw.addresses[2] == 0x1200 && raw.lrSlot == 1 && !raw.truncated && !raw.dropped,
        "other-thread context reuses guarded FP and LR walk");
    check(!raw.scoped && !raw.id && !raw.type && raw.phase == ProfilePhase::Count,
        "other-thread context ignores active main scope");
    raw = {};
    captureProfileOtherContext(raw, 0x1100, 1, 0x1300, 0, 0, executable);
    check(raw.count == 1 && raw.addresses[0] == 0x1100 && raw.truncated && !raw.dropped,
        "unknown bounds preserve only leaf without dereferencing foreign frame");
    raw = {};
    captureProfileOtherContext(raw, 0, 1, 0x1300, 0, 0, executable);
    check(raw.count == 0 && raw.truncated && raw.dropped, "missing leaf and bounds produce dropped capture");
}
void linkRegister() {
    alignas(16) std::array<uintptr_t, 2> memory{0, 0x1200};
    const auto begin = reinterpret_cast<uintptr_t>(memory.data());
    const auto end = begin + sizeof(memory);
    const std::array<ProfileCodeRange, 1> executable{{{0x1000, 0x2000}}};
    auto capture = [&](uintptr_t lr, uintptr_t fp) {
        ProfileStack stack;
        stack.addresses[stack.count++] = 0x1100; // Leaf PC.
        walkProfileStack(stack, fp, begin, end, lr, executable);
        return stack;
    };
    auto stack = capture(0x1300, begin);
    check(stack.count == 3 && stack.addresses[0] == 0x1100 && stack.addresses[1] == 0x1300 &&
          stack.addresses[2] == 0x1200 && stack.lrSlot == 1 && !stack.truncated,
          "frameless leaf records inserted LR between PC and FP caller");
    stack = capture(0x1200, begin);
    check(stack.count == 2 && stack.addresses[1] == 0x1200 && stack.lrSlot >= stack.count && !stack.truncated,
          "LR equal to first FP return is not duplicated");
    for (uintptr_t lr : {0, 0xffc, 0x2000, 0x1301}) {
        stack = capture(lr, begin);
        check(stack.count == 2 && stack.addresses[1] == 0x1200 && !stack.truncated,
              "zero, non-executable, end-boundary and unaligned LR are rejected");
    }
    stack = capture(0x1000, 0);
    check(stack.count == 2 && stack.addresses[1] == 0x1000 && !stack.truncated,
          "executable-range start accepted without an FP record");
    stack = capture(0x1300, end - sizeof(uintptr_t));
    check(stack.count == 2 && stack.addresses[1] == 0x1300 && stack.truncated,
          "invalid first FP is never read for LR comparison");
    stack = {};
    stack.count = stack.addresses.size();
    walkProfileStack(stack, begin, begin, end, 0x1300, executable);
    check(stack.count == stack.addresses.size() && stack.truncated, "LR insertion respects the fixed-depth guard");

    // Exercise the actual cache's return-PC adjustment and inclusive accounting.
    stack = capture(0x1300, begin);
    ProfileSymbols cache;
    SyntheticSample entry;
    auto resolve = [](uintptr_t pc) { return ProfileFunction{"fn", {}, "app", pc, 0, 0}; };
    for (size_t i = 0; i < stack.count; ++i)
        entry.frames.push_back(cache.function(stack.addresses[i], i != 0, resolve));
    dropProfileLinkRegister(entry, stack, cache);
    const auto out = readSyntheticProfile({entry}, cache, 0, 1);
    check(out.functions.size() == 3 && out.functions[0].self == 1 &&
          out.functions[2].address == 0x12ff && out.functions[2].self == 0 && out.functions[2].total == 1,
          "inserted LR contributes leaf samples to the caller total via pc minus one");

    // Walk -> return-PC adjustment -> function starts -> LR filtering -> aggregation,
    // matching the production path after resume. Different cache indices can
    // still share a function start.
    const std::array<uintptr_t, 3> starts{0x1100, 0x1200, 0x1300};
    auto symbolizeStack = [&](const ProfileStack& raw) {
        SyntheticSample s;
        for (size_t i = 0; i < raw.count; ++i)
            s.frames.push_back(cache.function(raw.addresses[i], i != 0, [&](uintptr_t pc) {
                return nameProfileFunction(pc, "app", 0x1000, "fn", 0, false, starts);
            }));
        dropProfileLinkRegister(s, raw, cache);
        return s;
    };
    cache = {};
    memory[1] = 0x1204; // The next FP caller belongs to the 0x1200 function.
    for (uintptr_t lr : {0x1110, 0x1200}) { // Includes a return at the next function boundary.
        stack = capture(lr, begin);
        entry = symbolizeStack(stack);
        const auto filtered = readSyntheticProfile({entry, entry, entry}, cache, 0, 1);
        check(entry.frames.size() == 2 && filtered.functions.size() == 2 &&
              filtered.functions[0].address == 0x1100 && filtered.functions[0].self == 3 &&
              filtered.functions[0].total == 3 && filtered.edges.size() == 1 &&
              filtered.edges[0].callerAddress == 0x1200 && filtered.edges[0].calleeAddress == 0x1100 &&
              filtered.edges[0].samples == 3,
              "same-function LR is dropped without changing self count or the next FP caller edge");
    }
    stack = capture(0x1304, begin);
    entry = symbolizeStack(stack);
    const auto leaf = readSyntheticProfile({entry}, cache, 0, 1);
    check(entry.frames.size() == 3 && leaf.edges.size() == 2 &&
          leaf.edges[0].callerAddress == 0x1200 && leaf.edges[0].calleeAddress == 0x1300 &&
          leaf.edges[1].callerAddress == 0x1300 && leaf.edges[1].calleeAddress == 0x1100,
          "different-function LR caller and its FP caller edges survive filtering");

    alignas(16) std::array<uintptr_t, 4> recursive{};
    const auto recursiveBegin = reinterpret_cast<uintptr_t>(recursive.data());
    recursive = {recursiveBegin + 2 * sizeof(uintptr_t), 0x1114, 0, 0x1118};
    stack = {};
    stack.addresses[stack.count++] = 0x1100;
    walkProfileStack(stack, recursiveBegin, recursiveBegin, recursiveBegin + sizeof(recursive));
    entry = symbolizeStack(stack);
    const auto recursion = readSyntheticProfile({entry, entry, entry}, cache, 0, 1);
    check(stack.lrSlot >= stack.count && entry.frames.size() == 3 && recursion.functions.size() == 1 &&
          recursion.functions[0].self == 3 && recursion.functions[0].total == 3 &&
          recursion.edges.size() == 1 && recursion.edges[0].callerAddress == 0x1100 &&
          recursion.edges[0].calleeAddress == 0x1100 && recursion.edges[0].samples == 3,
          "real FP recursion retains one self-edge per sample without LR insertion");
}
void offsetNames() {
    const std::string module = "/usr/lib/system/libsystem_m.dylib";
    auto a = nameProfileFunction(0x108c, module, 0, "tan", 0xdb8, false);
    auto b = nameProfileFunction(0x10ac, module, 0, "tan", 0xdb8, false);
    check(a.name == "tan" && b.name == "tan" && a.module == module &&
          a.address == 0xdb8 && b.address == 0xdb8, "missing table groups by nearest symbol and retains full module path");
    check(nameProfileFunction(0xdbc, module, 0, "tan", 0xdb8, false).name == "tan" &&
          nameProfileFunction(0xdb8, module, 0, "tan", 0xdb8, false).name == "tan",
          "small and zero symbol offsets share the nearest-symbol fallback row");
    check(nameProfileFunction(0x108c, module, 0x1000, "", 0, false).name == "libsystem_m.dylib+0x0",
          "unnamed fallback groups at image base with a basename and hexadecimal offset");
    check(nameProfileFunction(0x108c, "app", 0x1000, "", 0, false).name == "app+0x0" &&
          nameProfileFunction(0x1000, module, 0x1000, "", 0, false).address == 0x1000,
          "bare module name and zero module offset remain explicit");
    const auto stub = nameProfileFunction(0x108c, module, 0x1000, "misleading", 0x1080, true);
    check(stub.name == "[stub] libsystem_m.dylib+0x8c" && stub.address == 0x108c,
          "stub label and row override even a nearest symbol");
    check(nameProfileFunction(0x108c, module, 0x1000, "bad", 0x2000, false).address == 0x1000 &&
          nameProfileFunction(0x108c, module, 0x1000, "bad", 0xff0, false).name == "libsystem_m.dylib+0x0",
          "invalid or out-of-image symbol address falls back without unsigned offset wrap");
    ProfileSymbols cache;
    auto resolve = [&](uintptr_t pc) { return nameProfileFunction(pc, module, 0, "tan", 0xdb8, false); };
    SyntheticSample one, two;
    one.frames = {cache.function(0x108c, false, resolve)};
    two.frames = {cache.function(0x10ac, false, resolve)};
    const auto out = readSyntheticProfile({one, two}, cache, 0, 1);
    check(out.functions.size() == 1 && out.functions[0].self == 2 && out.functions[0].total == 2,
          "missing-table fallback never produces per-PC rows");
    const auto unnamed = [&](uintptr_t pc) { return nameProfileFunction(pc, module, 0x1000, "", 0, false); };
    cache = {};
    one.frames = {cache.function(0x108c, false, unnamed)};
    two.frames = {cache.function(0x10ac, false, unnamed)};
    check(readSyntheticProfile({one, two}, cache, 0, 1).functions.size() == 1,
          "unnamed fallback never produces per-PC rows");
}
void iltTargets() {
    check(parseProfileIltTarget("ILT+126305(?_Delete_this@?$_Ref_count_obj2@Foo@@)") ==
          "?_Delete_this@?$_Ref_count_obj2@Foo@@", "ILT extracts a mangled target");
    check(parseProfileIltTarget("ILT+7(?nested(one(two))@@)") == "?nested(one(two))@@",
          "ILT preserves balanced nested parentheses in the target");
    check(parseProfileIltTarget("ILT+123(sg_apply_bindings)") == "sg_apply_bindings",
          "ILT extracts an undecorated extern C target");
    check(parseProfileIltTarget("@ILT+155645(?currentWindowContext@internal@trussc@@YAAEAUWindowContext@12@XZ)") ==
          "?currentWindowContext@internal@trussc@@YAAEAUWindowContext@12@XZ",
          "raw DbgHelp ILT name with a leading @ extracts the decorated target");
    check(parseProfileIltTarget("@ILT+5(sg_apply_bindings)") == "sg_apply_bindings",
          "raw DbgHelp ILT name extracts an extern C target");
    for (const auto* malformed : {"@ILT+5(sg_apply_bindings", "@ILT+(x)", "@ILT+5()", "@ILT+155645(?currentWindowContextinternaltrusscYAAEAUWindowContext"})
        check(!parseProfileIltTarget(malformed), "malformed raw ILT target is rejected");
    for (const auto* malformed : {"ILT+7?foo@@", "ILT+7(?foo@@", "ILT+7(?foo)tail",
            "ILT+7(?foo))", "ILT+7(?foo(bar)", "ILT+7()", "ILT+(?foo)", "ILT+x(?foo)"})
        check(!parseProfileIltTarget(malformed), "malformed or empty ILT target is rejected");
    check(parseProfileIltTarget("ordinaryFunction(int)") == "ordinaryFunction(int)",
          "non-ILT symbol passes through unchanged");
}
void functionStarts() {
    // Two-byte first ULEB, adjacent functions, and legal zero alignment padding.
    const std::array<uint8_t, 7> bytes{0xff, 0x80, 0x02, 0x40, 0x40, 0, 0};
    const auto starts = parseProfileFunctionStarts(bytes, 0x800, 0x801, 6, 0x1000, 0x1200);
    check(starts == std::vector<uintptr_t>{0x1100, 0x1140, 0x1180},
          "function starts decode bounded LINKEDIT-relative ULEB deltas from TEXT base");
    const std::string module = "/usr/lib/system/libsystem_m.dylib";
    auto resolve = [&](uintptr_t pc) {
        return nameProfileFunction(pc, module, 0x1000, "sin", 0x1100, false, starts);
    };
    check(resolve(0x1114).name == "sin" && resolve(0x1128).address == 0x1100,
          "exported start match uses a bare name for every PC inside the function");
    check(resolve(0x1140).name == "libsystem_m.dylib+0x140" && resolve(0x117f).address == 0x1140,
          "unexported start uses basename plus function-start offset, including adjacent boundaries");
    const auto unknown = nameProfileFunction(0x1170, module, 0x1000, "", 0, false, starts);
    check(unknown.name == "libsystem_m.dylib+0x140" && unknown.module == module,
          "unnamed function-start row retains the full module separately");
    check(nameProfileFunction(0x1170, module, 0x1000, "sin", 0x1100, true, starts).name ==
          "[stub] libsystem_m.dylib+0x170", "stub override also wins over usable function starts");
    // Match the device regression: neighboring libm PCs must not become tan.
    const std::array<uintptr_t, 2> libmStarts{0xdb8, 0x1080};
    check(nameProfileFunction(0x108c, module, 0, "tan", 0xdb8, false, libmStarts).name ==
          "libsystem_m.dylib+0x1080" &&
          nameProfileFunction(0x10ac, module, 0, "tan", 0xdb8, false, libmStarts).address == 0x1080,
          "sin probe PCs near tan share their actual unexported function start");
    ProfileSymbols cache;
    auto entry = [&](uintptr_t pc, bool caller = false) {
        SyntheticSample s;
        s.frames = {cache.function(pc, caller, resolve)};
        return s;
    };
    auto a = entry(0x1114), b = entry(0x1128), c = entry(0x1140, true);
    auto out = readSyntheticProfile({a, b, c}, cache, 0, 1);
    check(out.functions.size() == 1 && out.functions[0].self == 3 && out.functions[0].total == 3,
          "several PCs in one function aggregate to one row, including adjusted return PCs");
    auto d = entry(0x1140), e = entry(0x117f);
    // A libm leaf and multiple/recursive PCs in its caller count once in total.
    d.frames.push_back(a.frames[0]); d.frames.push_back(b.frames[0]);
    out = readSyntheticProfile({a, b, c, d, e}, cache, 0, 1);
    check(out.functions.size() == 2 && out.functions[0].address == 0x1100 && out.functions[0].self == 3 &&
          out.functions[0].total == 4 && out.functions[1].address == 0x1140 && out.functions[1].self == 2,
          "two adjacent functions retain two rows; one caller row includes leaf samples only once");

    const auto rejected = [&](std::span<const uint8_t> data, uint64_t fileOffset, uint64_t offset,
                              uint64_t size, uintptr_t begin = 0x1000, uintptr_t end = 0x1200) {
        const auto table = parseProfileFunctionStarts(data, fileOffset, offset, size, begin, end);
        ProfileSymbols fallback;
        auto name = [&](uintptr_t pc) { return nameProfileFunction(pc, module, 0x1000, "sin", 0x1100, false, table); };
        SyntheticSample x, y;
        x.frames = {fallback.function(0x1114, false, name)};
        y.frames = {fallback.function(0x1128, false, name)};
        const auto result = readSyntheticProfile({x, y}, fallback, 0, 1);
        return table.empty() && result.functions.size() == 1 && result.functions[0].name == "sin" &&
            result.functions[0].address == 0x1100 && result.functions[0].self == 2;
    };
    const std::vector<std::vector<uint8_t>> malformed{
        {0x80, 0x02, 0x80}, // Truncated after a valid prefix: discard the prefix too.
        {0x80, 0x02}, // Missing terminator.
        {0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x00},
        {0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x02, 0}, // Overflow.
        {0x81, 0x00, 0}, // Noncanonical overlong encoding.
        {0x80, 0x04, 0}, // Exactly at TEXT end.
        {0x81, 0x04, 0}, // Past TEXT end.
        {0x80, 0x02, 0x80, 0x02, 0}, // Accumulated delta at TEXT end.
        {0x80, 0x02, 0, 0x40, 0}, // Zero/non-increasing delta before another start.
        {0}, {}, // Empty/missing table.
    };
    for (const auto& data : malformed)
        check(rejected(data, 0x800, 0x800, data.size()), "malformed/missing table fails closed through real naming and aggregation");
    check(rejected(bytes, 0x800, 0x7ff, 1), "data before LINKEDIT fails closed before reading");
    check(rejected(bytes, 0x800, 0x808, 1), "data beyond LINKEDIT fails closed before reading");
    check(rejected(bytes, 0x800, 0x806, 2), "data extending beyond LINKEDIT fails closed before reading");
    check(rejected(bytes, 0x800, 0x800, UINT64_MAX), "overflowing data size fails closed before reading");
    check(rejected(bytes, UINT64_MAX - 1, UINT64_MAX - 1, 1), "overflowing LINKEDIT file range fails closed");
    check(rejected(bytes, 0x800, 0x800, bytes.size(), 0x1200, 0x1000), "invalid TEXT bounds fail closed");
    const std::array<uint8_t, 3> wrapping{0x20, 0x20, 0};
    check(rejected(wrapping, 0, 0, wrapping.size(), UINTPTR_MAX - 0x30, UINTPTR_MAX),
          "runtime start accumulation cannot wrap past the TEXT end");
}
void callEdges() {
    ProfileSymbols cache;
    const std::array<uintptr_t, 3> starts{0x100, 0x200, 0x300};
    int resolutions = 0;
    auto resolve = [&](uintptr_t pc) {
        ++resolutions;
        const char* name = pc < 0x200 ? "main" : pc < 0x300 ? "a" : "b";
        return nameProfileFunction(pc, "app", 0, name,
            pc < 0x200 ? 0x100 : pc < 0x300 ? 0x200 : 0x300, false, starts);
    };
    auto capture = [&](std::initializer_list<uintptr_t> pcs) {
        SyntheticSample entry;
        entry.time = 1;
        for (auto pc : pcs) entry.frames.push_back(cache.function(pc, !entry.frames.empty(), resolve));
        return entry;
    };
    auto chain = capture({0x310, 0x211, 0x111}); // Leaf-first: main -> a -> b.
    auto out = readSyntheticProfile({chain}, cache, 0, 2);
    check(out.edges.size() == 2 && out.edges[0].caller == "a" && out.edges[0].callee == "b" &&
          out.edges[1].caller == "main" && out.edges[1].callee == "a" &&
          out.edges[0].samples == 1 && out.edges[1].samples == 1,
          "chain produces caller-to-callee edges with one sample each");
    check(out.edges[0].callerAddress == 0x200 && out.edges[0].calleeAddress == 0x300 &&
          out.edges[1].callerAddress == 0x100,
          "edges reuse function-start keys and function row names");
    auto recursive = capture({0x210, 0x221, 0x231});
    out = readSyntheticProfile({recursive}, cache, 0, 2);
    check(out.edges.size() == 1 && out.edges[0].caller == "a" && out.edges[0].callee == "a" &&
          out.edges[0].samples == 1, "a -> a -> a counts its self-edge once per sample across distinct PCs");
    auto repeated = capture({0x310, 0x211, 0x311, 0x211});
    out = readSyntheticProfile({repeated, repeated}, cache, 0, 2);
    check(out.edges.size() == 2 && out.edges[0].samples == 2 && out.edges[1].samples == 2,
          "repeated non-self pair is deduplicated within each sample and counts two across samples");
    const int before = resolutions;
    out = readSyntheticProfile({chain, recursive, chain}, cache, 0, 2);
    check(out.edges.size() == 3 && out.edges[0].caller == "a" && out.edges[0].callee == "b" &&
          out.edges[1].caller == "main" && out.edges[2].callee == "a" &&
          out.edges[0].samples == 2 && out.edges[1].samples == 2 && out.edges[2].samples == 1,
          "edge sort uses samples descending before caller name");
    out = readSyntheticProfile({chain, recursive}, cache, 0, 2);
    check(out.edges[0].caller == "a" && out.edges[0].callee == "a" && out.edges[1].callee == "b" &&
          out.edges[2].caller == "main", "equal edge counts sort by caller then callee name");
    check(resolutions == before, "edge aggregation does not symbolize frames again");
    auto dropped = chain; dropped.dropped = true;
    auto retired = chain; retired.retired = true;
    auto expired = chain; expired.time = -1;
    check(readSyntheticProfile({dropped, retired, expired}, cache, 0, 2).edges.empty(),
          "edges exclude dropped, retirement and out-of-window records");
    SyntheticSample empty;
    auto leaf = capture({0x310});
    check(readSyntheticProfile({empty, leaf}, cache, 0, 2).edges.empty(),
          "empty and single-frame samples have no edges");
}
void callTrees() {
    ProfileSymbols cache;
    cache.functions = {{"main", {}, "app", 0x100, 0, 0}, {"a", {}, "app", 0x200, 0, 0},
        {"b", {}, "app", 0x300, 0, 0}, {"b", {}, "app", 0x400, 0, 0},
        {"b", {}, "app", 0x300, 0, 0}};
    auto sample = [](std::initializer_list<size_t> frames) {
        SyntheticSample s; s.time = 1; s.frames = frames; return s;
    };
    auto tree = [&](const std::deque<SyntheticSample>& samples, uint64_t min = 1) {
        return syntheticTree(samples, cache, 0, 2, min);
    };
    const auto chain = sample({2, 1, 0});
    auto out = tree({chain, chain});
    const auto& root = out[0];
    const auto& a = root["children"][0];
    const auto& b = a["children"][0];
    check(root["name"] == "main" && root["samples"] == 2 && root["self"] == 0 &&
          a["name"] == "a" && a["samples"] == 2 && a["self"] == 0 &&
          b == Json{{"name", "b"}, {"module", "app"}, {"address", "0x300"},
              {"samples", 2}, {"self", 2}, {"children", Json::array()}}, "root-first chain counts passing and leaf samples");
    out = tree({chain, sample({4, 1, 0}), sample({2, 0})});
    check(out[0]["children"].size() == 2 && out[0]["children"][0]["samples"] == 2 &&
          out[0]["children"][0]["children"].size() == 1 &&
          out[0]["children"][0]["children"][0]["name"] == "b" &&
          out[0]["children"][0]["children"][0]["self"] == 2 &&
          out[0]["children"][1]["name"] == "b", "identical functions merge; different parents keep separate paths");
    out = tree({sample({1, 1, 1})});
    check(out[0]["name"] == "a" && out[0]["self"] == 0 &&
          out[0]["children"][0]["name"] == "a" && out[0]["children"][0]["self"] == 0 &&
          out[0]["children"][0]["children"][0]["name"] == "a" &&
          out[0]["children"][0]["children"][0]["self"] == 1, "recursion remains nested");
    const std::deque<SyntheticSample> rare{chain, sample({3, 1, 0}), sample({2}), sample({1, 3})};
    out = tree(rare, 2);
    check(out.size() == 2 && out[0]["name"] == "(other)" && out[0]["samples"] == 2 &&
          out[0]["self"] == 1 && out[0]["address"] == "0x0" && out[0]["module"] == "" &&
          out[0]["children"].empty() && out[1]["children"][0]["children"][0]["name"] == "(other)" &&
          out[1]["children"][0]["children"][0]["samples"] == 2 &&
          out[1]["children"][0]["children"][0]["self"] == 2, "rare roots and inner siblings fold with summed direct self and no descendants");
    out = tree(rare, 1);
    check(out.size() == 3 && out[0]["name"] == "main" &&
          out[0]["children"][0]["children"].size() == 2, "threshold one folds nothing");
    out = tree({sample({3}), sample({2}), sample({1}), sample({0}), sample({0})});
    check(out[0]["name"] == "main" && out[1]["name"] == "a" && out[2]["address"] == "0x300" &&
          out[3]["address"] == "0x400", "siblings sort by samples descending then name then address");
    auto dropped = chain; dropped.dropped = true;
    auto retired = chain; retired.retired = true;
    auto old = chain; old.time = -1;
    auto future = chain; future.time = 3;
    check(tree({dropped, retired, old, future, sample({})}).empty(), "tree filters records exactly as aggregation does");
    check(syntheticTree({chain}, cache, 1, 1, 1).size() == 1, "tree includes both window boundaries");
    SyntheticSample deep; deep.time = 1; deep.frames.assign(256, 1);
    auto nested = tree({deep});
    int depth = 0;
    while (!nested.empty()) { ++depth; nested = nested[0]["children"].get<Json>(); }
    check(depth == 256, "tree retains all 256 captured frames");
    const auto flat = profileToJson(readSyntheticProfile({chain}, cache, 0, 2), true, 1);
    check(!flat.contains("callTree") && tree({chain})[0]["children"][0]["children"].size() == 1,
          "flat JSON has no callTree and topN does not limit tree");
    check(readProfileToJson(0, false, 20, false, 2).dump() == profileToJson(getProfile(), false, 20).dump(),
          "tree false uses byte-identical flat JSON path");
    check(readProfileToJson(0, false, 20, true, 2)["callTree"].is_array(), "live internal read includes optional callTree");
    check(Profile{}.sampleHz == 1000 && getProfile().sampleHz == 1000, "public and session defaults are 1000 Hz");
}
void threadSelection() {
#if TC_TEST_LINUX_PROFILER || TC_TEST_MACH_PROFILER || TC_TEST_WIN_PROFILER
    if (!isProfilingSupported()) return;
    check(startProfiling(100, 10), "thread selection starts a run");
    const double early = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const auto a = registerProfileThread(71, 1, "worker-a");
    const auto b = registerProfileThread(72, 1, "worker-b");
    check(a != b && a > 0 && b > a, "positive distinct monotonic thread IDs");
    check(registerProfileThread(71, 1, "worker-a-renamed") == a, "name refresh preserves identity");
    const std::vector<ProfileFunction> functions{{"a-leaf", {}, "synthetic", 0xa1}, {"a-root", {}, "synthetic", 0xa2},
        {"b-leaf", {}, "synthetic", 0xb1}, {"b-root", {}, "synthetic", 0xb2}};
    auto append = [&](uint64_t thread, double time, std::vector<size_t> frames, bool dropped = false, bool truncated = false) {
        ProfileCapturedSample sample;
        sample.time = time; sample.frames = std::move(frames); sample.dropped = dropped; sample.truncated = truncated;
        // The seam must strip even accidentally supplied main attribution.
        sample.id = 99; sample.type = 0; sample.phase = ProfilePhase::Draw; sample.scoped = true;
        appendProfileThreadSample(thread, std::move(sample), functions);
    };
    append(a, early, {0, 1}); append(b, early, {2, 3});
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    const double late = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    append(a, late, {0, 1}, false, true); append(a, late, {}, true); append(b, late, {2, 3});
    const double beforeStop = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    stopProfiling();
    const auto main = getProfile();
    const auto explicitMain = getProfile(0, main.threads.front().id);
    check(internal::profileToJson(main, true, 1000) == internal::profileToJson(explicitMain, true, 1000) &&
        std::none_of(main.functions.begin(), main.functions.end(), [](const auto& f) { return f.module == "synthetic"; }),
        "omitted thread preserves main snapshot");
    const auto pa = getProfile(0, a), pb = getProfile(0, b);
    check(pa.samples == 2 && pa.dropped == 1 && pa.truncated == 1 && pa.unattributed == 2 &&
        pb.samples == 2 && pb.functions.front().name == "b-leaf" && pa.functions.front().name == "a-leaf",
        "selected functions and quality counts belong to each worker");
    check(pa.nodes.empty() && pa.classes.empty() && pa.edges.empty(), "worker has no main-only attribution");
    const auto ta = profileCallTree(snapshotProfile(0, a), 1).dump();
    const auto tb = profileCallTree(snapshotProfile(0, b), 1).dump();
    check(ta.find("a-leaf") != std::string::npos && ta.find("b-leaf") == std::string::npos &&
        tb.find("b-leaf") != std::string::npos && tb.find("a-leaf") == std::string::npos, "selected trees remain distinct");
    // Anchor at stop, not at the later (potentially expensive Debug) aggregation.
    const double tail = beforeStop - late + 0.02;
    const auto row = [](const Profile& p, uint64_t id) -> const ProfileThread& {
        return *std::find_if(p.threads.begin(), p.threads.end(), [=](const auto& t) { return t.id == id; });
    };
    const auto recent = getProfile(tail, a);
    check(recent.samples == 1 && row(recent, a).samples == 1 && row(recent, b).samples == 1 &&
        row(pa, a).samples == 2 && row(pa, b).samples == 2, "per-thread counts follow trailing request window");
    const auto reused = registerProfileThread(71, 2, "new-incarnation");
    check(reused > b && getProfile(0, a).samples == 2 && getProfile(0, reused).samples == 0,
        "native ID reuse gets new identity while exited row remains selectable");
    resetProfiling();
    const auto cleared = getProfile(0, a);
    check(cleared.samples == 0 && cleared.threads.size() == main.threads.size() + 1 && row(cleared, a).id == a &&
        std::all_of(cleared.threads.begin(), cleared.threads.end(), [](const auto& t) { return t.samples == 0; }),
        "reset keeps thread identities and clears all counts");
    bool threw = false;
    try { (void)getProfile(0, UINT64_MAX); } catch (const std::invalid_argument&) { threw = true; }
    check(threw, "unknown explicit thread throws invalid_argument");
    check(startProfiling(100, 10), "restart creates a new run");
    threw = false;
    try { (void)getProfile(0, a); } catch (const std::invalid_argument&) { threw = true; }
    check(threw && isProfiling() && getProfile().threads.front().id > reused, "stale selection throws without stopping new run");
    stopProfiling();
#if TC_TEST_MACH_PROFILER || TC_TEST_LINUX_PROFILER || TC_TEST_WIN_PROFILER
    const auto production = getProfile();
    check(production.threads.front().main && std::none_of(production.threads.begin(), production.threads.end(),
        [](const auto& t) { return t.name == "tc-profiler"; }), "production excludes sampler");
#else
    check(getProfile().threads.size() == 1 && getProfile().threads.front().main, "production captures only main and excludes sampler");
#endif
    check(startProfiling(100, 0.03), "short retention run starts");
    const auto shortLived = registerProfileThread(73, 1, "exited");
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    append(shortLived, now, {0, 1});
    const auto mainId = getProfile().threads.front().id;
    resetProfiling();
    check(getProfile().threads.front().id == mainId && getProfile(0, shortLived).samples == 0 && isProfiling(),
        "running reset keeps identities and clears worker counts");
    const double afterReset = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    append(shortLived, afterReset, {0, 1});
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    const auto expired = getProfile(0, shortLived);
    check(expired.samples == 0 && expired.functions.empty() && expired.threads.size() >= 2 && row(expired, shortLived).id == shortLived && row(expired, shortLived).entry.empty(),
        "expiry clears samples and stacks while retaining exited thread row");
    stopProfiling();
#endif
}

void threadEntryReadCost() {
#if TC_TEST_LINUX_PROFILER
    if (!std::getenv("TC_THREAD_ENTRY_BENCH")) return;
    using namespace internal;
    for (size_t perThread : {1000u, 10000u}) {
        startProfiling(1, 60);
        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const std::vector<ProfileFunction> symbols{{.name = "leaf", .module = "fixture", .address = 1}, {.name = "Worker::run()", .module = "fixture", .address = 2}, {.name = "start_thread", .module = "fixture", .address = 3}};
        for (size_t t = 0; t < 16; ++t) {
            const auto id = registerProfileThread(9000 + t, 1, "");
            for (size_t i = 0; i < perThread; ++i) {
                ProfileCapturedSample sample; sample.time = now; sample.frames = {0, 1, 2};
                appendProfileThreadSample(id, std::move(sample), symbols);
            }
        }
        stopProfiling();
        double copyUs = 0, computeUs = 0;
        for (int i = 0; i < 31; ++i) {
            const auto begin = std::chrono::steady_clock::now();
            auto snapshot = snapshotProfile(0);
            const auto copied = std::chrono::steady_clock::now();
            const auto profile = aggregateProfile(snapshot);
            const auto end = std::chrono::steady_clock::now();
            if (i) {
                copyUs += std::chrono::duration<double, std::micro>(copied - begin).count();
                computeUs += std::chrono::duration<double, std::micro>(end - copied).count();
            }
            if (i == 0) check(profile.threads[1].entry == "Worker::run()", "synthetic stored runtime roots resolve through read snapshot");
        }
        std::printf("ENTRY_READ threads=16 samples_per_thread=%zu depth=3 reads=30 snapshot_us=%.3f compute_us=%.3f total_us=%.3f\n",
            perThread, copyUs / 30, computeUs / 30, (copyUs + computeUs) / 30);
    }
    resetProfiling();
#endif
}

// Opt in separately: the review shape stresses distinct deep paths, not sample count alone.
void threadEntryDeepReadCost() {
#if TC_TEST_LINUX_PROFILER
    if (!std::getenv("TC_THREAD_ENTRY_DEEP_BENCH")) return;
    using namespace internal;
    startProfiling(1, 60);
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    stopProfiling();
    std::vector<ProfileFunction> symbols;
    for (size_t i = 0; i < 64; ++i) {
        auto name = "EntryBench::function" + std::to_string(i) + "(std::string const&, std::vector<unsigned long>)";
        name.resize(69, ' ');
        symbols.push_back({.name = name, .module = "fixture", .address = i + 1});
    }
    for (size_t t = 0; t < 8; ++t) {
        const auto id = registerProfileThread(19000 + t, 1, "");
        for (size_t i = 0; i < 60000; ++i) {
            const size_t path = i % 4096;
            ProfileCapturedSample sample; sample.time = now;
            sample.frames = {path % 64, path / 64, t};
            for (size_t depth = 3; depth < 32; ++depth) sample.frames.push_back((path + depth) % 64);
            appendProfileThreadSample(id, std::move(sample), symbols);
        }
    }
    double copyUs = 0, computeUs = 0;
    for (int i = 0; i < 6; ++i) {
        const auto begin = std::chrono::steady_clock::now();
        auto snapshot = snapshotProfile(0);
        const auto copied = std::chrono::steady_clock::now();
        const auto profile = aggregateProfile(snapshot);
        const auto end = std::chrono::steady_clock::now();
        if (i) {
            copyUs += std::chrono::duration<double, std::micro>(copied - begin).count();
            computeUs += std::chrono::duration<double, std::micro>(end - copied).count();
        }
        if (!i) check(profile.threads.size() == 9 && profile.threads[1].samples == 60000 && !profile.threads[1].entry.empty(),
            "deep entry benchmark retains all thread samples and entries");
    }
    std::printf("ENTRY_DEEP_READ threads=8 samples_per_thread=60000 paths_per_thread=4096 depth=32 names=64 name_bytes=69 reads=5 snapshot_us=%.3f compute_us=%.3f total_us=%.3f\n",
        copyUs / 5, computeUs / 5, (copyUs + computeUs) / 5);
    resetProfiling();
#endif
}

void threadEntries() {
    using namespace internal;
#if TC_TEST_LINUX_PROFILER
    check(startProfiling(1, 60), "entry fixture starts");
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    stopProfiling();
    const auto a = registerProfileThread(8100, 1, "");
    const auto b = registerProfileThread(8101, 1, "");
    const std::vector<ProfileFunction> symbols{{.name = "leaf", .module = "app", .address = 1}, {.name = "Worker::run()", .module = "app", .address = 2},
        {.name = "std::__invoke<void>()", .module = "runtime", .address = 3}, {.name = "std::__invoke_impl<void>()", .module = "runtime", .address = 4},
        {.name = "start_thread", .module = "runtime", .address = 5}, {.name = "thread_start", .module = "runtime", .address = 6}, {.name = "Alpha::run()", .module = "app", .address = 7},
        {.name = "trussc::Thread::startThread()::{lambda()#1}::operator()()", .module = "runtime", .address = 8}, {.name = "_pthread_start", .module = "runtime", .address = 9},
        {.name = "[unresolved]", .module = "", .address = 0}, {.name = "_start", .module = "runtime", .address = 10}};
    auto append = [&](uint64_t id, std::vector<size_t> frames) {
        ProfileCapturedSample sample; sample.time = now; sample.frames = std::move(frames);
        appendProfileThreadSample(id, std::move(sample), symbols);
    };
    append(a, {0, 1, 2, 3, 4, 5}); append(a, {0, 1, 2, 3, 4, 5}); append(a, {0, 6, 7, 8});
    append(b, {0, 6, 7, 8}); append(b, {0, 6, 7, 8}); append(b, {0, 1, 2, 3, 4, 5});
    const auto row = [](const Profile& p, uint64_t id) {
        return *std::find_if(p.threads.begin(), p.threads.end(), [=](const auto& t) { return t.id == id; });
    };
    auto snapshot = snapshotProfile(0);
    auto profile = aggregateProfile(snapshot);
    check(row(profile, a).entry == "Worker::run()" && row(profile, b).entry == "Alpha::run()",
        "per-thread live stack counts choose entries independently despite shared interner references");
    append(a, {0, 6, 7, 8});
    check(row(getProfile(), a).entry == "Alpha::run()", "entry ties use lexical symbol order");
    check(row(getProfile(std::numeric_limits<double>::min()), a).samples == 0 &&
        row(getProfile(std::numeric_limits<double>::min()), a).entry == "Alpha::run()",
        "entry label uses retained window even when the requested sub-window has no samples");
    const auto c = registerProfileThread(8102, 1, "");
    append(c, {0, 9, 10});
    check(getProfile(0, c).threads.back().entry == "leaf", "stored unresolved and CRT roots cannot override an application symbol");
    const auto d = registerProfileThread(8103, 1, "");
    append(d, {9});
    check(getProfile(0, d).threads.back().entry.empty(), "stored unresolved-only stack has no entry");
    resetProfiling();
    check(row(getProfile(), a).entry.empty() && row(aggregateProfile(snapshot), a).entry == "Worker::run()",
        "reset clears live stack counts while detached snapshots retain their own symbol names");
#endif
    // Exercise resolver provenance, including a fallback whose text looks like a real symbol.
    const auto fallback = nameProfileFunction(0x1000, "libc.so.6", 0x1000, "", 0, false);
    const auto namedLikeFallback = nameProfileFunction(0x1000, "app", 0x1000, "libc.so.6+0x0", 0x1000, false);
    check(!fallback.knownSymbol && namedLikeFallback.knownSymbol &&
        !profileEntrySymbol(fallback, fallback.knownSymbol) && profileEntrySymbol(namedLikeFallback, namedLikeFallback.knownSymbol),
        "module-offset eligibility uses resolver provenance rather than guessing from label text");
    ProfileSymbols resolved;
    resolved.function(0x1000, false, [&](uintptr_t) { return fallback; });
    resolved.function(0x2000, false, [&](uintptr_t) { return namedLikeFallback; });
    check(!resolved.entrySymbols[0] && resolved.entrySymbols[1],
        "symbol cache preserves known-symbol provenance when preparing immutable entry names");
    auto entryFor = [&](std::vector<ProfileResolvedFunction> frames) {
        ProfileReadSnapshot input;
        input.profile.threads.push_back({1, "", 1, false, {}});
        ProfileEntryCount entry; entry.samples = 1;
        for (auto frame = frames.rbegin(); frame != frames.rend(); ++frame) {
            if (auto name = profileEntrySymbol(*frame, frame->knownSymbol)) {
                entry.function = 0; input.entrySymbols.push_back(std::move(name)); break;
            }
        }
        input.threadEntries.push_back({{entry}});
        return aggregateProfile(input).threads[0].entry;
    };
    for (const auto* root : {"[unresolved]", "[stub] app_fn", "_start", "__libc_start_main", "__libc_start_call_main",
            "mainCRTStartup", "WinMainCRTStartup", "__scrt_common_main_seh", "invoke_main", "start"}) {
        check(entryFor({ProfileFunction{"app_fn", {}, "app", 1}, ProfileFunction{root, {}, "runtime", 2}}) == "app_fn",
            "unknown, stub and platform CRT startup roots do not override app_fn");
    }
    check(entryFor({ProfileFunction{"app_fn", {}, "app", 1}, fallback}) == "app_fn", "app_fn wins over module-offset fallback");
    check(entryFor({ProfileFunction{"[unresolved]", {}, "", 0}}).empty() && entryFor({fallback}).empty(),
        "unknown-only stacks have empty entries");
    for (const auto* trampoline : {"std::__1::__thread_proxy<std::tuple<lambda>>()",
            "std::__1::__thread_proxy[abi:ne220106]<std::tuple<lambda>>()",
            "void* std::__1::__thread_proxy[abi:ne220106]<std::tuple<lambda>>(void*)",
            "std::thread::_State_impl<std::thread::_Invoker<std::tuple<lambda>>>::_M_run()",
            "std::thread::_Invoke<std::tuple<lambda>, 0>(void*)"}) {
        check(entryFor({ProfileFunction{"lambda::operator()()", {}, "app", 1},
                ProfileFunction{trampoline, {}, "runtime", 2}, ProfileFunction{"start_thread", {}, "runtime", 3}}) == trampoline,
            "lambda std::thread entry retains the outermost callable-carrying trampoline");
    }
    check(entryFor({ProfileFunction{"_pthread_wqthread", {}, "runtime", 1},
            ProfileFunction{"start_wqthread", {}, "runtime", 2}}).empty(), "GCD-only worker stack has no entry");
    check(entryFor({ProfileFunction{"clone(void*)", {}, "app", 1}}) == "clone(void*)",
        "application overload named like a C runtime frame stays an entry");
    check(entryFor({ProfileFunction{"my_start_thread_app", {}, "app", 1}}) == "my_start_thread_app",
        "application symbols merely containing runtime words remain eligible");
}

void coreThreadNames() {
#if TC_TEST_LINUX_PROFILER
    auto comm = [] {
        std::ifstream file("/proc/self/task/" + std::to_string(syscall(SYS_gettid)) + "/comm");
        std::string name; std::getline(file, name); return name;
    };
    struct Worker : Thread {
        std::function<std::string()> readName;
        std::promise<std::string> name;
        void threadedFunction() override { name.set_value(readName()); }
    } worker;
    worker.readName = comm;
    auto result = worker.name.get_future(); worker.startThread();
    check(result.get() == "Worker", "tc::Thread native Linux comm name");
    worker.waitForThread();
    std::promise<std::string> schedulerName;
    auto scheduled = schedulerName.get_future();
    const auto owner = internal::AsyncScheduler::newOwner();
    internal::AsyncScheduler::get().after(owner, 0, [&] { schedulerName.set_value(comm()); });
    check(scheduled.get() == "tc-scheduler", "scheduler native Linux comm name");
    internal::AsyncScheduler::get().cancelOwner(owner);
#endif
}

#if TC_TEST_LINUX_PROFILER
void throwSamplerDiscovery() { throw std::runtime_error("injected sampler discovery failure"); }
void throwUnknownSamplerDiscovery() { throw 17; }
void samplerExitDiagnostics() {
    stopProfiling();
    const auto previous = mcp::getToolLevel();
    mcp::setToolLevel(mcp::ToolLevel::Control);
    std::atomic<unsigned> warnings{0};
    std::atomic<bool> hasReason{false}, reentrantSafe{false};
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level != LogLevel::Warning || e.message.find("sampler stopped during Linux thread discovery") == std::string::npos) return;
        const bool reason = e.message.find("injected sampler discovery failure") != std::string::npos ||
            e.message.find("unknown exception") != std::string::npos;
        hasReason.store(reason);
        // Application listeners can call profiler controls. They must not join
        // the delivering sampler or recursively dispatch another diagnostic.
        const bool stopped = !isProfiling();
        stopProfiling(); resetProfiling();
        reentrantSafe.store(stopped && !startProfiling());
        warnings.fetch_add(1);
    });
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        hasReason.store(false); reentrantSafe.store(false);
        if (attempt != 1)
            profileSamplerDiscoveryForTest.store(attempt == 2 ? throwUnknownSamplerDiscovery : throwSamplerDiscovery);
        check(startProfiling(1000, 10), "exception fixture starts sampler");
        if (attempt == 1) {
            check(waitForProfile([](const Profile& profile) { return profile.samples > 0; }) && isProfiling(),
                  "restart captures before periodic discovery injection");
            profileSamplerDiscoveryForTest.store(throwSamplerDiscovery);
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (isProfiling() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
        check(!isProfiling(), "sampler exception clears isProfiling without stop");
        const auto reply = Json::parse(mcp::internal::Server::instance().processMessage(
            Json{{"jsonrpc", "2.0"}, {"id", "sampler-exit"}, {"method", "tools/call"},
                {"params", {{"name", "tc_get_profile"}, {"arguments", {{"action", "read"}}}}}}.dump()));
        const auto result = Json::parse(reply["result"]["content"][0]["text"].get<std::string>());
        check(result["running"] == false, "MCP read reports sampler death without stop");
        stopProfiling(); // Joins warning delivery before checking listener state.
        check(warnings.load() == attempt + 1 && hasReason.load(), "sampler exit warning repeats with exception reason");
        check(reentrantSafe.load(), "sampler exit listener can query and cannot reenter profiler controls");
        profileSamplerDiscoveryForTest.store(nullptr);
        check(startProfiling(1000, 10), "profiling restarts after sampler exception");
        // Poll: initial discovery can take longer than one tick on a loaded machine.
        const auto sampleDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (isProfiling() && getProfile().samples == 0 && std::chrono::steady_clock::now() < sampleDeadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        check(isProfiling() && getProfile().samples > 0, "restarted sampler captures samples");
        stopProfiling();
    }
    // Compare a real sampled Node across normal and exceptional stops. Its
    // destructor must retire retained samples even after sampler failure.
    for (const bool abnormal : {false, true}) {
        auto node = std::make_unique<Node>();
        const auto id = node->getInstanceId();
        check(startProfiling(1000, 10), "retirement fixture starts sampler");
        const auto alive = [&] {
            const auto profile = getProfile();
            return std::any_of(profile.nodes.begin(), profile.nodes.end(),
                [&](const auto& row) { return row.id == id && row.alive; });
        };
        {
            ProfileScope scope(id, &typeid(Node), ProfilePhase::Update);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
            while (sampledScopeExpected && !alive() && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
            checkSampledScope(alive(), "retirement fixture samples live Node before stop");
            if (abnormal) {
                profileSamplerDiscoveryForTest.store(throwSamplerDiscovery);
                // Give discovery its own bound, independent of attribution.
                const auto failureDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
                while (isProfiling() && std::chrono::steady_clock::now() < failureDeadline) std::this_thread::yield();
                check(!isProfiling(), "periodic discovery failure stops sampled Node session");
            }
        }
        stopProfiling();
        profileSamplerDiscoveryForTest.store(nullptr);
        checkSampledScope(alive(), "stopped session retains live Node");
        node.reset();
        check(!alive(), "Node destruction retires samples after normal or abnormal stop");
    }
    mcp::setToolLevel(previous);
}
#endif

void mcpTool() {
    const auto previous = mcp::getToolLevel();
    auto call = [](const Json& args) {
        return Json::parse(mcp::internal::Server::instance().processMessage(
            Json{{"jsonrpc", "2.0"}, {"id", "profile-test"}, {"method", "tools/call"},
                {"params", {{"name", "tc_get_profile"}, {"arguments", args}}}}.dump()));
    };
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
    check(call(Json::object())["result"].value("isError", false), "MCP profile read requires Control grant");
    mcp::setToolLevel(mcp::ToolLevel::Control);
    auto content = [&](const Json& args) {
        const auto reply = call(args);
        return Json::parse(reply["result"]["content"][0]["text"].get<std::string>());
    };
    for (const auto& args : {Json{{"action", "invalid"}}, Json{{"sampleHz", 100}}, Json{{"unknown", true}},
            Json{{"action", "start"}, {"sampleHz", 1001}}, Json{{"action", "start"}, {"windowSeconds", 3601}},
            Json{{"action", "start"}, {"sampleHz", 0}}, Json{{"seconds", -1}}, Json{{"topN", 0}},
            Json{{"action", "start"}, {"tree", false}}, Json{{"action", "reset"}, {"tree", true}},
            Json{{"action", "start"}, {"treeMinSamples", 2}}, Json{{"action", "reset"}, {"treeMinSamples", 1}},
            Json{{"tree", 1}}, Json{{"tree", "true"}}, Json{{"tree", nullptr}},
            Json{{"treeMinSamples", 0}}, Json{{"treeMinSamples", -1}}, Json{{"treeMinSamples", 1.5}},
            Json{{"treeMinSamples", true}}, Json{{"treeMinSamples", "2"}}, Json{{"treeMinSamples", nullptr}},
            Json{{"topN", 1001}}, Json{{"topN", 1.5}}, Json{{"topN", "20"}}, Json{{"seconds", nullptr}}}) {
        const auto reply = content(args);
        check(reply["status"] == "error" && reply.contains("supported") && reply.contains("running") && reply["message"].get<std::string>().find("supported only") == std::string::npos,
              "MCP rejects invalid fields before taking action and reports capability/state");
    }
    const auto read = content(Json::object());
#if (defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))) || TC_TEST_LINUX_PROFILER || TC_TEST_WIN_PROFILER
    check(read["status"] == "ok" && read["supported"] == true && read["schemaVersion"] == 1 &&
          !read.contains("callTree") && read["edges"].is_array() && read["functions"].is_array() && read["nodes"].is_array() && read["classes"].is_array(),
          "MCP default read returns PR1 snapshot lists");
#else
    check(read["status"] == "error" && read["supported"] == false && read["running"] == false,
          "MCP unsupported platform reports capability/state");
#endif
    for (const char* action : {"read", "stop"}) {
        const auto valid = content(Json{{"action", action}, {"tree", true}, {"treeMinSamples", 1}});
#if (defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))) || TC_TEST_LINUX_PROFILER || TC_TEST_WIN_PROFILER
        check(valid["status"] == "ok" && valid["callTree"].is_array(), "read/stop accept tree options");
#else
        check(valid["message"].get<std::string>().find("supported only") != std::string::npos,
              "read/stop accept tree options before unsupported-platform check");
#endif
    }
#if TC_TEST_LINUX_PROFILER
    const auto started = content(Json{{"action", "start"}});
    check(started["status"] == "ok" && started["supported"] == true && started["running"] == true,
        "MCP starts Linux profiling with unchanged defaults");
    const auto stopped = content(Json{{"action", "stop"}});
    check(stopped["status"] == "ok" && stopped["running"] == false, "MCP stops Linux profiling");
#endif
#if TC_TEST_WIN_PROFILER
    const auto winStarted = content(Json{{"action", "start"}});
    check(winStarted["status"] == "ok" && winStarted["supported"] == true && winStarted["running"] == true,
        "MCP starts Windows profiling with unchanged defaults");
    const auto winStopped = content(Json{{"action", "stop"}});
    check(winStopped["status"] == "ok" && winStopped["running"] == false, "MCP stops Windows profiling");
#endif
    mcp::setToolLevel(previous);
}
void cachingAndOrder() {
    ProfileSymbols cache;
    int resolutions = 0, demangles = 0;
    auto resolve = [&](uintptr_t lookup) { ++resolutions; return ProfileFunction{"fn", {}, "app", lookup, 0, 0}; };
    const auto first = cache.function(100, false, resolve);
    check(cache.function(100, false, resolve) == first && resolutions == 1,
          "repeated lookup PCs resolve only once");
    check(cache.function(101, true, resolve) == first && resolutions == 1,
          "return PCs cache by pc minus one, shared with leaf lookups");
    check(cache.function(100, true, resolve) != first && resolutions == 2,
          "same raw PC can require a different return-address lookup");
    auto demangle = [&](const char* name) { ++demangles; return std::string(name); };
    const auto type = cache.type(&typeid(Node), demangle);
    check(cache.type(&typeid(Node), demangle) == type && demangles == 1 &&
          cache.type(nullptr, demangle) == ProfileSymbols::noType, "RTTI pointer cache demangles once and accepts no scope");
    cache = {};
    cache.function(100, false, resolve);
    cache.type(&typeid(Node), demangle);
    check(resolutions == 3 && demangles == 2, "reset drops both lookup caches");

    auto a = sample(1, 2, "A", ProfilePhase::Update);
    auto b = sample(2, 9, "Z", ProfilePhase::Draw);
    auto c = b; c.time = 3;
    // Reverse address/ID/name order relative to sample frequency. Function
    // 300 ties 200 on self=0 but wins total=3 vs 1.
    const size_t extra = symbols.functions.size();
    symbols.functions.push_back({"third", {}, "app", 300, 0, 0});
    symbols.functions.push_back({"busy", {}, "app", 400, 0, 0});
    a.frames.push_back(extra); b.frames = {extra + 1, extra, a.frames[0]}; c.frames = b.frames;
    const auto out = readSyntheticProfile({a, b, c}, symbols, 0, 4);
    check(out.functions.size() == 4 && out.functions[0].address == 400 && out.functions[1].address == 100 &&
          out.functions[2].address == 300 && out.functions[3].address == 200,
          "functions sort by self descending with total descending for ties");
    check(out.nodes[0].id == 9 && out.nodes[0].samples == 2 && out.classes[0].type == "Z" && out.classes[0].samples == 2,
          "nodes and classes sort by samples descending");
}
void phaseCounters() {
    ProfileSymbols symbols;
    symbols.types = {"PhaseNode"};
    symbols.functions = {{"Renderer::render()", {}, "app", 0x20}};
    std::deque<SyntheticSample> entries;
    for (size_t i = 0; i < static_cast<size_t>(ProfilePhase::Count); ++i) {
        SyntheticSample entry;
        entry.scoped = true; entry.type = 0; entry.id = 321;
        entry.phase = static_cast<ProfilePhase>(i);
        entry.frames = {0, 0};
        entries.push_back(entry);
    }
    SyntheticSample unscoped;
    entries.push_back(unscoped);
    auto dropped = unscoped; dropped.dropped = true; entries.push_back(dropped);
    const auto profile = readSyntheticProfile(entries, symbols, 0, 1);
    const auto json = profileToJson(profile, true, 20);
    const size_t count = static_cast<size_t>(ProfilePhase::Count);
    check(profile.nodes[0].byPhase.size() == count && profile.classes[0].byPhase.size() == count &&
          json["nodes"][0]["byPhase"].size() == count && json["classes"][0]["byPhase"].size() == count,
          "Profile Node/class and JSON phase arrays follow enum count");
    bool all = true;
    for (size_t i = 0; i < count; ++i)
        all &= profile.nodes[0].byPhase[i] == 1 && profile.classes[0].byPhase[i] == 1;
    check(all, "all phases retain their own counters without a serialized sentinel");
    check(profile.samples == count + 1 && profile.unattributed == 1 && json["unattributed"] == profile.unattributed &&
          profile.dropped == 1, "unattributed counts accepted unscoped samples and JSON agrees");
    SyntheticStore stored(entries);
    auto snapshot = countProfileSamples(stored.samples, symbols, 0, 1);
    check(snapshot.stacks.size() == 2 && snapshot.stacks[0].byPhase[static_cast<size_t>(ProfilePhase::Draw)] == 1,
          "interned stacks retain phase correlation independently of scoped class totals");
    appendProfileLifecycle(snapshot, snapshot, -1);
    auto encoded = profileSnapshotToJson(snapshot, true, 1, false, 100);
    check(encoded["lifecycleClasses"].size() == 1 && encoded["lifecycleClasses"][0]["byPhase"] == Json::array({1,1,1,1,0,0}) &&
          encoded["lifecycleClasses"][0]["classes"] == Json::array({"Renderer"}) && !encoded.contains("lifecycleStacks"),
          "lifecycle class serialization keeps once-per-sample recursion counts regardless of topN/minSamples");
    appendProfileLifecycle(snapshot, snapshot, 4);
    appendProfileLifecycle(snapshot, snapshot, 5);
    encoded = profileSnapshotToJson(snapshot, true, 1, false, 100);
    uint64_t audioCount = 0, workerCount = 0;
    for (const auto& group : encoded["lifecycleClasses"]) {
        audioCount += group["byPhase"][4].get<uint64_t>();
        workerCount += group["byPhase"][5].get<uint64_t>();
    }
    check(audioCount == count + 1 && workerCount == count + 1,
          "audio and worker stack samples get their own lifecycle slots including unknown classes");
    ProfileReadSnapshot compact;
    compact.lifecycleRequested = true;
    compact.functions = {{"demo::Renderer<int>::render()", {}, "app", 1},
        {"demo::Renderer<int>::helper()", {}, "app", 2}, {"tcApp::draw()", {}, "app", 3},
        {"trussc::Node::draw()", {}, "app", 4}, {"demo+0x123", {}, "demo", 0x123}};
    ProfileCountedStack first;
    first.frames = {0, 0, 2, 3}; first.samples = 7;
    first.byPhase[static_cast<size_t>(ProfilePhase::Draw)] = 7;
    auto second = first; second.frames = {1, 2}; second.samples = 3;
    second.byPhase[static_cast<size_t>(ProfilePhase::Draw)] = 3;
    auto unknown = first; unknown.frames = {4}; unknown.samples = 5;
    unknown.byPhase[static_cast<size_t>(ProfilePhase::Draw)] = 5;
    compact.stacks = {first, second, unknown};
    const auto grouped = profileSnapshotToJson(compact, true, 1, false, 100);
    uint64_t allDraw = 0, rendererDraw = 0, unknownDraw = 0;
    bool templatePreserved = false;
    for (const auto& group : grouped["lifecycleClasses"]) {
        const auto draw = group["byPhase"][2].get<uint64_t>();
        allDraw += draw;
        if (group["classes"] == Json::array({"Renderer", "demo::Renderer<…>", "tcApp"})) rendererDraw += draw;
        if (group.contains("templates")) templatePreserved = true;
        if (group.contains("unresolved")) unknownDraw += draw;
    }
    check(allDraw == 15 && rendererDraw == 10 && unknownDraw == 5 && templatePreserved,
          "compact evidence preserves nested owners, recursion, specialization and unresolved denominators");


}

void expiry() {
    SyntheticSample death; death.time = 6; death.id = 42; death.retired = true;
    auto earlier = sample(5.9, 42, "Particle", ProfilePhase::Update);
    earlier.truncated = true;
    auto staleDeath = death; staleDeath.time = 5.9; staleDeath.id = 7;
    SyntheticSample dropped; dropped.time = 6.2; dropped.dropped = true;
    auto staleDropped = dropped; staleDropped.time = 5.9;
    std::deque<SyntheticSample> entries{
        sample(1, 42, "Particle", ProfilePhase::Setup), death, earlier, staleDeath, staleDropped,
        sample(6.1, 43, "Emitter", ProfilePhase::Draw), dropped,
        sample(7, 43, "Emitter", ProfilePhase::Update)};
    expireSyntheticSamples(entries, 6);
    check(entries.size() == 7 && entries.front().retired && entries.front().time == 6,
          "front expiry removes expired samples and retains the exact cutoff");
    check(entries[1].time == 5.9 && entries[2].retired && entries[3].dropped,
          "expiry stops at the first non-expired record, retaining older records behind it");
    const auto result = readSyntheticProfile(entries, symbols, 6, 6.5);
    check(result.samples == 1 && result.dropped == 1 && result.truncated == 0,
          "out-of-order retention gives full-scan quality counts for the query window");
    check(result.functions.size() == 2 && result.functions[0].self == 1 && result.functions[0].total == 1 &&
          result.functions[1].self == 0 && result.functions[1].total == 1 &&
          result.edges.size() == 2 && result.edges[0].samples == 1 && result.edges[1].samples == 1,
          "out-of-order captures do not inflate function or edge counts");
    check(result.nodes.size() == 1 && result.nodes[0].id == 43 && result.nodes[0].alive &&
          result.nodes[0].samples == 1 && result.classes.size() == 1 &&
          result.classes[0].type == "Emitter" && result.classes[0].instances == 1 && result.classes[0].samples == 1 &&
          result.nodes[0].byPhase[static_cast<size_t>(ProfilePhase::Draw)] == 1 &&
          result.classes[0].byPhase[static_cast<size_t>(ProfilePhase::Draw)] == 1,
          "stale captures and retirements leave the expected full-scan node and class counts");
}
void aggregation() {
    std::deque<SyntheticSample> entries{
        sample(1, 0, "Particle", ProfilePhase::Setup),
        sample(2, 0, "Particle", ProfilePhase::Update),
        sample(3, 42, "Particle", ProfilePhase::Draw),
        sample(4, 43, "Emitter", ProfilePhase::Cleanup),
        sample(5, 42, "Particle", ProfilePhase::Event)};
    entries[2].truncated = true;
    auto wait = sample(6, 0, "", ProfilePhase::Present);
    entries.push_back(wait);
    SyntheticSample dropped; dropped.time = 7; dropped.dropped = true;
    entries.push_back(dropped);
    auto result = readSyntheticProfile(entries, symbols, 0, 7);
    check(result.samples == 6 && result.dropped == 1 && result.truncated == 1, "sample quality counters");
    check(result.functions.size() == 2 && result.functions[0].self == 6 && result.functions[0].total == 6 &&
          result.functions[1].self == 0 && result.functions[1].total == 6, "recursive functions total once per sample");
    check(result.nodes.size() == 3 && result.nodes[0].id == 0 && result.nodes[0].alive, "instance ID zero is attributed");
    check(result.classes.size() == 2 && result.classes[0].instances == 2 && result.classes[0].samples == 4,
          "class counts distinct sampled instances");
    check(result.nodes[0].byPhase[static_cast<size_t>(ProfilePhase::Setup)] == 1 &&
          result.nodes[0].byPhase[static_cast<size_t>(ProfilePhase::Update)] == 1 &&
          result.nodes[1].byPhase[static_cast<size_t>(ProfilePhase::Draw)] == 1 &&
          result.nodes[1].byPhase[static_cast<size_t>(ProfilePhase::Event)] == 1 &&
          result.classes[1].byPhase[static_cast<size_t>(ProfilePhase::Cleanup)] == 1, "per-phase counts");
    SyntheticSample death; death.time = 8; death.id = 42; death.retired = true;
    entries.push_back(death);
    result = readSyntheticProfile(entries, symbols, 0, 7);
    check(result.nodes.size() == 2 && result.classes[0].samples == 4 && result.classes[0].instances == 2,
          "dead instance folds into class even when death is outside selected subwindow");
    result = readSyntheticProfile(entries, symbols, 4, 7);
    check(result.samples == 3 && result.nodes.size() == 1 && result.classes[1].samples == 1,
          "trailing query selects samples without reviving dead instances");
    expireSyntheticSamples(entries, 6);
    check(entries.size() == 3 && entries.front().time == 6,
          "window expiry removes the expired prefix before aggregation");
    result = readSyntheticProfile(entries, symbols, 6, 9);
    check(result.samples == 1 && result.dropped == 1 && result.nodes.empty() && result.classes.empty(),
          "window expiry removes instance and class rows at exact synthetic times");
    auto gpu = readSyntheticProfile({sample(1, 99, "App", ProfilePhase::Present)}, symbols, 0, 2);
    check(gpu.nodes[0].byPhase[static_cast<size_t>(ProfilePhase::Present)] == 1 &&
          gpu.classes[0].byPhase[static_cast<size_t>(ProfilePhase::Present)] == 1,
          "Present phase reaches instance and class results");
    auto idle = readSyntheticProfile({sample(1, 99, "App", ProfilePhase::Idle)}, symbols, 0, 2);
    check(idle.classes[0].byPhase[static_cast<size_t>(ProfilePhase::Idle)] == 1, "Idle phase indexes its counter");
    expireSyntheticSamples(entries, 9);
    check(entries.empty(), "retirement records expire with the window");
}

#if TC_TEST_LINUX_PROFILER || TC_TEST_MACH_PROFILER || TC_TEST_WIN_PROFILER
void eventBusy() {
    // Mach/Windows thread-capture checks also use this helper as a timed workload.
    // Preserve their 100 ms spin per call; sample polling is a Linux fixture fix.
#if TC_TEST_LINUX_PROFILER
    const auto* scope = currentProfileScope().load();
    const auto id = scope ? scope->instanceId : 0;
    const auto phase = scope ? scope->phase : ProfilePhase::Count;
    const auto count = [&](const Profile& profile) {
        if (!sampledScopeExpected) return profile.samples;
        for (const auto& node : profile.nodes)
            if (node.id == id) return node.byPhase[static_cast<size_t>(phase)];
        return uint64_t{0};
    };
    const auto before = count(getProfile());
    check(waitForProfile([&](const Profile& profile) { return count(profile) > before; }),
          "event fixture observes a fresh sample before leaving callback");
#else
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
    while (std::chrono::steady_clock::now() < until) std::atomic_signal_fence(std::memory_order_seq_cst);
#endif
}
struct HoverMod : Mod {
    int entered = 0, left = 0;
    void onMouseEnter() override { checkDispatchScope(*getOwner(), ProfilePhase::Event); ++entered; }
    void onMouseLeave() override { checkDispatchScope(*getOwner(), ProfilePhase::Event); ++left; }
};
struct EventChild : RectNode {
    bool pressed = false;
    int entered = 0, left = 0;
    EventChild() { setSize(100, 100); enableEvents(); addMod<HoverMod>(); }
    void onMouseEnter() override {
        checkDispatchScope(*this, ProfilePhase::Event); ++entered;
    }
    void onMouseLeave() override {
        checkDispatchScope(*this, ProfilePhase::Event); ++left;
    }
    bool onMousePress(const MouseEventArgs&) override {
        checkDispatchScope(*this, ProfilePhase::Event);
        pressed = true; eventBusy(); return true;
    }
};
struct EventApp : App {
    std::shared_ptr<EventChild> child = std::make_shared<EventChild>();
    bool heavy = false, resized = false, dropped = false;
    EventApp() { checkDispatchScope(*this, ProfilePhase::Setup); }
    void setup() override { addChild(child); }
    void windowResized(int, int) override {
        if (!heavy) return;
        checkDispatchScope(*this, ProfilePhase::Event);
        resized = true; eventBusy();
    }
    void filesDropped(const DragDropEventArgs&) override {
        checkDispatchScope(*this, ProfilePhase::Event);
        dropped = true; eventBusy();
    }
};
void eventCapture() {
    getMainThreadId();
    beginRuntimeRun(); beginFrameworkLifetime();
    auto window = std::make_shared<Window>();
    WindowRequestAccess::bindForTests(*window, 313);
    retainRuntimeWindow(window);
    window->setApp<EventApp>();
    applyPendingAppForTests(*window);
    auto app = std::static_pointer_cast<EventApp>(window->getApp());
    auto& context = WindowRequestAccess::context(*window);
    context.fbWidth = context.fbHeight = 200; context.dpiScale = 1;
    syncWindowAppSize(*window, true);
    {
        WindowEntryScope entry(*window, false);
        EntryStackGuard update(AppEntry::Update);
        app->handleUpdate();
    }
    const bool started = startProfiling(1000, 10);
    check(started, "headless event capture starts");
    if (started) {
        sapp_event event{};
        event.type = SAPP_EVENTTYPE_MOUSE_DOWN; event.mouse_button = SAPP_MOUSEBUTTON_LEFT;
        event.mouse_x = event.mouse_y = 10;
        dispatchWindowEventForTests(&event, *window);
        auto updateHover = [&] {
            WindowEntryScope entry(*window, false);
            EntryStackGuard update(AppEntry::Update);
            // The production Window listener recomputes hover after handleUpdate.
            context.coreEvents->update.notify();
            checkDispatchScope(*app, ProfilePhase::Update);
        };
        event.type = SAPP_EVENTTYPE_MOUSE_MOVE;
        dispatchWindowEventForTests(&event, *window);
        updateHover();
        event.mouse_x = event.mouse_y = 150;
        dispatchWindowEventForTests(&event, *window);
        updateHover();
        const auto* mod = app->child->getMod<HoverMod>();
        check(app->child->entered == 1 && app->child->left == 1 && mod->entered == 1 && mod->left == 1,
              "production Window updates deliver child hover enter/leave and Mods as Event");
        app->heavy = true;
        context.fbWidth = 240;
        event.type = SAPP_EVENTTYPE_RESIZED;
        dispatchWindowEventForTests(&event, *window);
        event.type = SAPP_EVENTTYPE_FILES_DROPPED;
        dispatchWindowEventForTests(&event, *window);
        stopProfiling();
        const auto profile = getProfile();
        auto count = [&](uint64_t id, ProfilePhase phase) {
            for (const auto& node : profile.nodes)
                if (node.id == id) return node.byPhase[static_cast<size_t>(phase)];
            return uint64_t{0};
        };
#if TC_TEST_LINUX_PROFILER
        check(app->child->pressed && app->resized && app->dropped, "injected events reach child and App");
        checkSampledScope(count(app->child->getInstanceId(), ProfilePhase::Event) > 0,
              "busy onMousePress samples belong to the innermost child as Event");
        checkSampledScope(count(app->getInstanceId(), ProfilePhase::Event) > 0,
              "busy injected resize/drop samples belong to the App as Event");
#else
        check(app->child->pressed && count(app->child->getInstanceId(), ProfilePhase::Event) > 0,
              "busy onMousePress samples belong to the innermost child as Event");
        check(app->resized && app->dropped && count(app->getInstanceId(), ProfilePhase::Event) > 0,
              "busy injected resize/drop samples belong to the App as Event");
#endif
        // Production host-turn boundary, then a real OS wait, with no display.
        app->heavy = false;
        startProfiling(1000, 10);
        // A zero-sized framebuffer gates drawing without a graphics context.
        context.fbWidth = context.fbHeight = 0;
        {
            HostTurnScope host;
            enterWindowTick(*window, {313}, std::chrono::steady_clock::now(), 0.016, nullptr);
        }
#if TC_TEST_LINUX_PROFILER
        check(waitForProfile([&](const Profile& profile) {
            for (const auto& node : profile.nodes)
                if (node.id == app->getInstanceId() &&
                    node.byPhase[static_cast<size_t>(ProfilePhase::Idle)] > 0) return true;
            return false;
        }), "Idle fixture observes an App sample before stop");
#else
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
        while (std::chrono::steady_clock::now() < until)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
#endif
        stopProfiling();
        const auto idle = getProfile();
        bool hasIdle = false;
        for (const auto& node : idle.nodes)
            hasIdle |= node.id == app->getInstanceId() && node.byPhase[static_cast<size_t>(ProfilePhase::Idle)] > 0;
        check(hasIdle, "real sampler records Idle during an OS wait after the host turn");
        beforeHostTurn();
        check(profileAmbientSlot.load() == nullptr, "next host entry clears Idle");
        afterHostTurn();
    }
    clearProfileIdle();
    shutdownRuntime(); endFrameworkLifetime();
}
// Abort the fake acquire before touching graphics: the production beginPass
// entry and its scope still run, and the real sampler observes the blocked begin.
struct FakePassComplete {};
void swapchainBeginCapture() {
    beginRuntimeRun(); beginFrameworkLifetime();
    auto window = std::make_shared<Window>();
    WindowRequestAccess::bindForTests(*window, 314);
    retainRuntimeWindow(window);
    window->setApp<EventApp>();
    applyPendingAppForTests(*window);
    auto app = std::static_pointer_cast<EventApp>(window->getApp());
    auto& context = WindowRequestAccess::context(*window);
    context.acquireSwapchainUser = app.get();
    context.acquireSwapchain = [](void* user) -> sg_swapchain {
        checkDispatchScope(*static_cast<App*>(user), ProfilePhase::Present);
        eventBusy();
        throw FakePassComplete{};
    };
    const bool started = startProfiling(1000, 10);
    check(started, "headless swapchain begin capture starts");
    if (started) {
        WindowEntryScope entry(*window, false);
        EntryStackGuard draw(AppEntry::Draw);
        auto& target = context.swapchainTarget;
        auto* previousTarget = context.currentTarget;
        context.currentTarget = &target;
        const Node& child = *app->child;
        ProfileScope node(child.getInstanceId(), &typeid(child), ProfilePhase::Draw);
        try { target.beginPass(TargetPassStart::Initial); }
        catch (const FakePassComplete&) {}
        check(currentProfileScope().load() == &node,
              "swapchain begin restores the calling Node Draw scope after unwinding");
        // Transfer targets are offscreen and expose a begin callback without a GPU.
        RenderTarget offscreen;
        offscreen.passKind = TargetPassKind::Transfer;
        offscreen.owner = app->child.get();
        offscreen.beginTransfer = [](void* user) {
            checkDispatchScope(*static_cast<Node*>(user), ProfilePhase::Draw);
            eventBusy();
        };
        context.currentTarget = &offscreen;
        offscreen.beginPass(TargetPassStart::Initial);
        context.currentTarget = previousTarget;
    }
    stopProfiling();
    if (started) {
        const auto profile = getProfile();
        auto count = [&](uint64_t id, ProfilePhase phase) {
            for (const auto& node : profile.nodes)
                if (node.id == id) return node.byPhase[static_cast<size_t>(phase)];
            return uint64_t{0};
        };
#if TC_TEST_LINUX_PROFILER
        checkSampledScope(count(app->getInstanceId(), ProfilePhase::Present) > 0 &&
              count(app->child->getInstanceId(), ProfilePhase::Present) == 0,
              "blocked swapchain begin under Node Draw samples the App as Present");
        checkSampledScope(count(app->child->getInstanceId(), ProfilePhase::Draw) > 0,
              "offscreen pass begin retains Node Draw samples");
#else
        check(count(app->getInstanceId(), ProfilePhase::Present) > 0 &&
              count(app->child->getInstanceId(), ProfilePhase::Present) == 0,
              "blocked swapchain begin under Node Draw samples the App as Present");
        check(count(app->child->getInstanceId(), ProfilePhase::Draw) > 0,
              "offscreen pass begin retains Node Draw samples");
#endif
    }
    context.acquireSwapchain = nullptr;
    context.acquireSwapchainUser = nullptr;
    clearProfileIdle();
    shutdownRuntime(); endFrameworkLifetime();
}
void profileClassification() {
    for (const auto& [name, wait] : std::vector<std::pair<std::string, bool>>{
            {"mach_msg2_trap", true}, {"[stub] semaphore_timedwait_trap()", true},
            {"futex(int)", true}, {"NtWaitForSingleObject", true}, {"ZwDelayExecution", true},
            {"ZwWaitForMultipleObjects", true}, {"Zwanzig()", false}, {"__poll", true},
            {"pthread_cond_clockwait", true}, {"hashLookupHotLoop()", false}, {"pollSomething()", false}})
        check(isProfileWaitFunction(name) == wait, "shared wait classifier table");
    for (const auto& [module, app] : std::vector<std::pair<std::string, bool>>{
            {"/tmp/profiling", true}, {"profiling.EXE", true}, {"libguest.dylib.3.tmp.so", true},
            {"guest.dll.3.tmp.dll", true}, {"libguest.so", true}, {"libother.so", false}})
        check(isProfileAppModule(module, "profiling") == app, "shared app module classifier table");
    for (const auto& [name, source] : std::vector<std::pair<std::string, ProfileCodeSource>>{
            {"void trussc::Node::forEach<int>()", ProfileCodeSource::trussc},
            {"std::__1::vector<int>::size()", ProfileCodeSource::library},
            {"ImGui::Button()", ProfileCodeSource::addon}, {"User::run() (.cold.1)", ProfileCodeSource::app}})
        check(profileCodeSource(name, "profiling", false, "profiling") == source, "shared code source classifier table");
    for (const auto* name : {"main()", "_start", "WinMain", "__scrt_common_main_seh()", "wmainCRTStartup"})
        check(isProfileProgramEntry(name), "shared program entry classifier table");
    check(!isProfileProgramEntry("App::main()"), "member main is app code");

    ProfileReadSnapshot snapshot;
    snapshot.profile.samples = 20;
    snapshot.functions = {{"std::__1::__hash_table<int>::find<int>(int)", {}, "libguest.so", 1},
        {"User::lookup()", {}, "libguest.so", 2}, {"main()", {}, "libguest.so", 3},
        {"nanosleep()", {}, "libc.so", 4}, {"syscall", {}, "libc.so", 5},
        {"User::outer()", {}, "libguest.so", 6}};
    snapshot.stacks = {{{0, 1, 1, 5, 2}, 12}, {{4, 3, 1, 2}, 5}, {{0, 2}, 3}};
    const auto p = aggregateProfile(snapshot);
    uint64_t own = 0;
    for (const auto& fn : p.functions) {
        own += fn.own;
        if (fn.address == 2) check(fn.own == 12 && fn.total == 17, "nearest app owns non-wait library work once despite recursion");
        else check(fn.own == 0, "library, outer app, and program entries receive no own samples");
        // syscall only runs below nanosleep here, so it counts as part of that wait.
        check(fn.wait == (fn.address == 4 || fn.address == 5), "wait flag comes from the name or from running only below a wait");
    }
    check(p.waitSamples == 5 && own == 12 && own <= p.samples - p.waitSamples, "wait anywhere in stack excludes own attribution");
    {
        // glibc 2.41+ sleeps in an unnamed syscall trampoline below clock_nanosleep.
        ProfileReadSnapshot below;
        below.profile.samples = 13;
        below.functions = {{"libc.so.6+0xb46e0", {}, "libc.so.6", 1}, {"clock_nanosleep", {}, "libc.so.6", 2},
            {"User::sleepy()", {}, "libguest.so", 3}, {"libc.so.6+0x1b2b40", {}, "libc.so.6", 4}};
        below.stacks = {{{0, 1, 2}, 7}, {{3, 1, 2}, 2}, {{3, 2}, 4}};
        const auto b = aggregateProfile(below);
        for (const auto& fn : b.functions) {
            if (fn.address == 1) check(fn.wait, "a function seen only below a wait is a wait");
            if (fn.address == 4) check(!fn.wait, "a function also seen outside waits is not a wait");
            if (fn.address == 3) check(fn.own == 4, "trampoline below a wait leaves own unchanged");
        }
        check(b.waitSamples == 9, "trampolines below waits leave waitSamples unchanged");
    }
    const auto wire = profileToJson(p, true, 1);
    check(wire["functions"].size() == 2 && wire["waitSamples"] == 5 &&
        wire["functions"][1]["own"] == 12 && wire["functions"][1]["wait"] == false,
        "topN keeps own leader with no self samples and serializes new fields");
}
#if TC_TEST_LINUX_PROFILER || TC_TEST_MACH_PROFILER || TC_TEST_WIN_PROFILER
#if defined(_MSC_VER)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
uint64_t hashLookupHotLoop(const std::unordered_map<std::string, int>& values, const std::vector<std::string>& keys) {
    uint64_t sum = 0;
    for (int repeat = 0; repeat < 100; ++repeat)
        for (const auto& key : keys) {
            const auto found = values.find(key);
            if (found != values.end()) sum += static_cast<uint64_t>(found->second);
        }
    return sum;
}
void ownAndWaitCapture() {
    std::unordered_map<std::string, int> values;
    std::vector<std::string> keys;
    for (int i = 0; i < 2048; ++i) {
        keys.push_back(std::string(100, 'x') + std::to_string(i));
        values.emplace(keys.back(), i);
    }
    check(startProfiling(1000, 30), "own/wait capture starts");
    uint64_t sum = 0;
    // Process CPU time includes the sampler but cannot expire while descheduled.
    const auto begin = std::clock();
    do { sum += hashLookupHotLoop(values, keys); }
    while (double(std::clock() - begin) / CLOCKS_PER_SEC < .4);
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    stopProfiling();
    const auto p = getProfile();
    const auto hot = std::find_if(p.functions.begin(), p.functions.end(), [](const auto& fn) {
        // DbgHelp names (Windows) carry no parameter list, so match the bare name.
        return fn.name.find("hashLookupHotLoop") != std::string::npos;
    });
    check(sum > 0 && hot != p.functions.end() && hot->total > 0 && hot->own >= .7 * hot->total,
        "hash lookup app function owns most of its inclusive samples");
    uint64_t own = 0;
    bool waitLeaf = false;
    for (const auto& fn : p.functions) {
        own += fn.own;
        waitLeaf |= fn.wait && fn.self > 0;
        if (shortFunctionName(fn.name).starts_with("std::")) check(fn.own == 0, "std hash/library functions have zero own samples");
    }
    check(p.waitSamples > 0 && waitLeaf, "sleep produces wait samples and a flagged wait leaf");
    if (!(p.waitSamples > 0 && waitLeaf)) {
        // Name the leaves, so a C library whose wait leaf is not on the list can be added.
        logNotice("profiling test") << "waitSamples=" << p.waitSamples << " samples=" << p.samples;
        for (size_t i = 0; i < std::min<size_t>(8, p.functions.size()); ++i)
            logNotice("profiling test") << "  self=" << p.functions[i].self << " total=" << p.functions[i].total
                << " wait=" << p.functions[i].wait << " " << p.functions[i].name << " (" << p.functions[i].module << ")";
        for (const auto& e : p.edges)
            if (e.calleeShort.find("sleep") != std::string::npos || e.callerShort.find("sleep") != std::string::npos)
                logNotice("profiling test") << "  edge " << e.caller << " -> " << e.callee << " " << e.samples;
    }
    check(p.waitSamples <= p.samples && own <= p.samples - p.waitSamples, "real capture wait and own counts stay within selected samples");
}
#endif
void shortNames() {
    const std::pair<std::string_view, std::string_view> cases[] = {
        {"plain_symbol", "plain_symbol"}, {"_ZN3foo3barEv", "_ZN3foo3barEv"},
        {"0x1234", "0x1234"}, {"libfoo+0x123", "libfoo+0x123"},
        {"foo()", "foo()"}, {"foo(int, void (*)(int)) const", "foo(…) const"},
        {"std::__1::vector<std::__cxx11::basic_string<char>>::at(unsigned long)", "std::vector<…>::at(…)"},
        {"foo[abi:ne180100][abi:v160006](int)", "foo(…)"},
        {"A<B<C<D>>, E<F>>::f<G<H>>(int)", "A<…>::f<…>(…)"},
        {"A<>::f()", "A<…>::f()"},
        {"A::operator<(A const&) const", "A::operator<(…) const"},
        {"A::operator<<(int)", "A::operator<<(…)"},
        {"A::operator<=(A const&)", "A::operator<=(…)"},
        {"A::operator->()", "A::operator->()"},
        {"A::operator<=>(A const&) const", "A::operator<=>(…) const"},
        {"A::operator()<std::vector<int>>(int)", "A::operator()<…>(…)"},
        {"foo()::{lambda(int, int)#1}::operator()(int) const", "foo()::{lambda(…)#1}::operator()(…) const"},
        {"foo()::{lambda()#2}::operator()() const", "foo()::{lambda()#2}::operator()() const"},
        {"(anonymous namespace)::f()", "(anonymous namespace)::f()"},
        {"(anonymous namespace)::A<int>::f((anonymous namespace)::T)", "(anonymous namespace)::A<…>::f(…)"},
        {"`anonymous namespace'::hashLookupHotLoop", "`anonymous namespace'::hashLookupHotLoop"},
        {"public: class std::__1::vector<struct Thing> __cdecl Foo::bar(class X<int>, struct Y)",
         "public: class std::vector<…> __cdecl Foo::bar(…)"},
        {"std::__1::__hash_iterator<std::__1::__hash_node<std::__1::__hash_value_type<std::__1::basic_string<char>, int>, void*>*> std::__1::__hash_table<...>::find<std::__1::basic_string<char>>(std::__1::basic_string<char> const&)",
         "std::__hash_iterator<…> std::__hash_table<…>::find<…>(…)"},
    };
    for (const auto& [name, expected] : cases)
        check(shortProfileName(name) == expected, (std::string("short name: ") + std::string(name)).c_str());
    ProfileSymbols symbols;
    symbols.functions = {{"root<int>()", {}, "app", 1}, {"leaf(double)", {}, "app", 2}};
    ProfileStacks stacks;
    std::deque<ProfileSample> samples;
    ProfileCapturedSample sample; sample.time = 1; sample.frames = {1, 0};
    storeProfileSample(samples, stacks, std::move(sample));
    const auto profile = aggregateProfile(samples, symbols, 0, 2);
    const auto wire = profileToJson(profile, true, 100);
    check(wire["functions"][0]["shortName"] == "leaf(…)", "function shortName reaches MCP JSON");
    check(wire["edges"][0]["callerShort"] == "root<…>()" &&
          wire["edges"][0]["calleeShort"] == "leaf(…)", "edge short names reach MCP JSON");
}
void frameCounts() {
    auto* previous = currentWindowCtx();
    auto& ctx = nonWindowContext();
    currentWindowCtx() = &ctx;
    check(startProfiling(500, 2), "frame count session starts");
    const auto other = registerProfileThread(987654, 1, "frame-count-fixture");
    for (int i = 0; i < 40; ++i) {
        runMainUpdate();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    stopProfiling();
    const auto full = getProfile();
    const auto trailing = getProfile(full.seconds / 2);
    check(full.frames >= 39 && full.frames <= 40, "known update frame count retained");
    check(trailing.frames >= 16 && trailing.frames <= 24, "trailing half-window contains about half the frames");
    check(getProfile(0, other).frames == full.frames, "frame count is independent of selected thread");
    check(profileToJson(full, true, 100)["frames"] == full.frames, "MCP serializes frame count");
    resetProfiling();
    check(getProfile().frames == 0, "reset clears frame starts");
    currentWindowCtx() = previous;
}
struct HeadlessIdleApp : App {};
void headlessIdleCapture() {
    beginRuntimeRun(); beginFrameworkLifetime();
    const bool previousHeadless = headless::active;
    headless::active = true;
    auto& context = nonWindowContext();
    auto* previousContext = currentWindowCtx();
    currentWindowCtx() = &context;
    auto app = makeConstructedAppAt<HeadlessIdleApp>(&context);
    recordHeadlessAttachment(app, context);
    context.rootNode = app;
    auto listeners = registerHeadlessAppEventListeners(std::make_shared<std::weak_ptr<App>>(app));
    {
        AppOwnerScope owner(appOwner(*app));
        setupNodeOnce(*app);
    }
    check(openWindows().empty() && appOwner(*app)->window == nullptr,
          "production headless attachment has no retained Window");
    const bool started = startProfiling(1000, 10);
    check(started, "headless Idle capture starts");
    if (started) {
        { HostTurnScope host; }
        const auto* idle = profileAmbientSlot.load();
        const Node& appNode = *app;
        check(idle && idle->instanceId == appNode.getInstanceId() && idle->type == &typeid(appNode) &&
              idle->phase == ProfilePhase::Idle,
              "completed host turn publishes the headless App ID/type as Idle");
#if TC_TEST_LINUX_PROFILER
        check(waitForProfile([&](const Profile& profile) {
            for (const auto& node : profile.nodes)
                if (node.id == app->getInstanceId() &&
                    node.byPhase[static_cast<size_t>(ProfilePhase::Idle)] > 0) return true;
            return false;
        }), "Idle fixture observes an App sample before stop");
#else
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
        while (std::chrono::steady_clock::now() < until)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
#endif
        stopProfiling();
        const auto profile = getProfile();
        bool hasNode = false, hasClass = false;
        for (const auto& node : profile.nodes) {
            if (node.id != app->getInstanceId()) continue;
            hasNode = node.byPhase[static_cast<size_t>(ProfilePhase::Idle)] > 0;
            for (const auto& row : profile.classes)
                hasClass |= row.type == node.type && row.byPhase[static_cast<size_t>(ProfilePhase::Idle)] > 0;
        }
        check(hasNode && hasClass, "real headless Idle samples reach App Node and class rows");
        beforeHostTurn();
        check(profileAmbientSlot.load() == nullptr, "next headless host entry clears Idle");
        afterHostTurn();
    }
    check(startProfiling(500, 2), "headless catch-up frame session starts");
    const bool wasRunning = headless::running;
    headless::running = true;
    HeadlessUpdateState updateState;
    const auto updatesBefore = context.updateCount;
    runHeadlessUpdatePass(*app, context, updateState, 0.035, 0.01);
    stopProfiling();
    check(context.updateCount >= updatesBefore + 3 && getProfile().frames == 1,
          "multiple headless catch-up updates count as one loop frame");
    headless::running = wasRunning;
    clearProfileIdle();
    shutdownRuntime();
    currentWindowCtx() = previousContext;
    headless::active = previousHeadless;
    endFrameworkLifetime();
}

// Drive the real host poll/build-wait entry without a display or a compiler.
#if !TC_TEST_WIN_PROFILER // The mock build command is a POSIX shell script.
void reloadWaitCapture() {
    namespace fs = std::filesystem;
    beginRuntimeRun(); beginFrameworkLifetime();
    auto app = makeConstructedApp<HeadlessIdleApp>();
    hot_reload::Host host;
    host.guest.app = app;
    host.initialized = true;
    const auto directory = fs::temp_directory_path() /
        ("tc-profile-reload-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(directory);
    const auto command = directory / "mock-cmake";
    // A failed build retains the App and avoids needing a graphics backend.
#if TC_TEST_LINUX_PROFILER
    std::ofstream(command) << "#!/bin/sh\nwhile [ ! -f \"$0.ready\" ]; do sleep 0.01; done\nexit 1\n";
#else
    std::ofstream(command) << "#!/bin/sh\nsleep 0.15\nexit 1\n";
#endif
    fs::permissions(command, fs::perms::owner_all);
    std::ofstream(directory / "CMakeCache.txt") << "CMAKE_COMMAND:INTERNAL=" << command.string() << '\n';
    host.buildDir = directory.string();
    host.coreLibPath = (directory / "missing-core").string();
    bool published = false;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.message.find("Rebuilding guest...") == std::string::npos) return;
        const auto* scope = profileScopeSlot.load();
        const App& node = *app;
        published = scope && scope->instanceId == node.getInstanceId() &&
            scope->type == &typeid(node) && scope->phase == ProfilePhase::Event;
    });
    static hot_reload::Host* polling = nullptr;
    polling = &host;
    const bool started = startProfiling(1000, 10);
    check(started, "hot-reload wait capture starts");
#if TC_TEST_LINUX_PROFILER
    // Release the fake compiler only after the sampler has observed the host
    // wait; the deadline reports failure and still releases the child process.
    bool observedBuildWait = false;
    std::thread releaseBuild([&] {
        observedBuildWait = waitForProfile([&](const Profile& profile) {
            if (!sampledScopeExpected) return profile.samples > 0;
            for (const auto& node : profile.nodes)
                if (node.id == app->getInstanceId() &&
                    node.byPhase[static_cast<size_t>(ProfilePhase::Event)] > 0) return true;
            return false;
        });
        std::ofstream(command.string() + ".ready") << "ready\n";
    });
#endif
    host.reload();
    setHostReloadPoll(+[] { polling->poll(); });
    beforeHostTurn();
    check(published && profileScopeSlot.load() == nullptr,
          "reload entry publishes outgoing App/Event and restores the caller scope");
    afterHostTurn();
#if TC_TEST_LINUX_PROFILER
    releaseBuild.join();
    check(observedBuildWait, "fake compiler waits for observed sampler activity");
#endif
    setHostReloadPoll(nullptr); polling = nullptr;
    stopProfiling();
    bool sampled = false;
    for (const auto& node : getProfile().nodes)
        sampled |= node.id == app->getInstanceId() && node.byPhase[static_cast<size_t>(ProfilePhase::Event)] > 0;
#if TC_TEST_LINUX_PROFILER
    check(host.getApp() == app.get() && host.reloadCount == 0, "failed build retains App");
    checkSampledScope(sampled, "real host build wait samples carry App/Event");
#else
    check(sampled && host.getApp() == app.get() && host.reloadCount == 0,
          "real host build wait samples carry App/Event and failed build retains App");
#endif
    clearProfileIdle();
    fs::remove_all(directory);
    shutdownRuntime(); endFrameworkLifetime();
}
#endif // !TC_TEST_WIN_PROFILER

#endif

#if TC_TEST_LINUX_PROFILER
void elfFrameHeader() {
    // version / pcrel sdata4 pointer / udata4 count / datarel sdata4 table.
    std::vector<uint8_t> bytes{1, 0x1b, 3, 0x3b};
    const auto append = [&](const auto& value) {
        const auto offset = bytes.size();
        bytes.resize(offset + sizeof(value));
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    };
    append(int32_t{0x40}); append(uint32_t{2});
    append(int32_t{-0x100}); append(int32_t{0x50});
    append(int32_t{-0x80}); append(int32_t{0x60});
    const auto valid = bytes;
    const auto starts = parseProfileElfStarts(bytes, 0x2000);
    check(starts == std::vector<uintptr_t>{0x1f00, 0x1f80},
        "ELF eh_frame_hdr decodes sorted datarel signed initial locations");
    bytes.pop_back();
    check(parseProfileElfStarts(bytes, 0x2000).empty(), "ELF truncated eh_frame_hdr rejects the entire table");
    bytes = valid; bytes[3] = 0xbb;
    check(parseProfileElfStarts(bytes, 0x2000).empty(), "ELF indirect eh_frame_hdr encoding is unsupported");
    bytes = valid; bytes[3] = 0x31;
    check(parseProfileElfStarts(bytes, 0x2000).empty(), "ELF LEB128 eh_frame_hdr encoding is unsupported");
    bytes = valid;
    const int32_t unsorted = -0x200;
    std::memcpy(bytes.data() + 20, &unsorted, sizeof(unsorted));
    check(parseProfileElfStarts(bytes, 0x2000).empty(), "ELF unsorted eh_frame_hdr fails closed");
    check(parseProfileElfStarts(valid, 0x80).empty() && parseProfileElfStarts(valid, UINTPTR_MAX - 4).empty(),
        "ELF eh_frame_hdr relative address underflow and section overflow fail closed");

    // Exercise the real lookup with this synthetic table, including its lower bound.
    ProfileSymbols cache;
    const auto pc = reinterpret_cast<uintptr_t>(&tcProfilerLinuxBusy);
    const auto named = symbolizeProfileElf(pc, cache);
    auto& image = cache.elfImages.begin()->second;
    image.symbols.clear();
    image.starts = parseProfileElfStarts(valid, pc + 0x200);
    const auto before = symbolizeProfileElf(pc, cache), nextPc = symbolizeProfileElf(pc + 1, cache);
    check(before.address == pc && nextPc.address == pc + 1 && before.name != nextPc.name &&
          before.name.find("+0x") != std::string::npos,
        "ELF PC before first synthetic eh_frame_hdr entry uses distinct per-PC rows");
    image.starts.clear();
    check(symbolizeProfileElf(pc + 1, cache).address == pc + 1 && before.name != named.name,
        "ELF missing eh_frame_hdr uses the PC rather than an image-base or nearest-export key");
}

uintptr_t strippedLeaf = 0, strippedReturn = 0;
void observeStrippedCall(void* leaf, void* callerReturn) {
    strippedLeaf = reinterpret_cast<uintptr_t>(leaf);
    strippedReturn = reinterpret_cast<uintptr_t>(callerReturn);
}
void elfStrippedGuest() {
    void* handle = dlopen(TC_PROFILING_ELF_STRIPPED_GUEST, RTLD_NOW | RTLD_LOCAL);
    const auto run = handle ? reinterpret_cast<int(*)(void(*)(void*, void*))>(
        dlsym(handle, "tcProfilerElfStrippedRun")) : nullptr;
    check(run && run(observeStrippedCall) == 8 && strippedLeaf && strippedReturn,
        "stripped DSO fixture runs a real static outer-to-inner call");
    if (strippedLeaf && strippedReturn) {
        ProfileSymbols cache;
        SyntheticSample entry; entry.time = 1;
        const auto resolve = [&](uintptr_t pc) { return symbolizeProfileElf(pc, cache); };
        entry.frames = {cache.function(strippedLeaf, false, resolve), cache.function(strippedReturn, true, resolve)};
        const auto& inner = cache.functions[entry.frames[0]];
        const auto& outer = cache.functions[entry.frames[1]];
        const auto& image = cache.elfImages.begin()->second;
        check(findProfileElfSymbol(image, strippedLeaf) == nullptr && !image.starts.empty() &&
              inner.address == strippedLeaf && outer.address < strippedReturn && inner.address != outer.address &&
              inner.name.starts_with("libprofilingElfStrippedGuest.so+0x") &&
              outer.name.starts_with("libprofilingElfStrippedGuest.so+0x"),
            "stripped static functions have distinct unnamed eh_frame_hdr starts and labels");
        const auto out = readSyntheticProfile({entry}, cache, 0, 2);
        check(out.functions.size() == 2 && out.edges.size() == 1 &&
              out.edges[0].callerAddress == outer.address && out.edges[0].calleeAddress == inner.address &&
              out.edges[0].callerAddress != out.edges[0].calleeAddress,
            "stripped outer-to-inner call aggregates two function rows and no false self-edge");
        // An extent miss must stay unnamed even when dladdr offers a nearest export.
        auto& mutableImage = cache.elfImages.begin()->second;
        mutableImage.symbols.clear();
        mutableImage.starts.clear();
        const auto exportedPc = reinterpret_cast<uintptr_t>(run) + 1;
        const auto unnamed = symbolizeProfileElf(exportedPc, cache);
        check(unnamed.address == exportedPc && unnamed.name.starts_with("libprofilingElfStrippedGuest.so+0x"),
            "ELF extent miss never borrows dladdr's nearest exported name");
    }
    if (handle) dlclose(handle);
}

void elfPlt() {
    constexpr size_t sectionOffset = sizeof(Elf64_Ehdr), sectionCount = 9;
    constexpr size_t dataOffset = sectionOffset + sectionCount * sizeof(Elf64_Shdr);
    const char sectionNames[] = "\0.text\0.plt\0.plt.sec\0.plt.got\0.rela.plt\0.dynsym\0.dynstr\0.shstrtab";
    const char names[] = "\0getpid\0getppid\0textFunction";
    const size_t namesOffset = dataOffset + sizeof(sectionNames);
    const size_t symbolsOffset = namesOffset + sizeof(names);
    const size_t relocationsOffset = symbolsOffset + 4 * sizeof(Elf64_Sym);
    std::vector<uint8_t> bytes(relocationsOffset + 2 * sizeof(Elf64_Rela));
    const auto put = [&](size_t offset, const auto& value) { std::memcpy(bytes.data() + offset, &value, sizeof(value)); };
    Elf64_Ehdr header{};
    std::memcpy(header.e_ident, ELFMAG, SELFMAG);
    header.e_ident[EI_CLASS] = ELFCLASS64;
    header.e_ident[EI_DATA] = std::endian::native == std::endian::little ? ELFDATA2LSB : ELFDATA2MSB;
    header.e_ident[EI_VERSION] = EV_CURRENT; header.e_version = EV_CURRENT;
#if defined(__x86_64__)
    header.e_machine = EM_X86_64;
    constexpr size_t pltHeader = 16;
    constexpr auto jumpSlot = R_X86_64_JUMP_SLOT;
#else
    header.e_machine = EM_AARCH64;
    constexpr size_t pltHeader = 32;
    constexpr auto jumpSlot = R_AARCH64_JUMP_SLOT;
#endif
    header.e_type = ET_DYN; header.e_ehsize = sizeof(header);
    header.e_shoff = sectionOffset; header.e_shentsize = sizeof(Elf64_Shdr);
    header.e_shnum = sectionCount; header.e_shstrndx = 8;
    put(0, header);
    std::memcpy(bytes.data() + dataOffset, sectionNames, sizeof(sectionNames));
    std::memcpy(bytes.data() + namesOffset, names, sizeof(names));
    std::array<Elf64_Shdr, sectionCount> sections{};
    const auto section = [&](size_t index, size_t name, uint32_t type, size_t offset, size_t size) {
        auto& value = sections[index];
        value.sh_name = name; value.sh_type = type; value.sh_offset = offset; value.sh_size = size;
    };
    section(1, 1, SHT_PROGBITS, 0, 0x40);
    section(2, 7, SHT_PROGBITS, 0, pltHeader + 32);
    section(3, 12, SHT_PROGBITS, 0, 32);
    section(4, 21, SHT_PROGBITS, 0, 16);
    for (size_t i = 1; i <= 4; ++i) {
        sections[i].sh_addr = i * 0x100;
        sections[i].sh_flags = SHF_ALLOC | SHF_EXECINSTR;
        sections[i].sh_entsize = 16;
    }
    section(5, 30, SHT_RELA, relocationsOffset, 2 * sizeof(Elf64_Rela));
    sections[5].sh_entsize = sizeof(Elf64_Rela); sections[5].sh_link = 6;
    section(6, 40, SHT_DYNSYM, symbolsOffset, 4 * sizeof(Elf64_Sym));
    sections[6].sh_entsize = sizeof(Elf64_Sym); sections[6].sh_link = 7;
    section(7, 48, SHT_STRTAB, namesOffset, sizeof(names));
    section(8, 56, SHT_STRTAB, dataOffset, sizeof(sectionNames));
    const auto putSections = [&] { std::memcpy(bytes.data() + sectionOffset, sections.data(), sizeof(sections)); };
    putSections();
    Elf64_Sym imported{}; imported.st_name = 1; imported.st_info = ELF64_ST_INFO(STB_GLOBAL, STT_FUNC);
    put(symbolsOffset + sizeof(imported), imported);
    auto text = imported; text.st_name = 16; text.st_shndx = 1; text.st_value = 0x100; text.st_size = 0x40;
    put(symbolsOffset + 2 * sizeof(text), text);
    Elf64_Rela relocation{}; relocation.r_info = ELF64_R_INFO(1, jumpSlot);
    put(relocationsOffset, relocation);
    imported.st_name = 8;
    put(symbolsOffset + 3 * sizeof(imported), imported);
    auto secondRelocation = relocation; secondRelocation.r_info = ELF64_R_INFO(3, jumpSlot);
    put(relocationsOffset + sizeof(secondRelocation), secondRelocation);
    const auto valid = bytes;
    const auto resolve = [&](uintptr_t pc) {
        const auto image = parseProfileElf(bytes, 0x1000);
        if (auto stub = nameProfileElfStub(image, pc, "/tmp/app", 0x1000)) return *stub;
        const auto* symbol = findProfileElfSymbol(image, pc);
        return symbol ? ProfileFunction{symbol->name, {}, "/tmp/app", symbol->start, 0, 0} : ProfileFunction{};
    };
    const auto entry = resolve(0x1200 + pltHeader + 7);
    check(entry.name == "[stub] getpid" && entry.address == 0x1200 + pltHeader &&
        resolve(entry.address + 15).address == entry.address, "ELF PLT entry uses the imported target and one entry-start row");
    check(resolve(entry.address + 23).name == "[stub] getppid" && resolve(entry.address + 23).address == entry.address + 16,
        "ELF second PLT entry indexes its own relocation and symbol");
#if defined(__x86_64__)
    check(resolve(0x1309).name == "[stub] getpid" && resolve(0x1309).address == 0x1300,
        "ELF .plt.sec indexes JUMP_SLOT relocations without a header");
#endif
    check(resolve(0x1207).name == "[stub] app+0x200" && resolve(0x120f).address == 0x1200,
        "ELF PLT header uses one section fallback row");
    check(resolve(0x1407).name == "[stub] app+0x400" && resolve(0x140f).address == 0x1400,
        "ELF .plt.got uses one section fallback row");
    check(resolve(0x1107).name == "textFunction" && resolve(0x1107).address == 0x1100,
        "ELF PLT detection leaves text functions unchanged");
    const auto fallback = [&] { return resolve(0x1200 + pltHeader + 7).name == "[stub] app+0x200"; };
    sections[5].sh_size -= 1; putSections();
    check(fallback(), "ELF truncated relocation entry falls back to its PLT section");
    bytes = valid; bytes.pop_back();
    check(fallback(), "ELF relocation section truncated at EOF retains its PLT section");
    bytes = valid; relocation.r_info = ELF64_R_INFO(4, jumpSlot); put(relocationsOffset, relocation);
    check(fallback(), "ELF out-of-range relocation symbol index falls back safely");
    bytes = valid; relocation.r_info = ELF64_R_INFO(1, 0); put(relocationsOffset, relocation);
    check(fallback(), "ELF non-JUMP_SLOT relocation falls back safely");
    bytes = valid; sections[5].sh_size = 2 * sizeof(Elf64_Rela); sections[2].sh_size += 1; putSections();
    check(fallback(), "ELF unknown PLT layout falls back to its section");
    bytes = valid; header.e_shstrndx = SHN_XINDEX; sections[0].sh_link = 8;
    sections[2].sh_size = pltHeader + 32; put(0, header); putSections();
    check(resolve(0x1200 + pltHeader + 7).name == "[stub] getpid", "ELF extended section-name index locates PLT names");
    bytes = valid; sections[2].sh_name = sizeof(sectionNames); putSections();
    check(!nameProfileElfStub(parseProfileElf(bytes, 0x1000), 0x1207, "app", 0x1000),
        "ELF out-of-range section-name index is ignored safely");

    // A mixed relocation order cannot establish PLT slot order. Missing names
    // also require a whole-section fallback, including the first .plt.sec slot.
    const auto wholeSectionFallback = [&] {
        const auto image = parseProfileElf(bytes, 0x1000);
        for (const auto& plt : image.plt) {
            if (!plt.targets.empty()) return false;
            const auto first = nameProfileElfStub(image, plt.start + plt.headerSize + 1, "app", 0x1000);
            const auto last = nameProfileElfStub(image, plt.end - 1, "app", 0x1000);
            if (!first || !last || first->address != plt.start || last->address != plt.start ||
                first->name != last->name || first->name == "[stub] getpid") return false;
        }
        return !image.plt.empty() && image.pltNames.empty();
    };
    bytes = valid;
#if defined(__x86_64__)
    secondRelocation.r_info = ELF64_R_INFO(0, R_X86_64_IRELATIVE);
#else
    secondRelocation.r_info = ELF64_R_INFO(0, R_AARCH64_IRELATIVE);
#endif
    put(relocationsOffset + sizeof(secondRelocation), secondRelocation);
    check(wholeSectionFallback(), "ELF mixed JUMP_SLOT and IRELATIVE order uses only section rows without shifted names");
    bytes = valid; imported.st_name = 0; put(symbolsOffset + 3 * sizeof(imported), imported);
    check(wholeSectionFallback(), "ELF empty target name makes every slot fall back with no named row sharing the section key");

    bytes = valid;
    std::memcpy(sections.data(), valid.data() + sectionOffset, sizeof(sections));
    constexpr size_t repeatedCount = 2048;
    const std::string longTarget(16384, 'x');
    sections[2].sh_size = pltHeader + repeatedCount * 16;
    sections[3].sh_size = repeatedCount * 16;
    sections[5].sh_size = repeatedCount * sizeof(Elf64_Rela);
    sections[7].sh_offset = relocationsOffset + sections[5].sh_size;
    sections[7].sh_size = longTarget.size() + 2;
    bytes.resize(sections[7].sh_offset + sections[7].sh_size);
    putSections();
    bytes[sections[7].sh_offset] = 0;
    std::memcpy(bytes.data() + sections[7].sh_offset + 1, longTarget.c_str(), longTarget.size() + 1);
    imported.st_name = 1;
    put(symbolsOffset + sizeof(imported), imported);
    put(symbolsOffset + 2 * sizeof(imported), Elf64_Sym{});
    put(symbolsOffset + 3 * sizeof(imported), imported);
    relocation.r_info = ELF64_R_INFO(1, jumpSlot);
    for (size_t i = 0; i < repeatedCount; ++i) put(relocationsOffset + i * sizeof(relocation), relocation);
    const auto shared = parseProfileElf(bytes, 0x1000);
    check(shared.pltNames.size() == 1 && shared.pltNames.front() == longTarget &&
        shared.plt.front().targets.size() == repeatedCount &&
        std::all_of(shared.plt.front().targets.begin(), shared.plt.front().targets.end(),
            [](size_t index) { return index == 0; }),
        "ELF repeated long PLT target stores one demangled name and shared per-entry indices");
    sections[2].sh_size = pltHeader + 32; sections[3].sh_size = 32; putSections();
    const auto unusable = parseProfileElf(bytes, 0x1000);
    check(unusable.pltNames.capacity() == 0 && std::all_of(unusable.plt.begin(), unusable.plt.end(),
        [](const auto& plt) { return plt.targets.empty(); }),
        "ELF mismatched PLT layouts build no target strings");
    sections[2].sh_name = 0; sections[3].sh_name = 0; putSections();
    check(parseProfileElf(bytes, 0x1000).pltNames.capacity() == 0,
        "ELF absent usable PLT sections build no target strings");

    // Resolve and call the executable's actual imported libc entry when present.
    const auto expectedPid = getpid();
    std::ifstream file("/proc/self/exe", std::ios::binary);
    bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    Elf64_Ehdr ownHeader{};
    if (bytes.size() >= sizeof(ownHeader)) std::memcpy(&ownHeader, bytes.data(), sizeof(ownHeader));
    Dl_info dynamic{};
    check(dladdr(reinterpret_cast<void*>(&tcProfilerLinuxBusy), &dynamic), "ELF real PLT test locates executable base");
    const auto base = reinterpret_cast<uintptr_t>(dynamic.dli_fbase);
    const auto own = parseProfileElf(bytes, ownHeader.e_type == ET_DYN ? base : 0);
    bool called = false;
    const bool hasSecurePlt = std::any_of(own.plt.begin(), own.plt.end(), [](const auto& plt) {
        return plt.headerSize == 0 && !plt.targets.empty();
    });
    for (const auto& plt : own.plt) {
        // CET .plt holds lazy resolver entries; BIND_NOW can leave that resolver
        // unavailable. Calls go through .plt.sec when it exists.
        if (hasSecurePlt && plt.headerSize) continue;
        for (size_t i = 0; i < plt.targets.size(); ++i) {
            if (own.pltNames[plt.targets[i]] != "getpid") continue;
            const uintptr_t address = plt.start + plt.headerSize + i * 16;
            check(reinterpret_cast<pid_t(*)()>(address)() == expectedPid, "ELF real imported getpid call runs through its PLT entry");
            ProfileSymbols cache;
            const auto named = symbolizeProfileElf(address + 1, cache);
            check(named.name == "[stub] getpid" && named.address == address,
                "ELF real PLT hit resolves with stub prefix and entry-start address");
            called = true;
        }
    }
    if (!called) std::printf("SKIP: executable has no recognized getpid PLT entry (%zu PLT sections); synthetic coverage retained\n", own.plt.size());
}

void linuxMappingsAndStorage() {
    const std::string bytes =
        "7f100000-7f101000 r-xp 00000000 08:01 123 /tmp/a file with spaces.so\n"
        "7f102000-7f103000 rw-p 00001000 08:01 123 /tmp/a.so (deleted)\n"
        "7ffe0000-7fff0000 rw-p 00000000 00:00 0 [stack]\n"
        "7ffd0000-7ffe0000 r-xp 00000000 00:00 0 [vdso]\n"
        "1000-2000 rw-p 00000000 00:00 0\n"
        "2000-3000 ---p 00000000 00:00 0\n"
        "3000-4000 r--p 0 00:00 0 /" + std::string(20000, 'x') + "\n"
        "missing fields\n1000-\n1000-2000\n2000-1000 rw-p\n1000-1000 r\n"
        "5000-6000 r--p 0 00:00 0 /last line without newline";
    std::istringstream input(bytes);
    auto ranges = parseLinuxProfileMappings(input);
    const std::vector<ProfileCodeRange> expected{
        {0x7f100000, 0x7f101000}, {0x7f102000, 0x7f103000},
        {0x7ffe0000, 0x7fff0000}, {0x7ffd0000, 0x7ffe0000},
        {0x1000, 0x2000}, {0x3000, 0x4000}, {0x5000, 0x6000}
    };
    check(ranges.size() == expected.size() &&
        std::equal(ranges.begin(), ranges.end(), expected.begin(), expected.end(),
            [](const auto& a, const auto& b) { return a.begin == b.begin && a.end == b.end; }),
        "Linux stream maps parser handles spaces, deleted files, stack, vdso, anonymous, long and unterminated lines");
    const auto snapshot = ranges; // Same ownership boundary as a capture request.
    std::istringstream changed("9000-a000 rw-p 0 00:00 0");
    ranges = parseLinuxProfileMappings(changed);
    check(ranges.size() == 1 && ranges[0].begin == 0x9000 &&
          snapshot.size() == expected.size() && snapshot[0].begin == 0x7f100000,
        "fresh stream maps parse preserves a request-owned snapshot");
    std::istringstream empty;
    ranges = parseLinuxProfileMappings(empty);
    check(ranges.empty(), "empty maps stream clears ranges");

    ProfileSymbols symbols;
    const auto exact = [&] {
        check(profileSymbolStorageBytes(symbols) == recountProfileSymbolStorageBytes(symbols),
              "incremental Linux symbol bytes equal an independent full traversal");
    };
    exact();
    for (uintptr_t i = 1; i <= 80; ++i) {
        symbols.function(i, false, [=](uintptr_t pc) {
            return ProfileFunction{std::string(i % 2 ? 90 : 4, 'n'), {}, std::string(100, 'm'), pc};
        });
        exact(); // Includes vector growth, SSO, entry strings and map rehashes.
    }
    symbols.type(&typeid(int), [](const char*) { return std::string(200, 't'); }); exact();
    symbols.type(&typeid(double), [](const char*) { return std::string("short"); }); exact();
    symbols.type(&typeid(int), [](const char*) { return std::string("unused"); }); exact();
    symbols.function(1, false, [](uintptr_t pc) { return ProfileFunction{"unused", {}, "app", pc}; }); exact();
    const auto image = [] {
        ProfileElfImage result;
        result.symbols.reserve(20);
        result.symbols.push_back({1, 2, std::string(150, 's')});
        result.symbols.push_back({2, 3, "short"});
        result.starts = {1, 2, 3};
        result.pltNames = {std::string(90, 'p'), "short"};
        result.plt.push_back({10, 100, 16, {0, 1, 0}});
        return result;
    };
    symbols.addElfImage(1, image()); exact();
    symbols.addElfImage(2, image()); exact();
    symbols.addElfImage(1, image()); exact(); // An existing image is retained.
    profileImagesChanged();
    check(symbols.refreshImages() && symbols.elfImages.empty(), "image refresh removes cached ELF storage");
    exact();
    check(!symbols.refreshImages(), "unchanged image epoch retains caches"); exact();
    symbols.addElfImage(1, image()); exact();
    symbols.function(1, false, [](uintptr_t pc) { return ProfileFunction{"replacement", {}, "app", pc}; }); exact();
    symbols.type(&typeid(int), [](const char*) { return std::string(250, 'r'); }); exact();
    profileImagesChanged(); symbols.refreshImages(); exact();
    symbols = {}; exact(); // Same reset operation as the shared profile store.
    symbols.addElfImage(3, image()); exact();
    symbols.function(1, false, [](uintptr_t pc) { return ProfileFunction{std::string(90, 'n'), {}, "app", pc}; }); exact();
}

void elfSymbols() {
    // Header + null/text/symtab/strtab sections + three symbols + strings.
    constexpr size_t sectionOffset = sizeof(Elf64_Ehdr);
    constexpr size_t symbolOffset = sectionOffset + 4 * sizeof(Elf64_Shdr);
    constexpr size_t stringOffset = symbolOffset + 3 * sizeof(Elf64_Sym);
    const char strings[] = "\0_ZL5sizedv\0_ZL7unsizedv";
    std::vector<uint8_t> bytes(stringOffset + sizeof(strings));
    auto put = [&](size_t offset, const auto& value) { std::memcpy(bytes.data() + offset, &value, sizeof(value)); };
    Elf64_Ehdr header{};
    std::memcpy(header.e_ident, ELFMAG, SELFMAG);
    header.e_ident[EI_CLASS] = ELFCLASS64;
    header.e_ident[EI_DATA] = std::endian::native == std::endian::little ? ELFDATA2LSB : ELFDATA2MSB;
    header.e_ident[EI_VERSION] = EV_CURRENT;
    header.e_version = EV_CURRENT;
#if defined(__x86_64__)
    header.e_machine = EM_X86_64;
#else
    header.e_machine = EM_AARCH64;
#endif
    header.e_type = ET_DYN; header.e_ehsize = sizeof(header);
    header.e_shoff = sectionOffset; header.e_shentsize = sizeof(Elf64_Shdr); header.e_shnum = 4;
    put(0, header);
    Elf64_Shdr text{};
    text.sh_type = SHT_PROGBITS; text.sh_flags = SHF_ALLOC | SHF_EXECINSTR;
    text.sh_addr = 0x100; text.sh_size = 0x40; // File bytes are immaterial to this parser test.
    put(sectionOffset + sizeof(text), text);
    Elf64_Shdr symbols{};
    symbols.sh_type = SHT_SYMTAB; symbols.sh_offset = symbolOffset;
    symbols.sh_size = 3 * sizeof(Elf64_Sym); symbols.sh_entsize = sizeof(Elf64_Sym); symbols.sh_link = 3;
    put(sectionOffset + 2 * sizeof(symbols), symbols);
    Elf64_Shdr strtab{};
    strtab.sh_type = SHT_STRTAB; strtab.sh_offset = stringOffset; strtab.sh_size = sizeof(strings);
    put(sectionOffset + 3 * sizeof(strtab), strtab);
    Elf64_Sym sized{}, unsized{};
    sized.st_name = 1; sized.st_info = ELF64_ST_INFO(STB_LOCAL, STT_FUNC);
    sized.st_shndx = 1; sized.st_value = 0x100; sized.st_size = 0x10;
    unsized = sized; unsized.st_name = 12; unsized.st_value = 0x120; unsized.st_size = 0;
    put(symbolOffset + sizeof(sized), sized); put(symbolOffset + 2 * sizeof(sized), unsized);
    std::memcpy(bytes.data() + stringOffset, strings, sizeof(strings));
    const auto valid = bytes;
    const auto image = parseProfileElf(bytes, 0x1000);
    const auto* a = findProfileElfSymbol(image, 0x110f);
    const auto* b = findProfileElfSymbol(image, 0x113f);
    check(a && a->start == 0x1100 && a->name == "sized()", "ELF local sized symbol supplies the name and biased start together");
    check(b && b->start == 0x1120 && b->name == "unsized()", "ELF size-zero symbol extends to its executable section end");
    check(!findProfileElfSymbol(image, 0x1110) && !findProfileElfSymbol(image, 0x111f) &&
          !findProfileElfSymbol(image, 0x1140), "ELF sized-symbol gaps and section-end addresses have no match");
    auto rejected = [&] {
        const auto parsed = parseProfileElf(bytes, 0x1000);
        const auto* match = findProfileElfSymbol(parsed, 0x1101);
        const auto fallback = match ? ProfileFunction{match->name, {}, "app", match->start, 0, 0} :
            nameProfileFunction(0x1101, "app", 0x1000, "dynamic", 0x1100, false);
        return parsed.symbols.empty() && fallback.name == "dynamic" && fallback.address == 0x1100;
    };
    bytes.resize(sizeof(header) - 1); check(rejected(), "ELF truncated header falls back safely");
    bytes = valid; header.e_shoff = bytes.size() + 1; put(0, header);
    check(rejected(), "ELF section offset past EOF falls back safely");
    bytes = valid; sized.st_name = sizeof(strings); put(symbolOffset + sizeof(sized), sized);
    check(rejected(), "ELF string index past table falls back safely");
    bytes = valid; bytes.back() = 'x'; check(rejected(), "ELF unterminated symbol string falls back safely");
    bytes = valid; bytes[EI_CLASS] = ELFCLASS32; check(rejected(), "ELF wrong class falls back safely");
    bytes = valid; header.e_shoff = sectionOffset; header.e_machine = EM_NONE; put(0, header);
    check(rejected(), "ELF wrong machine falls back safely");
    bytes = valid; bytes[EI_DATA] = ELFDATANONE; check(rejected(), "ELF wrong byte order falls back safely");
    bytes = valid; symbols.sh_entsize = sizeof(Elf64_Sym) - 1; put(sectionOffset + 2 * sizeof(symbols), symbols);
    check(rejected(), "ELF invalid symbol entry size falls back safely");
    bytes = valid; symbols.sh_entsize = sizeof(Elf64_Sym); symbols.sh_link = 4; put(sectionOffset + 2 * sizeof(symbols), symbols);
    check(rejected(), "ELF invalid linked string section falls back safely");
    bytes = valid; text.sh_flags = SHF_ALLOC; put(sectionOffset + sizeof(text), text);
    check(rejected(), "ELF functions outside executable sections are excluded");
    bytes = valid; symbols.sh_link = 3; symbols.sh_type = SHT_DYNSYM; put(sectionOffset + 2 * sizeof(symbols), symbols);
    check(parseProfileElf(bytes, 0).symbols.size() == 2, "ELF dynsym uses the same validated symbol path without a PIE bias");
    check(parseProfileElf(valid, UINTPTR_MAX - 0x100).symbols.empty(), "ELF runtime address overflow is rejected");

    // Many aliases share one long string in the input. The retained index must
    // own just the selected name, rather than one name allocation per alias.
    bytes = valid;
    std::memcpy(&symbols, valid.data() + sectionOffset + 2 * sizeof(symbols), sizeof(symbols));
    std::memcpy(&strtab, valid.data() + sectionOffset + 3 * sizeof(strtab), sizeof(strtab));
    std::memcpy(&sized, valid.data() + symbolOffset + sizeof(sized), sizeof(sized));
    const std::string longName(16384, 'x');
    symbols.sh_size = 4096 * sizeof(Elf64_Sym);
    strtab.sh_offset = symbolOffset + symbols.sh_size;
    strtab.sh_size = longName.size() + 2;
    bytes.resize(strtab.sh_offset + strtab.sh_size);
    put(sectionOffset + 2 * sizeof(symbols), symbols);
    put(sectionOffset + 3 * sizeof(strtab), strtab);
    for (size_t i = 0; i < 4096; ++i) put(symbolOffset + i * sizeof(sized), sized);
    bytes[strtab.sh_offset] = 0;
    std::memcpy(bytes.data() + strtab.sh_offset + 1, longName.c_str(), longName.size() + 1);
    const auto aliases = parseProfileElf(bytes, 0x1000);
    size_t storedNameBytes = 0;
    for (const auto& symbol : aliases.symbols) storedNameBytes += symbol.name.size() + 1;
    check(aliases.symbols.size() == 1 && aliases.symbols[0].name == longName &&
          storedNameBytes == longName.size() + 1, "ELF aliases of one long name store exactly one name's bytes");

    ProfileSymbols cache;
    const auto pc = reinterpret_cast<uintptr_t>(&tcProfilerLinuxBusy);
    Dl_info dynamic{};
    check(dladdr(reinterpret_cast<void*>(pc), &dynamic) && !dynamic.dli_sname,
        "static busy fixture has no dladdr dynamic name or export requirement");
    const auto resolved = symbolizeProfileElf(pc, cache);
    check(resolved.address == pc && resolved.name == "tcProfilerLinuxBusy(unsigned long)",
        "running PIE ELF lookup resolves the exact static fixture start and name");
    const auto imageCount = cache.elfImages.size();
    symbolizeProfileElf(pc + 1, cache);
    check(imageCount == 1 && cache.elfImages.size() == imageCount, "different PCs reuse one parsed ELF image");
}

void elfReloadSymbols() {
    ProfileSymbols cache;
    cache.refreshImages();
    const auto resolve = [&](uintptr_t pc) { return symbolizeProfileElf(pc, cache); };
    const auto open = [](const char* path) { return dlopen(path, RTLD_NOW | RTLD_LOCAL); };
    const auto address = [](void* handle) -> uintptr_t {
        const auto get = handle ? reinterpret_cast<void*(*)()>(dlsym(handle, "profilerReloadAddress")) : nullptr;
        return get ? reinterpret_cast<uintptr_t>(get()) : 0;
    };
    void* first = open(TC_PROFILING_RELOAD_0);
    profileImagesChanged(); // Same hook as the host after successful load.
    cache.refreshImages();
    const auto pc0 = address(first);
    check(pc0 != 0, "reload generation zero loads");
    if (!pc0) { if (first) hot_reload::GuestLibrary::closeLibrary(first); return; }
    const auto index0 = cache.function(pc0, false, resolve);
    check(cache.functions[index0].name == "profilerGenerationZero(int)", "reload resolves generation zero local symbol");
    cache.type(&typeid(HeadlessIdleApp), demangleTypeName);
    hot_reload::GuestLibrary::closeLibrary(first); // Also exercises the production unload hook.
    void* second = open(TC_PROFILING_RELOAD_1);
    const auto pc1 = address(second);
    check(pc1 != 0, "reload generation one loads");
    if (pc0 == pc1) {
        check(cache.function(pc1, false, resolve) == index0,
            "same-PC reload reproduces stale address cache before epoch refresh");
    } else std::printf("SKIP: loader did not reuse guest PC; deterministic reused-PC coverage follows\n");
    profileImagesChanged();
    check(cache.refreshImages() && cache.lookups.empty() && cache.elfImages.empty() && cache.typeLookups.empty(),
        "epoch refresh clears address, RTTI and ELF caches on resolver side");
    if (pc1) {
        const auto index1 = cache.function(pc1, false, resolve);
        check(!cache.elfImages.empty() && cache.functions[index1].name == "profilerGenerationOne(int)",
            "next resolution re-reads generation one ELF local symbol");
        check(cache.functions[index0].name == "profilerGenerationZero(int)", "old resolved rows retain generation zero name");
    }
    if (second) hot_reload::GuestLibrary::closeLibrary(second);

    // Exercise unchanged hosts and each way a reused guest start can differ.
    for (int variant = 0; variant < 3; ++variant) {
        ProfileSymbols rows;
        rows.refreshImages();
        const auto root = rows.function(200, false, [](uintptr_t) { return ProfileFunction{"hostRoot", {}, "app", 200}; });
        const auto before = rows.function(100, false, [](uintptr_t) { return ProfileFunction{"busy", {}, "app", 100}; });
        profileImagesChanged();
        rows.refreshImages();
        const auto after = rows.function(100, false, [&](uintptr_t) {
            return ProfileFunction{variant == 1 ? "renamed" : "busy", {}, variant == 2 ? "guest-2" : "app", 100};
        });
        const auto rootAfter = rows.function(200, false, [](uintptr_t) { return ProfileFunction{"hostRoot", {}, "app", 200}; });
        std::deque<SyntheticSample> samples;
        for (int i = 0; i < 5; ++i) {
            SyntheticSample sample; sample.time = 1;
            sample.frames = i < 2 ? std::vector<size_t>{before, root} : std::vector<size_t>{after, rootAfter};
            samples.push_back(std::move(sample));
        }
        SyntheticStore stored(samples);
        const auto captured = countProfileSamples(stored.samples, rows, 0, 2);
        const auto result = aggregateProfile(captured);
        const auto paths = profileCallTree(captured, 1);
        if (variant == 0) {
            check(result.functions.size() == 2 && result.functions[0].self == 5 && result.functions[0].total == 5,
                "unchanged host function merges pre/post reload counts into one row");
            check(result.edges.size() == 1 && result.edges[0].samples == 5 && paths.size() == 1 &&
                paths[0]["samples"] == 5 && paths[0]["children"].size() == 1 && paths[0]["children"][0]["self"] == 5,
                "unchanged host edge and tree node merge pre/post reload counts");
        } else {
            check(result.functions.size() == 3 && result.functions[0].self == 3 && result.functions[1].self == 2 &&
                result.edges.size() == 2 && result.edges[0].samples == 3 && result.edges[1].samples == 2 &&
                paths.size() == 1 && paths[0]["children"].size() == 2,
                variant == 1 ? "same address with different name keeps rows, edges and tree nodes separate" :
                    "same address with different module keeps rows, edges and tree nodes separate");
        }
    }

    // Deterministic same-address rows also cover loaders that choose a new base.
    ProfileSymbols same;
    same.refreshImages();
    const auto oldIndex = same.function(100, false, [](uintptr_t) { return ProfileFunction{"oldGuest", {}, "guest", 100, 0, 0}; });
    SyntheticStore store({});
    ProfileCapturedSample oldSample; oldSample.time = 1; oldSample.frames = {oldIndex};
    storeProfileSample(store.samples, store.stacks, std::move(oldSample));
    profileImagesChanged();
    check(same.refreshImages(), "inactive profiler accepts reload notification");
    const auto newIndex = same.function(100, false, [](uintptr_t) { return ProfileFunction{"newGuest", {}, "guest", 100, 0, 0}; });
    ProfileCapturedSample newSample; newSample.time = 2; newSample.frames = {newIndex};
    storeProfileSample(store.samples, store.stacks, std::move(newSample));
    const auto snapshot = countProfileSamples(store.samples, same, 0, 3);
    const auto profile = aggregateProfile(snapshot);
    check(oldIndex != newIndex && snapshot.functions.size() == 2 && profile.functions.size() == 2 &&
        profile.functions[0].name == "newGuest" && profile.functions[1].name == "oldGuest",
        "stored samples and aggregation preserve both names at a reused function address");
    const auto tree = profileCallTree(snapshot, 1).dump();
    check(tree.find("oldGuest") != std::string::npos && tree.find("newGuest") != std::string::npos,
        "call tree preserves both reload generations at the same address");
}

void elfGuests() {
    auto directory = (std::filesystem::temp_directory_path() / "tc-profiler-elf-XXXXXX").string();
    if (!mkdtemp(directory.data())) { check(false, "create ELF guest temp directory"); return; }
    const auto first = std::filesystem::path(directory) / "guest-1.so";
    const auto second = std::filesystem::path(directory) / "guest-2.so";
    std::filesystem::copy_file(TC_PROFILING_ELF_GUEST, first);
    std::filesystem::copy_file(TC_PROFILING_ELF_GUEST, second);
    const auto fixtureSize = std::filesystem::file_size(second);
    std::filesystem::resize_file(second, fixtureSize + 8 * 1024 * 1024); // Unrelated sparse tail.
    void* one = dlopen(first.c_str(), RTLD_NOW | RTLD_LOCAL);
    void* two = dlopen(second.c_str(), RTLD_NOW | RTLD_LOCAL);
    auto address = [](void* handle) -> uintptr_t {
        if (!handle) return 0;
        const auto get = reinterpret_cast<void*(*)()>(dlsym(handle, "tcProfilerElfGuestAddress"));
        return get ? reinterpret_cast<uintptr_t>(get()) : 0;
    };
    const auto pc1 = address(one), pc2 = address(two);
    check(pc1 && pc2 && pc1 != pc2, "two retained guest generations have distinct load addresses");
    if (pc1 && pc2) {
        ProfileSymbols cache;
        const auto a = symbolizeProfileElf(pc1, cache), b = symbolizeProfileElf(pc2, cache);
        check(a.name == "tcProfilerElfGuest(int)" && b.name == a.name && a.address != b.address && cache.elfImages.size() == 2,
            "guest generations cache separate ELF names and biased starts");
        bool namingReadsOnly = cache.elfImages.size() == 2;
        size_t expectedReadBytes = 0;
        for (const auto& [base, image] : cache.elfImages) {
            if (!expectedReadBytes) expectedReadBytes = image.bytesRead;
            namingReadsOnly &= image.bytesRead == expectedReadBytes && image.bytesRead > 0 && image.bytesRead < fixtureSize;
        }
        check(namingReadsOnly && b.name == "tcProfilerElfGuest(int)",
            "ELF sparse trailing region resolves names with exactly the unpadded fixture's read bytes");
        // Same code/layout at the old path, but a different inode: reject it.
        const auto replacement = std::filesystem::path(directory) / "replacement.so";
        std::filesystem::copy_file(TC_PROFILING_ELF_GUEST, replacement);
        std::filesystem::rename(replacement, first);
        ProfileSymbols fresh;
        const auto mismatched = symbolizeProfileElf(pc1, fresh);
        check(mismatched.name != a.name && fresh.elfImages.size() == 1 && fresh.elfImages.begin()->second.symbols.empty(),
            "replaced guest file is rejected even with identical executable bytes");
        check(symbolizeProfileElf(pc1 + 1, fresh).name != a.name && fresh.elfImages.size() == 1,
            "rejected guest image is cached across different PCs");
        std::filesystem::remove(first);
        std::filesystem::remove(second);
        check(symbolizeProfileElf(pc1, cache).name == a.name && symbolizeProfileElf(pc2, cache).name == b.name,
            "parsed retained guests keep their names after unlink");
        ProfileSymbols missing;
        check(symbolizeProfileElf(pc2, missing).name != b.name && missing.elfImages.begin()->second.symbols.empty(),
            "first lookup after guest unlink falls back safely");
    }
    if (two) dlclose(two);
    if (one) dlclose(one);
    std::filesystem::remove_all(directory);
}

std::atomic<bool> elfReadOnSampler{false}, elfReadStoreAvailable{false};
void observeColdElfRead() {
    elfReadOnSampler.store(syscall(SYS_gettid) != getpid());
    // A regression holding the store mutex deadlocks this rendezvous and fails
    // the test process timeout; there is no sleep or elapsed-time assertion.
    std::thread reader([] {
        (void)getProfile();
        elfReadStoreAvailable.store(true);
    });
    reader.join();
}

volatile sig_atomic_t straySignals = 0;
void strayProfileSignal(int) { straySignals = 1; }
void linuxCapture() {
    const int signal = SIGRTMIN + 4;
    struct sigaction original{}, occupied{}, restored{};
    check(sigaction(signal, nullptr, &original) == 0, "reserved signal disposition is readable");
    occupied.sa_handler = strayProfileSignal;
    sigemptyset(&occupied.sa_mask);
    check(sigaction(signal, &occupied, nullptr) == 0, "install occupied signal fixture");
    check(!startProfiling(), "occupied signal fails closed");
    sigaction(signal, nullptr, &restored);
    check(restored.sa_handler == strayProfileSignal, "failed start preserves application handler");
    sigaction(signal, &original, nullptr);
    sigset_t reserved, originalMask;
    sigemptyset(&reserved); sigaddset(&reserved, signal);
    pthread_sigmask(SIG_BLOCK, &reserved, &originalMask);
    check(!startProfiling(), "blocked signal fails closed");
    pthread_sigmask(SIG_SETMASK, &originalMask, nullptr);
    bool offMain = true;
    std::thread wrongThread([&] { offMain = startProfiling(); });
    wrongThread.join();
    check(!offMain, "Linux start requires main thread");
    profileElfBeforeReadForTest.store(observeColdElfRead);
    const bool started = startProfiling(500, 10);
    check(started && isProfiling(), "Linux real capture starts");
    if (!started) { profileElfBeforeReadForTest.store(nullptr); return; }
    sigaction(signal, nullptr, &restored);
    check((restored.sa_flags & (SA_SIGINFO | SA_RESTART)) == (SA_SIGINFO | SA_RESTART),
        "Linux handler installs SA_SIGINFO and SA_RESTART");
    bool found = false, errnoPreserved = true;
    uint64_t work = 1;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    {
        ProfileScope scope(123, &typeid(DispatchChild), ProfilePhase::Update);
        while (!found && std::chrono::steady_clock::now() < deadline) {
            errno = EDOM;
            work = tcProfilerLinuxBusy(work);
            errnoPreserved &= errno == EDOM;
            const auto profile = getProfile();
            for (const auto& fn : profile.functions)
                if (fn.name == "tcProfilerLinuxBusy(unsigned long)" && fn.self > 0) found = true;
        }
    }
    (void)work;
    check(errnoPreserved, "capture preserves main-thread errno");
    const auto profile = getProfile();
    check(found && profile.samples > 0 && !profile.functions.empty(),
        "static busy main-thread function has a demangled ELF name and real self samples");
    checkSampledScope(!profile.nodes.empty() && profile.nodes[0].id == 123 &&
        profile.nodes[0].byPhase[static_cast<size_t>(ProfilePhase::Update)] > 0,
        "Linux capture copies scope ID, RTTI and phase");
    check(!profile.threads.empty() && !profile.threads[0].entry.empty() && profile.threads[0].entry != "_start" &&
        profile.threads[0].entry != "__libc_start_main" && profile.threads[0].entry != "__libc_start_call_main",
        "real busy-main capture chooses a known application entry rather than CRT startup");
    check(getProfileStats().suspends > 0, "Linux capture updates shared diagnostics");
    elfReadOnSampler.store(false); elfReadStoreAvailable.store(false);
    profileElfBeforeReadForTest.store(observeColdElfRead);
    profileImagesChanged();
    uint64_t beforeReload = 0;
    for (const auto& fn : profile.functions)
        if (fn.name == "tcProfilerLinuxBusy(unsigned long)") beforeReload = fn.self;
    bool retainedAcrossEpoch = false;
    const auto reloadDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!retainedAcrossEpoch && std::chrono::steady_clock::now() < reloadDeadline) {
        tcProfilerLinuxBusy(7);
        size_t busyRows = 0;
        uint64_t busySamples = 0;
        for (const auto& fn : getProfile().functions)
            if (fn.name == "tcProfilerLinuxBusy(unsigned long)" && fn.self) { ++busyRows; busySamples += fn.self; }
        retainedAcrossEpoch = busyRows == 1 && busySamples > beforeReload && elfReadOnSampler.load();
    }
    check(retainedAcrossEpoch && elfReadOnSampler.load() && elfReadStoreAvailable.load(),
        "running sampler refreshes outside store lock and merges unchanged host samples across reload");
    stopProfiling();
    profileElfBeforeReadForTest.store(nullptr);
    check(elfReadOnSampler.load() && elfReadStoreAvailable.load(),
        "cold ELF parse runs on the sampler while another thread can read the profile store");
    sigaction(signal, nullptr, &restored);
    check((restored.sa_flags & (SA_SIGINFO | SA_RESTART)) == (SA_SIGINFO | SA_RESTART),
        "stop retains the host-owned signal handler");
    syscall(SYS_tgkill, getpid(), getpid(), signal);
    check(!isProfiling(), "late signal after stop is inert");
    check(startProfiling(500, 10), "Linux start/stop/start succeeds");

    // A helper waits for captures while main is blocked in the actual syscall;
    // no assertion depends on elapsed time. It always writes to release main.
    for (bool usePoll : {false, true}) {
        int pipeFds[2];
        if (pipe(pipeFds) != 0) { check(false, "create EINTR smoke pipe"); break; }
        std::atomic<bool> entering{false}, interrupted{false};
        const auto before = getProfileStats().suspends;
        bool captured = false;
        std::thread writer([&] {
            while (!entering.load(std::memory_order_acquire)) std::this_thread::yield();
            const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (std::chrono::steady_clock::now() < limit) {
                if (getProfileStats().suspends >= before + 5 && (!usePoll || interrupted.load())) { captured = true; break; }
                std::this_thread::yield();
            }
            const char byte = 'x';
            ssize_t written;
            do written = write(pipeFds[1], &byte, 1); while (written < 0 && errno == EINTR);
            close(pipeFds[1]);
        });
        entering.store(true, std::memory_order_release);
        int pollResult = 1;
        unsigned interruptions = 0;
        if (usePoll) {
            pollfd fds[]{{pipeFds[0], POLLIN, 0}};
            do {
                pollResult = poll(fds, 1, 10000);
                if (pollResult < 0 && errno == EINTR) { ++interruptions; interrupted.store(true); }
            } while (pollResult < 0 && errno == EINTR);
        }
        char byte = 0;
        const auto bytes = read(pipeFds[0], &byte, 1); // Deliberately no retry: SA_RESTART.
        writer.join();
        close(pipeFds[0]);
        check(captured && bytes == 1 && byte == 'x' && pollResult == 1,
            usePoll ? "poll retry loop completes during profiling" : "pipe read restarts during profiling");
        if (usePoll) check(interruptions > 0, "poll smoke exercises an actual EINTR retry");
    }
    // Mask after start: a single outstanding request must time out, count drops,
    // and be drained safely by stop rather than delivered under SIG_DFL.
    pthread_sigmask(SIG_BLOCK, &reserved, nullptr);
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (getProfile().dropped < 2 && std::chrono::steady_clock::now() < limit) std::this_thread::yield();
    check(getProfile().dropped >= 2, "masked capture times out and counts missed intervals");
    stopProfiling();
    sigset_t pending;
    sigpending(&pending);
    check(sigismember(&pending, signal), "stop retains a masked pending request under the lifetime handler");
    pthread_sigmask(SIG_SETMASK, &originalMask, nullptr);
    check(startProfiling(500, 10), "restart after an outstanding request succeeds");
    stopProfiling();
}

static __attribute__((noinline)) uint64_t tcProfilerLinuxWorker(uint64_t value) {
    for (unsigned i = 0; i < 10000; ++i) {
        value = value * 1664525 + 1013904223;
        asm volatile("" : "+r"(value));
    }
    return value;
}
void linuxOtherThreads() {
    std::atomic<bool> done{false}, unblock{false}, blockedReady{false};
    std::atomic<pid_t> spinTid{0};
    std::thread spin([&] {
        setCurrentThreadName("prof-spin");
        spinTid.store(static_cast<pid_t>(syscall(SYS_gettid)));
        uint64_t work = 1;
        while (!done.load()) {
            errno = EDOM;
            work = tcProfilerLinuxWorker(work);
            if (errno != EDOM) std::abort();
        }
    });
    std::mutex sleepMutex;
    std::condition_variable sleepWake;
    std::thread sleeper([&] {
        setCurrentThreadName("prof-sleep");
        std::unique_lock lock(sleepMutex);
        sleepWake.wait(lock, [&] { return done.load(); });
    });
    std::thread blocked([&] {
        setCurrentThreadName("prof-blocked");
        sigset_t mask; sigemptyset(&mask); sigaddset(&mask, SIGRTMIN + 4);
        pthread_sigmask(SIG_BLOCK, &mask, nullptr);
        blockedReady.store(true);
        uint64_t work = 1;
        while (!done.load()) {
            work = tcProfilerLinuxWorker(work);
            if (unblock.exchange(false)) pthread_sigmask(SIG_UNBLOCK, &mask, nullptr);
        }
    });
    while (!blockedReady.load() || !spinTid.load()) std::this_thread::yield();
    const int directory = open(("/proc/self/task/" + std::to_string(spinTid.load())).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    const int staleStat = openat(directory, "stat", O_RDONLY | O_CLOEXEC);
    check(directory >= 0 && staleStat >= 0, "pin a real worker incarnation for exit validation");
    check(startProfiling(1000, 30), "Linux all-thread run starts");
    const auto burn = [](int milliseconds) {
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(milliseconds);
        ProfileScope scope(987, &typeid(DispatchChild), ProfilePhase::Update);
        while (std::chrono::steady_clock::now() < end) tcProfilerLinuxBusy(7);
    };
    burn(500);
    auto initial = getProfile();
    const auto idFor = [](const Profile& profile, const char* name) {
        for (const auto& t : profile.threads) if (t.name == name) return t.id;
        return uint64_t{0};
    };
    const auto spinId = idFor(initial, "prof-spin"), sleepId = idFor(initial, "prof-sleep"), blockedId = idFor(initial, "prof-blocked");
    check(spinId && sleepId && blockedId, "discovery includes named busy, sleeping and signal-blocked workers");
    if (spinId && sleepId && blockedId) {
        const auto busy = getProfile(0, spinId), sleep = getProfile(0, sleepId), blockedProfile = getProfile(0, blockedId);
        bool ownFunction = false;
        for (const auto& f : busy.functions) if (f.name.find("tcProfilerLinuxWorker") != std::string::npos && f.self) ownFunction = true;
        check(busy.samples > 10 && ownFunction, "spinning worker has samples in its own function");
        check(sleep.samples <= 2, "sleeping worker has approximately zero running samples");
        check(blockedProfile.samples == 0 && blockedProfile.dropped > 0, "blocked worker produces drops without hanging or unmasking");
        check(busy.unattributed == busy.samples && busy.nodes.empty() && busy.classes.empty() && busy.edges.empty(),
            "worker never inherits main scope, phase or edges");
        std::printf("LINUX_THREADS busy=%llu sleep=%llu blocked_drops=%llu\n",
            static_cast<unsigned long long>(busy.samples), static_cast<unsigned long long>(sleep.samples),
            static_cast<unsigned long long>(blockedProfile.dropped));
    }
    // Repeated create/exit uses the same name, never the name as an identity.
    for (int wave = 0; wave < 6; ++wave) {
        std::atomic<bool> exit{false};
        std::thread churn([&] { setCurrentThreadName("prof-churn"); while (!exit.load()) tcProfilerLinuxWorker(3); });
        burn(160);
        exit.store(true); churn.join();
        burn(20);
    }
    const auto churnProfile = getProfile();
    std::set<uint64_t> churnIds;
    for (const auto& t : churnProfile.threads) if (t.name == "prof-churn") churnIds.insert(t.id);
    check(churnIds.size() == 6, "each discovered churn incarnation gets a distinct retained ID");
    // Same native ID/new incarnation is exercised deterministically, without
    // changing kernel pid_max or requiring millions of thread creations.
    const auto reusedA = registerProfileThread(spinTid.load(), 900001, "reuse-fixture");
    const auto reusedB = registerProfileThread(spinTid.load(), 900002, "reuse-fixture");
    check(reusedA != reusedB, "same native tid with new incarnation gets a new profiler ID");
    for (int iteration = 0; iteration < 10; ++iteration) {
        stopProfiling();
        check(startProfiling(1000, 30), "restart with pending worker signal succeeds");
        burn(30);
    }
    burn(150);
    const auto pendingId = idFor(getProfile(), "prof-blocked");
    check(pendingId && getProfile(0, pendingId).dropped > 0, "pending worker stays dropped across sessions");
    unblock.store(true);
    burn(300);
    check(pendingId && getProfile(0, pendingId).samples > 0, "late canceled delivery is consumed and subsequent requests capture the worker");
    { std::lock_guard lock(sleepMutex); done.store(true); }
    sleepWake.notify_all();
    spin.join(); sleeper.join(); blocked.join();
    // pthread_join returns at CLONE_CHILD_CLEARTID; /proc/self/task/<tid> can stay
    // until the kernel reaps the task, so wait for the reopen to fail.
    int reopened = -1;
    const auto reapDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    while (true) {
        reopened = openat(directory, "stat", O_RDONLY | O_CLOEXEC);
        if (reopened < 0 && errno != EINTR) break;
        if (reopened >= 0) close(reopened);
        if (std::chrono::steady_clock::now() >= reapDeadline) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    check(reopened < 0 && (errno == ENOENT || errno == ESRCH), "task-relative reopen rejects the exited incarnation");
    char stale[4096]{};
    const auto staleBytes = pread(staleStat, stale, sizeof(stale) - 1, 0);
    const char* end = staleBytes > 0 ? std::strrchr(stale, ')') : nullptr;
    std::printf("LINUX_EXIT stale_stat_bytes=%lld state=%c retained_dir_reopen=%d\n",
        static_cast<long long>(staleBytes), end ? end[2] : '?', reopened);
    close(staleStat); close(directory);
    burn(150);
    stopProfiling();
    const auto frozen = getProfile();
    check(idFor(frozen, "prof-spin") != 0 && idFor(frozen, "prof-blocked") != 0, "exited worker rows remain selectable");
    const auto explicitMain = getProfile(0, frozen.threads.front().id);
    check(explicitMain.samples == frozen.samples && explicitMain.dropped == frozen.dropped, "implicit and explicit main reads match");
    check(std::none_of(frozen.threads.begin(), frozen.threads.end(), [](const auto& t) { return t.name == "tc-profiler"; }), "Linux sampler is excluded");
}

void linuxCaptureRetirement() {
    const auto fdCount = [] {
        DIR* directory = opendir("/proc/self/fd");
        if (!directory) return -1;
        int count = 0;
        while (const auto* entry = readdir(directory))
            if (entry->d_name[0] != '.') ++count;
        closedir(directory);
        return count;
    };
    const auto waitUntil = [](const auto& predicate) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!predicate()) {
            if (std::chrono::steady_clock::now() >= deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return true;
    };
    const int before = fdCount();
    check(before >= 0, "count descriptors before continuous-session churn");
    std::atomic<bool> done{false}, ready{false}, unblock{false}, pending{false};
    std::thread blocked([&] {
        setCurrentThreadName("prof-fd-pending");
        sigset_t mask; sigemptyset(&mask); sigaddset(&mask, SIGRTMIN + 4);
        pthread_sigmask(SIG_BLOCK, &mask, nullptr);
        ready.store(true);
        while (!done.load()) {
            tcProfilerLinuxWorker(5);
            sigset_t signals; sigpending(&signals);
            pending.store(sigismember(&signals, SIGRTMIN + 4) == 1);
            if (unblock.exchange(false)) pthread_sigmask(SIG_UNBLOCK, &mask, nullptr);
        }
    });
    while (!ready.load()) std::this_thread::yield();
    const bool started = startProfiling(1000, 1);
    check(started, "continuous-session descriptor churn starts with a one-second window");
    if (!started) { done.store(true); blocked.join(); return; }
    uint64_t blockedId = 0;
    check(waitUntil([&] {
        for (const auto& row : getProfile().threads)
            if (row.name == "prof-fd-pending") blockedId = row.id;
        return blockedId && pending.load() && getProfile(0, blockedId).dropped > 0;
    }), "live worker has an outstanding blocked request before retirement scans");
    // Include capture FDs for other live threads owned by the full test suite.
    // Use the minimum over two discovery intervals to exclude transient opens.
    int baseline = fdCount();
    for (int i = 0; i < 20; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        const int n = fdCount();
        if (n >= 0 && (baseline < 0 || n < baseline)) baseline = n;
    }
    check(baseline >= before + 2, "session descriptor baseline includes the live pending worker");
    std::set<uint64_t> retained;
    for (int wave = 0; wave < 10; ++wave) {
        std::atomic<bool> exit{false};
        std::vector<std::thread> workers;
        for (int i = 0; i < 4; ++i) workers.emplace_back([&] {
            setCurrentThreadName("prof-fd-churn");
            while (!exit.load()) tcProfilerLinuxWorker(3);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(230));
        check(waitUntil([&] {
            for (const auto& row : getProfile().threads)
                if (row.name == "prof-fd-churn") retained.insert(row.id);
            return retained.size() == static_cast<size_t>((wave + 1) * 4);
        }), "all four worker incarnations are discovered in each churn wave");
        exit.store(true);
        for (auto& worker : workers) worker.join();
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        // Discovery's temporary descriptors may overlap a count, so wait for a
        // count between discovery passes. The pending worker remains alive.
        check(waitUntil([&] { const int n = fdCount(); return n >= 0 && n <= baseline; }),
            "exited capture descriptors return to the live-session baseline");
        int pipeFds[2];
        const bool opened = pipe(pipeFds) == 0;
        check(opened, "unrelated pipe creation succeeds between churn waves");
        if (opened) { close(pipeFds[0]); close(pipeFds[1]); }
        check(isProfiling() && pending.load() && blockedId && getProfile(0, blockedId).dropped > 0,
            "discovery preserves the live worker's pending request throughout churn");
        std::printf("LINUX_FD_CHURN wave=%d baseline=%d fds=%d retained=%zu pending=%d\n",
            wave + 1, baseline, fdCount(), retained.size(), pending.load() ? 1 : 0);
    }
    bool selectable = retained.size() == 40;
    for (auto id : retained) {
        try { selectable &= getProfile(0, id).running; }
        catch (const std::invalid_argument&) { selectable = false; }
    }
    check(selectable, "all 40 exited rows remain selectable while profiling continues beyond the sample window");
    unblock.store(true);
    check(waitUntil([&] { return blockedId && getProfile(0, blockedId).samples > 0; }),
        "retained live request delivers and the same worker row receives fresh samples");
    done.store(true); blocked.join();
    check(waitUntil([&] { const int n = fdCount(); return n >= 0 && n <= baseline - 2; }),
        "last exited worker releases capture FDs without stopping or resetting profiling");
    check(isProfiling(), "descriptor retirement leaves the profiling session running");
    stopProfiling();
}

// Isolated process mode: register this callback before constructing ProfilerState,
// so it runs after that state's static destructor has joined/canceled the sender.
struct LinuxLateTeardown {
    std::atomic<bool> ready{false}, deliver{false};
    std::atomic<pid_t> tid{0};
    std::thread worker;
};
LinuxLateTeardown* lateTeardown = nullptr;
void deliverAfterLinuxProfilerTeardown() {
    lateTeardown->deliver.store(true);
    lateTeardown->worker.join();
    delete lateTeardown;
    std::puts("LINUX_TEARDOWN late signal delivered after ProfilerState destruction");
}
void linuxLateTeardown() {
    lateTeardown = new LinuxLateTeardown;
    std::atexit(deliverAfterLinuxProfilerTeardown);
    lateTeardown->worker = std::thread([] {
        setCurrentThreadName("prof-late-exit");
        sigset_t signal; sigemptyset(&signal); sigaddset(&signal, SIGRTMIN + 4);
        pthread_sigmask(SIG_BLOCK, &signal, nullptr);
        lateTeardown->tid.store(static_cast<pid_t>(syscall(SYS_gettid)));
        lateTeardown->ready.store(true);
        while (!lateTeardown->deliver.load()) tcProfilerLinuxWorker(5);
        pthread_sigmask(SIG_UNBLOCK, &signal, nullptr);
    });
    while (!lateTeardown->ready.load()) std::this_thread::yield();
    check(startProfiling(1000, 10), "teardown session starts");
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
    while (std::chrono::steady_clock::now() < end) tcProfilerLinuxBusy(5);
    bool dropped = false;
    for (const auto& t : getProfile().threads)
        if (t.name == "prof-late-exit") dropped = getProfile(0, t.id).dropped > 0;
    check(dropped, "teardown leaves a blocked worker request outstanding");
    std::exit(failures ? 1 : 0); // Runs ProfilerState destructor before delivery callback.
}

void linuxCpuClockPrefilter() {
    ProfileLinuxCpuClock clock;
    check(!clock.advanced(), "unbound Linux CPU clock never reads a numeric tid");
    clock.bind(static_cast<int>(syscall(SYS_gettid)));
    check(clock.observe(true, 0), "first CPU clock observation always reaches stat, including zero");
    check(!clock.observe(true, 0), "unchanged CPU clock skips stat");
    check(clock.observe(true, 1), "CPU clock advance reaches stat");
    check(clock.observe(false, 0) && clock.previous == 1, "CPU clock error reaches stat and preserves last successful value");
    check(!clock.observe(true, 1), "unchanged clock after an error still skips stat");
    clock.retire();
    check(!clock.advanced() && !clock.active && !clock.observed, "retired incarnation disables clock reads and its baseline");
    clock.bind(static_cast<int>(syscall(SYS_gettid)));
    check(clock.observe(true, 1), "a new incarnation always starts without the old clock baseline");

    cpu_set_t allowed;
    const bool affinity = sched_getaffinity(0, sizeof(allowed), &allowed) == 0;
    int cpu = -1;
    if (affinity) for (int i = 0; i < CPU_SETSIZE; ++i) if (CPU_ISSET(i, &allowed)) { cpu = i; break; }
    if (cpu < 0) { std::puts("LINUX_STARVED unavailable: affinity query failed"); return; }
    std::atomic<bool> done{false};
    std::atomic<int> ready{0};
    std::atomic<pid_t> lowTid{0};
    std::atomic<bool> feasible{true};
    std::atomic<int> normalNice{0}, lowNice{0};
    const auto spin = [&](bool low) {
        setCurrentThreadName(low ? "prof-low-nice" : "prof-normal");
        cpu_set_t set; CPU_ZERO(&set); CPU_SET(cpu, &set);
        if (sched_setaffinity(0, sizeof(set), &set) != 0 ||
            (low && setpriority(PRIO_PROCESS, 0, 19) != 0)) feasible.store(false);
        errno = 0;
        const int effectiveNice = getpriority(PRIO_PROCESS, 0);
        if (errno != 0) feasible.store(false);
        (low ? lowNice : normalNice).store(effectiveNice);
        if (low) lowTid.store(static_cast<pid_t>(syscall(SYS_gettid)));
        ready.fetch_add(1);
        while (!done.load()) tcProfilerLinuxWorker(3);
    };
    std::mutex idleMutex;
    std::condition_variable idleWake;
    std::thread idle([&] {
        setCurrentThreadName("prof-clock-idle");
        std::unique_lock lock(idleMutex);
        ready.fetch_add(1);
        idleWake.wait(lock, [&] { return done.load(); });
    });
    std::thread normal(spin, false), low(spin, true);
    while (ready.load() != 3) std::this_thread::yield();
    const bool priorityDifference = lowNice.load() > normalNice.load();
    const int directory = open(("/proc/self/task/" + std::to_string(lowTid.load())).c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    const int stat = openat(directory, "stat", O_RDONLY | O_CLOEXEC);
    check(directory >= 0 && stat >= 0, "retain starved worker task before binding its CPU clock");
    ProfileLinuxCpuClock starved;
    if (stat >= 0) starved.bind(lowTid.load());
    check(startProfiling(1000, 10), "CPU clock starvation session starts");
    size_t skippedR = 0, ran = 0;
    auto next = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i) {
        next += std::chrono::milliseconds(1);
        std::this_thread::sleep_until(next);
        const bool advanced = starved.advanced();
        const bool running = profileLinuxThreadRunning(stat);
        skippedR += !advanced && running;
        ran += advanced;
    }
    stopProfiling();
    uint64_t normalSamples = 0, lowSamples = 0;
    ProfileLinuxStatReads idleReads, lowReads;
    const auto stats = getProfileStats();
    for (const auto& t : getProfile().threads) {
        if (t.name == "prof-normal") normalSamples = t.samples;
        const auto reads = stats.linuxStatReads.find(t.id);
        if (t.name == "prof-low-nice") {
            lowSamples = t.samples;
            if (reads != stats.linuxStatReads.end()) lowReads = reads->second;
        }
        if (t.name == "prof-clock-idle" && reads != stats.linuxStatReads.end()) idleReads = reads->second;
    }
    check(idleReads.skipped > 100 && idleReads.performed > 0,
        "production CPU-clock prefilter skips idle thread stat reads");
    if (feasible.load() && priorityDifference) {
        check(skippedR > 100 && ran > 0, "runnable starved thread is skipped until it actually runs");
        check(lowReads.skipped > 100 && lowReads.performed > 0,
            "production CPU-clock prefilter skips starved runnable thread stat reads");
        check(normalSamples > 10 && lowSamples < normalSamples / 4,
            "Linux non-main samples exclude runnable CPU-wait time under starvation");
    } else if (!feasible.load()) std::puts("LINUX_STARVED unavailable: affinity/setpriority/getpriority failed; starvation assertions skipped");
    else std::printf("LINUX_STARVED unavailable: no effective priority difference (normal_nice=%d low_nice=%d); starvation assertions skipped\n",
        normalNice.load(), lowNice.load());
    { std::lock_guard lock(idleMutex); done.store(true); }
    idleWake.notify_one();
    normal.join(); low.join(); idle.join();
    // Match discovery: a retained directory must reject reopening before retire.
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    int reopened;
    do {
        reopened = openat(directory, "stat", O_RDONLY | O_CLOEXEC);
        if (reopened >= 0) { close(reopened); std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
    } while (reopened >= 0 && std::chrono::steady_clock::now() < deadline);
    check(reopened < 0, "retained starved incarnation is gone before clock retirement");
    starved.retire();
    for (int i = 0; i < 10; ++i) check(!starved.advanced(), "retired clock cannot query a reused numeric tid");
    close(stat); close(directory);
    std::printf("LINUX_STARVED checks=1000 R_skipped=%zu clock_advanced=%zu normal_samples=%llu low_samples=%llu feasible=%d\n",
        skippedR, ran, static_cast<unsigned long long>(normalSamples), static_cast<unsigned long long>(lowSamples), feasible.load());
    std::printf("LINUX_PREFILTER idle_skipped=%llu idle_stat=%llu starved_skipped=%llu starved_stat=%llu normal_nice=%d low_nice=%d ratio_assertion=%s\n",
        static_cast<unsigned long long>(idleReads.skipped), static_cast<unsigned long long>(idleReads.performed),
        static_cast<unsigned long long>(lowReads.skipped), static_cast<unsigned long long>(lowReads.performed),
        normalNice.load(), lowNice.load(), feasible.load() && priorityDifference ? "ran" : "skipped");
}

void linuxWaitAndStateCosts() {
    for (bool usePoll : {true, false}) {
        std::atomic<bool> stop{false};
        uint64_t interruptions = 0, waits = 0;
        std::thread waiter([&] {
            setCurrentThreadName(usePoll ? "prof-poll" : "prof-nanosleep");
            while (!stop.load()) {
                const auto busyEnd = std::chrono::steady_clock::now() + std::chrono::microseconds(50);
                while (std::chrono::steady_clock::now() < busyEnd) std::atomic_signal_fence(std::memory_order_seq_cst);
                ++waits;
                if (usePoll) {
                    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
                    int result;
                    do {
                        const auto left = std::chrono::duration_cast<std::chrono::microseconds>(deadline - std::chrono::steady_clock::now()).count();
                        result = poll(nullptr, 0, static_cast<int>(std::max<int64_t>(0, (left + 999) / 1000)));
                        if (result < 0 && errno == EINTR) ++interruptions;
                    } while (result < 0 && errno == EINTR);
                } else {
                    timespec remaining{0, 1000000};
                    while (nanosleep(&remaining, &remaining) != 0 && errno == EINTR) ++interruptions;
                }
            }
        });
        check(startProfiling(1000, 30), "filtered scratch wait run starts");
        std::this_thread::sleep_for(std::chrono::seconds(2));
        stop.store(true); waiter.join(); stopProfiling();
        std::printf("LINUX_EINTR site=%s waits=%llu eintr=%llu seconds=2 filter=cpu-clock+R\n", usePoll ? "poll" : "nanosleep",
            static_cast<unsigned long long>(waits), static_cast<unsigned long long>(interruptions));
    }
    for (int count : {6, 32, 128}) {
        std::atomic<bool> stop{false};
        std::vector<std::thread> workers;
        std::vector<pid_t> tids(static_cast<size_t>(count));
        std::atomic<int> ready{0};
        for (int i = 0; i < count; ++i) workers.emplace_back([&, i] {
            tids[i] = static_cast<pid_t>(syscall(SYS_gettid)); ready.fetch_add(1);
            while (!stop.load()) std::this_thread::sleep_for(std::chrono::milliseconds(5));
        });
        while (ready.load() != count) std::this_thread::yield();
        std::vector<int> fds;
        for (auto tid : tids) fds.push_back(open(("/proc/self/task/" + std::to_string(tid) + "/stat").c_str(), O_RDONLY | O_CLOEXEC));
        check(std::all_of(fds.begin(), fds.end(), [](int fd) { return fd >= 0; }), "preopen state-check benchmark descriptors");
        check(startProfiling(1000, 30), "state-check thread-count run starts without a cap");
        std::this_thread::sleep_for(std::chrono::milliseconds(160));
        stopProfiling();
        check(getProfile().threads.size() >= static_cast<size_t>(count + 1), "all benchmark threads are discovered without a cap");
        std::vector<double> scans;
        for (int repeat = 0; repeat < 200; ++repeat) {
            const auto begin = std::chrono::steady_clock::now();
            for (int fd : fds) (void)profileLinuxThreadRunning(fd);
            scans.push_back(std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin).count());
        }
        std::sort(scans.begin(), scans.end());
        std::printf("LINUX_STATE threads=%d scans=200 scan_us_p50=%.3f p99=%.3f max=%.3f per_check_us=%.3f core_percent_at_1000Hz=%.3f\n",
            count, scans[100], scans[198], scans.back(), scans[100] / count, scans[100] / 10);
        for (int fd : fds) close(fd);
        stop.store(true); for (auto& t : workers) t.join();
    }
}

#endif

#if TC_TEST_WIN_PROFILER
// Function pointers may target incremental-link thunks (jmp rel32); follow them.
uintptr_t codeAddress(const void* function) {
    auto address = reinterpret_cast<uintptr_t>(function);
    for (int i = 0; i < 4; ++i) {
        const auto* bytes = reinterpret_cast<const uint8_t*>(address);
        if (bytes[0] != 0xE9) break;
        int32_t offset;
        std::memcpy(&offset, bytes + 1, sizeof(offset));
        address = address + 5 + offset;
    }
    return address;
}
// Address range of a fixture: [start, end) from unwind data, or [start, start + 1)
// for a leaf without unwind data (any PC inside then maps via the PDB symbol).
bool inFunction(uintptr_t pc, const void* function) {
    const uintptr_t start = codeAddress(function);
    DWORD64 base = 0;
    if (const auto* entry = RtlLookupFunctionEntry(start, &base, nullptr))
        return pc >= base + entry->BeginAddress && pc < base + entry->EndAddress;
    return pc >= start && pc < start + 4096;
}
const ProfileFunction* findFunction(const Profile& profile, const void* function) {
    const uintptr_t start = codeAddress(function);
    for (const auto& fn : profile.functions) if (fn.address == start) return &fn;
    return nullptr;
}
bool hasEdge(const Profile& profile, const void* caller, const void* callee) {
    const uintptr_t from = codeAddress(caller), to = codeAddress(callee);
    for (const auto& edge : profile.edges)
        if (edge.callerAddress == from && edge.calleeAddress == to && edge.samples > 0) return true;
    return false;
}
bool exePdbPresent() {
    wchar_t path[MAX_PATH * 2];
    const DWORD length = GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
    if (!length || length >= std::size(path)) return false;
    auto pdb = std::filesystem::path(std::wstring(path, length));
    pdb.replace_extension(L".pdb");
    std::error_code error;
    return std::filesystem::exists(pdb, error);
}
template<class Work> Profile sampleWhile(Work&& work, const std::function<bool(const Profile&)>& done) {
    uint64_t value = 1;
    Profile profile;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (std::chrono::steady_clock::now() < deadline) {
        value = work(value);
        profile = getProfile();
        if (done(profile)) break;
    }
    (void)value;
    return profile;
}
std::atomic<uint64_t> winSpinResult{0};
__declspec(noinline) void tcProfilerWinOtherSpin(const std::atomic<bool>& stop) {
    uint64_t value = 1;
    while (!stop.load(std::memory_order_relaxed)) value = tcProfilerWinChainA(value);
    winSpinResult.store(value, std::memory_order_relaxed);
}
void windowsOtherThreads() {
    std::atomic<bool> quit{false};
    std::promise<void> spinningReady, sleepingReady;
    std::mutex sleepMutex;
    std::condition_variable sleepWake;
    std::thread spinner([&] {
        setCurrentThreadName("prof-spin");
        spinningReady.set_value();
        tcProfilerWinOtherSpin(quit);
    });
    std::thread sleeper([&] {
        setCurrentThreadName("prof-sleep");
        std::unique_lock lock(sleepMutex);
        sleepingReady.set_value();
        sleepWake.wait(lock, [&] { return quit.load(); });
    });
    spinningReady.get_future().wait();
    sleepingReady.get_future().wait();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    check(startProfiling(1000, 10), "Windows all-thread capture starts");
    {
        ProfileScope mainScope(123, &typeid(DispatchChild), ProfilePhase::Update);
        for (int i = 0; i < 10; ++i) eventBusy();
    }
    stopProfiling();
    const auto main = getProfile();
    const auto spin = std::find_if(main.threads.begin(), main.threads.end(), [](const auto& t) { return t.name == "prof-spin"; });
    const auto sleep = std::find_if(main.threads.begin(), main.threads.end(), [](const auto& t) { return t.name == "prof-sleep"; });
    check(spin != main.threads.end() && sleep != main.threads.end(), "Windows discovery lists named busy and sleeping threads");
    if (spin != main.threads.end() && sleep != main.threads.end()) {
        const auto worker = getProfile(0, spin->id);
        check(spin->samples > 20 && worker.samples == spin->samples &&
            findFunction(worker, reinterpret_cast<const void*>(&tcProfilerWinOtherSpin)), "Windows spinning worker has samples and its own functions");
        check(sleep->samples <= 2 && getProfile(0, sleep->id).dropped == 0,
            "Windows sleeping worker has approximately zero samples and no drops");
        check(worker.nodes.empty() && worker.classes.empty() && worker.edges.empty() &&
            worker.unattributed == worker.samples && profileToJson(worker, true, 1000).dump().find("\"byPhase\":") == std::string::npos,
            "Windows worker never inherits main Node or phase attribution");
        std::printf("WIN_THREADS spin=%llu sleep=%llu threads=%zu\n",
            static_cast<unsigned long long>(spin->samples), static_cast<unsigned long long>(sleep->samples), main.threads.size());
    }
    check(main.samples > 20 && !main.nodes.empty() &&
        profileToJson(main, true, 1000) == profileToJson(getProfile(0, main.threads.front().id), true, 1000) &&
        std::none_of(main.functions.begin(), main.functions.end(), [](const auto& f) {
            return f.address == reinterpret_cast<uintptr_t>(&tcProfilerWinOtherSpin);
        }), "Windows main keeps implicit/explicit output and its scoped functions");
    check(std::none_of(main.threads.begin(), main.threads.end(), [](const auto& t) { return t.name == "tc-profiler"; }),
        "Windows sampler is excluded");
    { std::lock_guard lock(sleepMutex); quit.store(true); }
    sleepWake.notify_all();
    spinner.join(); sleeper.join();

    check(startProfiling(1000, 10), "Windows churn capture starts");
    std::set<uint64_t> ids;
    for (int i = 0; i < 4; ++i) {
        std::thread worker([] {
            setCurrentThreadName("prof-churn");
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        });
        for (int j = 0; j < 3; ++j) eventBusy();
        worker.join();
        const auto snapshot = getProfile();
        for (const auto& t : snapshot.threads) if (t.name == "prof-churn") ids.insert(t.id);
    }
    stopProfiling();
    const auto churn = getProfile();
    check(ids.size() == 4, "Windows churn creates a distinct profiler identity for every incarnation");
    for (const auto id : ids) check(getProfile(0, id).threads.size() == churn.threads.size(),
        "Windows exited thread rows remain selectable");
}
void windowsCapture() {
    // Deterministic unwinder check on the current thread, independent of timing.
    {
        ProfileStack stack;
        std::vector<uint8_t> copy;
        const size_t bytes = tcProfilerWinCopyUnwindCaller(stack, copy);
        bool sawCaller = false, sawSelf = false;
        for (size_t i = 0; i < stack.count; ++i) {
            sawSelf |= inFunction(stack.addresses[i], reinterpret_cast<const void*>(&tcProfilerWinCopyUnwind));
            sawCaller |= i > 0 && inFunction(stack.addresses[i] - 1, reinterpret_cast<const void*>(&tcProfilerWinCopyUnwindCaller));
        }
        std::printf("INFO: copied-stack unwind depth=%zu bytes=%zu truncated=%d\n", stack.count, bytes, stack.truncated ? 1 : 0);
        check(sawSelf && sawCaller && !stack.truncated && stack.count > 3,
            "copied-stack unwind walks the capturing function, its caller and reaches the thread entry");
    }
    bool offMain = true;
    std::thread wrongThread([&] { offMain = startProfiling(); });
    wrongThread.join();
    check(!offMain, "Windows start requires main thread");
    const bool started = startProfiling(1000, 10);
    check(started && isProfiling(), "Windows real capture starts");
    if (!started) return;
    const bool names = exePdbPresent();
    const auto* chainA = reinterpret_cast<const void*>(&tcProfilerWinChainA);
    const auto* chainB = reinterpret_cast<const void*>(&tcProfilerWinChainB);
    const auto* chainC = reinterpret_cast<const void*>(&tcProfilerWinChainC);
    Profile profile;
    {
        ProfileScope scope(123, &typeid(DispatchChild), ProfilePhase::Update);
        profile = sampleWhile(tcProfilerWinChainA, [&](const Profile& p) {
            const auto* c = findFunction(p, chainC);
            return c && c->self >= 5 && hasEdge(p, chainA, chainB) && hasEdge(p, chainB, chainC);
        });
    }
    const auto* busy = findFunction(profile, chainC);
    check(busy && busy->self > 0 && profile.samples > 0, "known busy main-thread function has real self samples");
    if (names) check(busy && busy->name == "tcProfilerWinChainC", "busy function is named from the PDB");
    else std::printf("INFO: no PDB next to the test executable; name checks skipped\n");
    check(hasEdge(profile, chainA, chainB) && hasEdge(profile, chainB, chainC),
        "copied-stack unwind yields the a -> b -> c call edges");
    check(!profile.nodes.empty() && profile.nodes[0].id == 123 &&
        profile.nodes[0].byPhase[static_cast<size_t>(ProfilePhase::Update)] > 0,
        "Windows capture copies scope ID, RTTI and phase");
    const auto stats = getProfileStats();
    std::printf("INFO: suspends=%llu mean_suspend_ns=%.0f max_suspend_ns=%llu max_stack_copy_bytes=%zu\n",
        static_cast<unsigned long long>(stats.suspends),
        stats.suspends ? static_cast<double>(stats.totalSuspendNs) / stats.suspends : 0.0,
        static_cast<unsigned long long>(stats.maxSuspendNs), stats.maxStackCopyBytes);
    check(stats.suspends > 0 && stats.maxStackCopyBytes > 0, "Windows capture updates shared diagnostics");

    resetProfiling();
    const auto* leaf = reinterpret_cast<const void*>(&tcProfilerWinLeaf);
    const auto* leafCaller = reinterpret_cast<const void*>(&tcProfilerWinLeafCaller);
    profile = sampleWhile(tcProfilerWinLeafCaller, [&](const Profile& p) {
        const auto* fn = findFunction(p, leaf);
        return fn && fn->self >= 5 && hasEdge(p, leafCaller, leaf);
    });
    DWORD64 leafBase = 0;
    const bool leafHasUnwind = RtlLookupFunctionEntry(codeAddress(leaf), &leafBase, nullptr) != nullptr;
    std::printf("INFO: leaf fixture has unwind data: %d\n", leafHasUnwind ? 1 : 0);
    if (names || leafHasUnwind) {
        const auto* fn = findFunction(profile, leaf);
        check(fn && fn->self > 0 && hasEdge(profile, leafCaller, leaf),
            "leaf function is sampled with its caller edge");
    } else {
        bool callerSeen = false;
        for (const auto& fn : profile.functions) callerSeen |= fn.address == codeAddress(leafCaller) && fn.total > 0;
        check(callerSeen, "leaf without unwind data or PDB still reaches its caller");
    }

    stopProfiling();
    check(!isProfiling(), "Windows stop ends sampling");
    check(startProfiling(500, 10), "Windows start/stop/start succeeds");
    profile = sampleWhile(tcProfilerWinChainA, [](const Profile& p) { return p.samples >= 5; });
    check(profile.samples >= 5, "restarted session samples again");

    // Stop from another thread while the main thread is busy being sampled.
    std::atomic<bool> stopped{false};
    std::thread stopper([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        stopProfiling();
        stopped.store(true);
    });
    uint64_t work = 1;
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!stopped.load() && std::chrono::steady_clock::now() < limit) work = tcProfilerWinChainA(work);
    stopper.join();
    (void)work;
    check(stopped.load() && !isProfiling(), "stop while the main thread is busy completes");

    // No stray suspension: the main thread's suspend count is zero after stop.
    HANDLE mainThread = nullptr;
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &mainThread,
        THREAD_SUSPEND_RESUME, FALSE, 0);
    DWORD previous = static_cast<DWORD>(-1);
    std::thread probe([&] {
        previous = SuspendThread(mainThread);
        if (previous != static_cast<DWORD>(-1)) ResumeThread(mainThread);
    });
    probe.join();
    if (mainThread) CloseHandle(mainThread);
    check(previous == 0, "no stray suspension remains on the main thread after stop");
}
#endif
#if TC_TEST_MACH_PROFILER
// Opt-in device probe: print retained publications only after capture, so I/O
// cannot delay discovery at the measured edges. No reset or start alignment.
void machCpuEdges() {
    using Clock = std::chrono::steady_clock;
    const auto now = [] { return std::chrono::duration<double>(Clock::now().time_since_epoch()).count(); };
    const auto readCpu = [] {
        thread_basic_info_data_t info{};
        mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
        if (thread_info(pthread_mach_thread_np(pthread_self()), THREAD_BASIC_INFO,
                reinterpret_cast<thread_info_t>(&info), &count) != KERN_SUCCESS || count < THREAD_BASIC_INFO_COUNT)
            return -1.0;
        return info.user_time.seconds + info.system_time.seconds +
            (info.user_time.microseconds + info.system_time.microseconds) * 1e-6;
    };
    std::promise<void> ready, go;
    auto start = go.get_future();
    double workerBegin = 0, workerEnd = 0, workerCpuBegin = 0, workerCpuEnd = 0;
    std::thread worker([&] {
        setCurrentThreadName("cpu-edge-exit");
        ready.set_value();
        start.wait();
        workerBegin = now(); workerCpuBegin = readCpu();
        uint64_t value = 1;
        while (now() - workerBegin < 3) {
            for (int i = 0; i < 256; ++i) value = value * 1664525 + 1013904223;
            asm volatile("" : "+r"(value));
        }
        workerCpuEnd = readCpu(); workerEnd = now();
    });
    ready.get_future().wait();
    check(startProfiling(1000, 20), "Mach CPU edge probe starts");
    const double begin = now(), cpuBegin = readCpu();
    go.set_value();
    uint64_t value = 1;
    while (now() - begin < 10) {
        for (int i = 0; i < 256; ++i) value = value * 1664525 + 1013904223;
        asm volatile("" : "+r"(value));
    }
    const double cpuEnd = readCpu(), end = now();
    // Keep the main end adjacent to the snapshot; aggregation and printing follow.
    const auto snapshot = internal::snapshotProfile(end - begin);
    const double snapshotAfter = now();
    worker.join();
    const auto profile = internal::aggregateProfile(snapshot);
    const auto exited = std::find_if(profile.threads.begin(), profile.threads.end(),
        [](const auto& row) { return row.name == "cpu-edge-exit"; });
    check(cpuBegin >= 0 && cpuEnd >= cpuBegin && workerCpuBegin >= 0 && workerCpuEnd >= workerCpuBegin,
        "Mach CPU edge reference clocks are readable");
    check(exited != profile.threads.end() && !exited->alive, "Mach CPU edge worker has exited");
    // profile.seconds is the exact snapshot span (the window fits inside retention).
    // Its end is slightly after `end`; report that bracket rather than hiding skew.
    const auto print = [&](uint64_t id, const char* name, double exitTime) {
        const auto points = internal::profileCpuPointsForTest(id);
        std::printf("MACH_CPU_EDGES row=%s id=%llu points=%zu\n", name, static_cast<unsigned long long>(id), points.size());
        for (size_t i = 0; i < points.size(); ++i) {
            const auto [time, cpu] = points[i];
            if (i < 2 || i + 2 >= points.size() || std::abs(time - begin) <= 0.25 ||
                    std::abs(time - end) <= 0.25 || (exitTime > 0 && std::abs(time - exitTime) <= 0.25))
                std::printf("MACH_CPU_POINT row=%s time=%.9f cpu=%.9f from_begin=%+.9f from_end=%+.9f\n",
                    name, time, cpu, time - begin, time - end);
        }
    };
    std::printf("MACH_CPU_WINDOW begin=%.9f end=%.9f snapshot_after=%.9f seconds=%.9f main_cpu_begin=%.9f main_cpu_end=%.9f main_profile=%.9f main_reference=%.9f\n",
        begin, end, snapshotAfter, profile.seconds, cpuBegin, cpuEnd, profile.threads.front().cpuSeconds, cpuEnd - cpuBegin);
    std::printf("MACH_CPU_EXIT begin=%.9f end=%.9f cpu_begin=%.9f cpu_end=%.9f profile=%.9f reference=%.9f alive=%d\n",
        workerBegin, workerEnd, workerCpuBegin, workerCpuEnd, exited == profile.threads.end() ? 0 : exited->cpuSeconds,
        workerCpuEnd - workerCpuBegin, exited == profile.threads.end() ? -1 : int(exited->alive));
    print(0, "main", 0);
    if (exited != profile.threads.end()) print(exited->id, "cpu-edge-exit", workerEnd);
    const auto frozen = getProfile();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const auto later = getProfile();
    if (exited != profile.threads.end()) {
        const auto first = std::find_if(frozen.threads.begin(), frozen.threads.end(), [&](const auto& row) { return row.id == exited->id; });
        const auto last = std::find_if(later.threads.begin(), later.threads.end(), [&](const auto& row) { return row.id == exited->id; });
        check(first != frozen.threads.end() && last != later.threads.end() && !last->alive && last->cpuSeconds == first->cpuSeconds,
            "Mach CPU edge exited value remains frozen");
    }
    stopProfiling();
}
// Keep a distinct function start even when dladdr cannot name a local symbol.
__attribute__((noinline)) void tcProfilerMachSpin(const std::atomic<bool>& stop) {
    uint64_t value = 1;
    while (!stop.load(std::memory_order_relaxed)) {
        value = value * 1664525 + 1013904223;
        asm volatile("" : "+r"(value));
    }
}
void machOtherThreads() {
    std::atomic<bool> quit{false};
    std::promise<void> spinningReady, sleepingReady;
    std::mutex sleepMutex;
    std::condition_variable sleepWake;
    std::thread spinner([&] {
        pthread_setname_np("prof-spin");
        spinningReady.set_value();
        tcProfilerMachSpin(quit);
    });
    std::thread sleeper([&] {
        pthread_setname_np("prof-sleep");
        std::unique_lock lock(sleepMutex);
        sleepingReady.set_value();
        sleepWake.wait(lock, [&] { return quit.load(); });
    });
    spinningReady.get_future().wait();
    sleepingReady.get_future().wait();
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    check(startProfiling(1000, 10), "Mach all-thread capture starts");
    {
        ProfileScope mainScope(123, &typeid(DispatchChild), ProfilePhase::Update);
        for (int i = 0; i < 10; ++i) eventBusy();
    }
    stopProfiling(); // Freeze results while both worker incarnations are alive.
    const auto main = getProfile();
    const auto spin = std::find_if(main.threads.begin(), main.threads.end(), [](const auto& t) { return t.name == "prof-spin"; });
    const auto sleep = std::find_if(main.threads.begin(), main.threads.end(), [](const auto& t) { return t.name == "prof-sleep"; });
    check(spin != main.threads.end() && sleep != main.threads.end(), "Mach discovery lists named busy and sleeping threads");
    if (spin != main.threads.end() && sleep != main.threads.end()) {
        const auto worker = getProfile(0, spin->id);
        check(spin->samples > 20 && worker.samples == spin->samples &&
            std::any_of(worker.functions.begin(), worker.functions.end(), [](const auto& f) {
                return f.address == reinterpret_cast<uintptr_t>(&tcProfilerMachSpin);
            }), "Mach spinning worker has samples and its own selected functions");
        check(sleep->samples <= 2 && getProfile(0, sleep->id).dropped == 0,
            "Mach sleeping worker is listed with approximately zero samples and no drops");
        check(worker.nodes.empty() && worker.classes.empty() && worker.edges.empty() &&
            worker.unattributed == worker.samples && profileToJson(worker, true, 1000).dump().find("\"byPhase\":") == std::string::npos,
            "Mach worker never inherits main Node or phase attribution");
        std::printf("MACH_THREADS spin=%llu sleep=%llu threads=%zu\n",
            static_cast<unsigned long long>(spin->samples), static_cast<unsigned long long>(sleep->samples), main.threads.size());
    }
    check(main.samples > 20 && !main.nodes.empty() &&
        profileToJson(main, true, 1000) == profileToJson(getProfile(0, main.threads.front().id), true, 1000) &&
        std::none_of(main.functions.begin(), main.functions.end(), [](const auto& f) {
            return f.address == reinterpret_cast<uintptr_t>(&tcProfilerMachSpin);
        }),
        "Mach main keeps implicit/explicit output and its own scoped functions");
    check(std::none_of(main.threads.begin(), main.threads.end(), [](const auto& t) { return t.name == "tc-profiler"; }),
        "Mach sampler never becomes an observed row");
    { std::lock_guard lock(sleepMutex); quit.store(true); }
    sleepWake.notify_all();
    spinner.join();
    sleeper.join();
}
std::atomic<bool> machResolveOnSampler{false}, machResolveStoreAvailable{false};
void observeColdMachResolve() {
    machResolveOnSampler.store(!pthread_main_np());
    // Joining a store reader deadlocks if cold resolution holds the store mutex.
    // The test runner's process timeout catches that regression.
    std::thread reader([] {
        (void)getProfile();
        (void)getProfileStats();
        machResolveStoreAvailable.store(true);
    });
    reader.join();
}
void machResolution() {
    ProfileScope scope(123, &typeid(DispatchChild), ProfilePhase::Update);
    profileMachBeforeResolveForTest.store(observeColdMachResolve);
    const bool started = startProfiling(500, 10);
    check(started, "Mach real capture starts for cold-resolution rendezvous");
    if (started) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (getProfile().nodes.empty() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        const auto profile = getProfile();
        check(profile.samples > 0 && !profile.functions.empty() && !profile.nodes.empty() &&
              profile.nodes[0].id == 123 && profile.nodes[0].type == "(anonymous namespace)::DispatchChild",
            "Mach capture publishes resolved frames and demangled RTTI");
        check(getProfileStats().symbolBytes > 0, "Mach capture publishes symbol storage bytes");
    }
    stopProfiling();
    profileMachBeforeResolveForTest.store(nullptr);
    check(machResolveOnSampler.load() && machResolveStoreAvailable.load(),
        "cold Mach resolution runs on the sampler while another thread can read the profile store and stats");
}
#endif
} // namespace

void windowsWireLogic() {
    using namespace trussc::internal::profile_win;
    std::vector<uint8_t> wire(processHeaderBytes * 2 + threadBytes * 3);
    const auto put = [&](size_t offset, auto value) { std::memcpy(wire.data() + offset, &value, sizeof(value)); };
    put(0, uint32_t(processHeaderBytes)); put(80, uint64_t(7));
    const size_t process = processHeaderBytes;
    put(process + 4, uint32_t(3)); put(process + 80, uint64_t(42));
    for (size_t i = 0; i < 3; ++i) {
        const size_t row = process * 2 + i * threadBytes;
        put(row + 16, uint64_t(900 + i)); put(row + 48, uint64_t(100 + i));
        put(row + 68, uint32_t(i + 1));
    }
    std::span<const uint8_t> rows;
    check(processThreads(wire, 42, rows) && rows.size() == 3 * threadBytes &&
        thread(rows, 1).tid == 101 && thread(rows, 1).created == 901,
        "Windows NT x64 parser selects process/thread identities regardless of state");
    check(!processThreads(wire, 999, rows) && rows.empty(), "Windows NT absent process has no stale rows");
    for (size_t size = 0; size < wire.size(); ++size)
        check(!processThreads({wire.data(), size}, 42, rows), "Windows NT rejects every truncated header/thread array");
    put(0, uint32_t(8)); check(!processThreads(wire, 42, rows), "Windows NT rejects short next offsets");
    put(0, uint32_t(wire.size() + 8)); check(!processThreads(wire, 42, rows), "Windows NT rejects out-of-buffer offsets");
    put(0, uint32_t(processHeaderBytes + 1)); check(!processThreads(wire, 42, rows), "Windows NT rejects unaligned records");
    put(0, uint32_t(processHeaderBytes)); put(process + 4, UINT32_MAX);
    check(!processThreads(wire, 42, rows), "Windows NT rejects oversized thread counts");
    CycleCheck cycles;
    const auto probe = [&](uint64_t c0, uint64_t c1, int failAt, bool expected, int expectedReads) {
        int reads = 0;
        const bool result = cycles.running([&](uint64_t& value) noexcept {
            ++reads;
            value = reads == 1 ? c0 : c1;
            return reads != failAt;
        });
        check(result == expected && reads == expectedReads, "Windows cycle gate decision and read count");
    };
    probe(0, 1, 0, true, 2); // First observation, including a zero baseline.
    probe(1, 99, 0, false, 1); // Did not run since previous check.
    probe(5, 5, 0, false, 2); // Ran earlier, waiting/ready now.
    probe(5, 99, 0, false, 1); // The second read became the baseline.
    probe(7, 8, 1, false, 1); // c0 error preserves the last good baseline.
    check(cycles.previous == 5, "Windows first-read failure preserves baseline");
    probe(7, 8, 2, false, 2); // c1 error conservatively saves c0.
    check(cycles.previous == 7, "Windows second-read failure saves first read");
    probe(7, 8, 0, false, 1);
    probe(8, 9, 0, true, 2); // Recovers after errors.
    probe(10, 9, 0, false, 2); // A non-increasing pair never authorizes suspension.
    CycleCheck replacement;
    check(!replacement.observed, "Windows new thread identity has no previous-cycle observation");
    check(copyBytes(0x1800, 0x1000, 0x2000) == 0x800 && !copyBytes(0x1801, 0x1000, 0x2000) &&
        !copyBytes(0x800, 0x1000, 0x2000) && !copyBytes(0x2000, 0x1000, 0x2000) &&
        !copyBytes(0x2000, 0x3000, 0x1000), "Windows copy bounds reject guard, misalignment and invalid ranges");
    check(copyFits(4096, 8192, 4096) && !copyFits(4097, 8192, 4096) &&
        !copyFits(0, 8192, 4096) && !copyFits(1, 4096, 4096) && !copyFits(1, 0, 4096) &&
        copyCapacity(4096, 4096) == 8192 && !copyCapacity(SIZE_MAX, 4096) && !copyCapacity(0, 4096),
        "Windows copy capacity includes slack without overflow and drops insufficient copies");
}

namespace {
// Runs in the normal CI suite; the environment switch also permits repeated
// isolated stress runs without the unrelated profiler fixtures.
void samplerThreadChurn() {
#if TC_TEST_LINUX_PROFILER || TC_TEST_MACH_PROFILER || TC_TEST_WIN_PROFILER
    stopProfiling(); resetProfiling();
    std::atomic<unsigned> resumeWarnings{0};
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level == LogLevel::Warning && e.message.find("could not resume") != std::string::npos)
            resumeWarnings.fetch_add(1);
    });
    check(startProfiling(1000, 10), "thread churn starts profiling");
    std::atomic<bool> finished{false};
    std::atomic<unsigned> completed{0};
    std::thread churn([&] {
        const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        do {
            std::array<std::thread, 8> workers;
            for (size_t i = 0; i < workers.size(); ++i) workers[i] = std::thread([&, i] {
                setCurrentThreadName("profile-churn");
                const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(2 + i * 2);
                uint64_t work = i + 1;
                do {
                    for (unsigned n = 0; n < 1000; ++n) {
                        work = work * 1664525 + 1013904223;
                        std::atomic_signal_fence(std::memory_order_seq_cst);
                    }
                } while (std::chrono::steady_clock::now() < end);
                if (work) completed.fetch_add(1);
            });
            for (auto& worker : workers) worker.join();
        } while (std::chrono::steady_clock::now() < end);
        finished.store(true);
    });
    while (!finished.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    churn.join();
    // Query before stop: it flushes any deferred failed-resume warning as well.
    check(isProfiling(), "sampler remains running after short-lived thread churn");
    stopProfiling();
    const auto profile = getProfile();
    check(completed.load() >= 80, "churn exercised many short-lived threads");
    check(profile.samples > 0 && std::any_of(profile.threads.begin(), profile.threads.end(),
        [](const auto& t) { return !t.main && t.name == "profile-churn" && t.samples > 0; }),
        "sampler captured main and short-lived worker samples");
    check(resumeWarnings.load() == 0, "thread churn emits no could-not-resume warning");
    resetProfiling();
#endif
}

#if TC_TEST_MACH_PROFILER
// Opt-in end-to-end cost probe: TC_MACH_SAMPLER_BENCH=1 (shallow) or 48 (deep).
// Fixed storage and the observer are touched only after the target resumes.
namespace mach_bench {
std::array<uint64_t, 20000> windows;
std::atomic<bool> collecting{false}, exit{false};
std::atomic<thread_t> sampler{MACH_PORT_NULL};
std::atomic<uintptr_t> span{0};
size_t count = 0, frames = 0, truncated = 0;
void observe(uint64_t ns, size_t depth, bool cut) {
    if (collecting.load() && count < windows.size()) {
        windows[count++] = ns; frames += depth; truncated += cut;
    }
}
__attribute__((noinline)) void worker(unsigned depth, uintptr_t root = 0) {
    volatile uintptr_t padding[32]{};
    const auto fp = reinterpret_cast<uintptr_t>(__builtin_frame_address(0));
    if (!root) root = fp;
    if (depth) worker(depth - 1, root);
    else {
        span.store(root - fp);
        while (!exit.load(std::memory_order_relaxed)) {
            padding[0] = padding[0] + 1;
            std::atomic_signal_fence(std::memory_order_seq_cst);
        }
    }
    // Force real frames and prevent tail calls.
    padding[1] = padding[0];
}
double cpu() {
    thread_basic_info_data_t info{};
    mach_msg_type_number_t n = THREAD_BASIC_INFO_COUNT;
    const auto result = thread_info(sampler.load(), THREAD_BASIC_INFO,
        reinterpret_cast<thread_info_t>(&info), &n);
    check(result == KERN_SUCCESS, "read sampler CPU time");
    return info.user_time.seconds + info.system_time.seconds +
        (info.user_time.microseconds + info.system_time.microseconds) * 1e-6;
}
void run(unsigned depth) {
    stopProfiling(); resetProfiling();
    count = frames = truncated = 0; exit.store(false);
    std::thread target([=] { setCurrentThreadName("profile-bench"); worker(depth); });
    profileSamplerDiscoveryForTest.store(+[] {
        if (sampler.load() == MACH_PORT_NULL) sampler.store(mach_thread_self());
    });
    profileMachSampleForTest.store(observe);
    check(startProfiling(1000, 10), "benchmark starts at 1000 Hz");
    std::this_thread::sleep_for(std::chrono::seconds(1));
    const auto begin = std::chrono::steady_clock::now();
    const double before = cpu();
    collecting.store(true);
    std::this_thread::sleep_for(std::chrono::seconds(5));
    collecting.store(false);
    const double after = cpu();
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
    stopProfiling(); // Joins observer before reading its non-atomic counters.
    profileMachSampleForTest.store(nullptr);
    exit.store(true); target.join();
    mach_port_deallocate(mach_task_self(), sampler.exchange(MACH_PORT_NULL));
    check(count > 1000, "benchmark collected enough non-main samples");
    std::sort(windows.begin(), windows.begin() + count);
    double sum = 0; for (size_t i = 0; i < count; ++i) sum += windows[i];
    std::printf("BENCH depth=%u span=%zu samples=%zu mean_ns=%.1f p99_ns=%llu sampler_cpu_pct=%.3f frames=%.2f truncated_pct=%.3f\n",
        depth, size_t(span.load()), count, sum / std::max<size_t>(1, count),
        static_cast<unsigned long long>(windows[count ? (count - 1) * 99 / 100 : 0]),
        (after - before) / elapsed * 100, double(frames) / std::max<size_t>(1, count),
        double(truncated) / std::max<size_t>(1, count) * 100);
    resetProfiling();
}
}

void machStackCopy() {
    mach_vm_address_t memory = 0;
    const size_t page = vm_page_size;
    check(mach_vm_allocate(mach_task_self(), &memory, page * 2, VM_FLAGS_ANYWHERE) == KERN_SUCCESS,
        "allocate protected stack-copy fixture");
    if (!memory) return;
    const uintptr_t fp = memory + page - 32;
    auto* frames = reinterpret_cast<uintptr_t*>(fp);
    frames[0] = fp + 16; frames[1] = 0x1200;
    frames[2] = fp + 32; frames[3] = 0x1300;
    frames[4] = 0; frames[5] = 0x1400;
    std::array<uint8_t, machProfileStackCopyBytes> copy{};
    const auto capture = [&](size_t bytes) {
        RawProfileSample raw;
        captureProfileOtherContext(raw, 0x1100, fp, 0, memory, memory + page * 2, {},
            std::span<uint8_t>(copy).first(bytes));
        return raw;
    };
    auto raw = capture(copy.size());
    check(raw.count == 4 && raw.addresses[3] == 0x1400 && !raw.truncated,
        "bulk stack copy translates original frame pointers into copied storage");
    raw = capture(32);
    check(raw.count == 3 && raw.addresses[2] == 0x1300 && raw.truncated,
        "copy limit preserves prefix and marks frames outside the window truncated");
    check(mach_vm_deallocate(mach_task_self(), memory + page, page) == KERN_SUCCESS,
        "unmap stack-copy tail page");
    std::fill(copy.begin(), copy.end(), 0xff); // Failed reads must not consume stale bytes.
    raw = capture(copy.size());
    check(raw.count == 3 && raw.addresses[2] == 0x1300 && raw.truncated,
        "failed bulk copy salvages readable partial first page before unmapped tail");
    frames[2] = 0;
    raw = capture(copy.size());
    check(raw.count == 3 && !raw.truncated,
        "unmapped tail does not truncate a chain that ends in the readable prefix");
    check(mach_vm_deallocate(mach_task_self(), memory, page) == KERN_SUCCESS,
        "unmap entire stack-copy fixture");
    raw = capture(copy.size());
    check(raw.count == 1 && raw.truncated && !raw.dropped,
        "fully unmapped stack retains leaf and never consumes stale copy data");
}

void machDeadThreadResume() {
    std::atomic<bool> finish{false};
    std::thread worker([&] { while (!finish.load()) std::this_thread::yield(); });
    const auto port = pthread_mach_thread_np(worker.native_handle());
    // Own the send right past pthread teardown, exactly as task_threads does.
    check(mach_port_mod_refs(mach_task_self(), port, MACH_PORT_RIGHT_SEND, 1) == KERN_SUCCESS,
        "retain Mach worker port for exit probe");
    check(!profileMachThreadGone(port, KERN_INVALID_ARGUMENT) &&
        !profileMachThreadGone(port, KERN_TERMINATED) &&
        !profileMachThreadGone(port, MACH_SEND_INVALID_DEST) &&
        !profileMachThreadGone(port, MIG_SERVER_DIED) &&
        !profileMachThreadGone(port, KERN_FAILURE), "live thread never qualifies as gone");
    const auto suspended = thread_suspend(port);
    // No check()/stdio until the target has resumed.
    const bool suspendedGone = profileMachThreadGone(port, KERN_INVALID_ARGUMENT) ||
        profileMachThreadGone(port, KERN_TERMINATED) || profileMachThreadGone(port, MACH_SEND_INVALID_DEST) ||
        profileMachThreadGone(port, MIG_SERVER_DIED);
    const auto resumed = suspended == KERN_SUCCESS ? thread_resume(port) : KERN_FAILURE;
    check(suspended == KERN_SUCCESS && resumed == KERN_SUCCESS && !suspendedGone,
        "live suspended thread never qualifies as gone");
    finish.store(true);
    worker.join();
    // join returns once the pthread is done; the Mach thread can still be in teardown for a
    // moment (thread_info succeeds, thread_resume says KERN_FAILURE). profileMachThreadGone
    // waits that out, as the sampler needs it to.
    const auto resume = thread_resume(port);
    thread_basic_info_data_t info{};
    mach_msg_type_number_t count = THREAD_BASIC_INFO_COUNT;
    const auto query = thread_info(port, THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&info), &count);
    std::printf("Mach exited-thread probe: resume=%d, thread_info=%d\n", resume, query);
    check(resume != KERN_SUCCESS && profileMachThreadGone(port, resume),
        "real exited thread is confirmed safe after resume failure");
    check(!profileMachThreadGone(port, KERN_RESOURCE_SHORTAGE), "unrelated resume error remains fatal");
    mach_port_deallocate(mach_task_self(), port);
    mach_vm_address_t stack = 0;
    const auto allocated = mach_vm_allocate(mach_task_self(), &stack, vm_page_size, VM_FLAGS_ANYWHERE);
    check(allocated == KERN_SUCCESS, "allocate stack teardown fixture");
    if (allocated == KERN_SUCCESS) {
        const auto protectedStack = mach_vm_protect(mach_task_self(), stack, vm_page_size, FALSE, VM_PROT_NONE);
        if (protectedStack == KERN_SUCCESS) {
            RawProfileSample raw;
            std::array<uint8_t, machProfileStackCopyBytes> copy{};
            captureProfileOtherContext(raw, 0x1000, stack, 0, stack, stack + vm_page_size, {}, copy);
            check(raw.count == 1 && raw.truncated && !raw.dropped,
                "inaccessible terminating stack retains leaf without dereferencing freed memory");
        } else check(false, "protect stack teardown fixture");
        mach_vm_deallocate(mach_task_self(), stack, vm_page_size);
    }
}
#endif


} // namespace

TC_CORE_TEST_MAIN() {
#if TC_TEST_MACH_PROFILER
    if (const char* depth = std::getenv("TC_MACH_SAMPLER_BENCH")) {
        mach_bench::run(static_cast<unsigned>(std::strtoul(depth, nullptr, 10)));
        return failures ? 1 : 0;
    }
#endif
    if (std::getenv("TC_SAMPLER_CHURN_ONLY")) {
#if TC_TEST_MACH_PROFILER
        machStackCopy();
        machDeadThreadResume();
#endif
        samplerThreadChurn();
        return failures ? 1 : 0;
    }
    cpuTimelineWindows();
    if (std::getenv("TC_CPU_TIMELINE_ONLY")) return failures ? 1 : 0;
#if TC_TEST_LINUX_PROFILER
    if (std::getenv("TC_LINUX_TEARDOWN_ONLY")) linuxLateTeardown();
    if (std::getenv("TC_LINUX_THREADS_ONLY")) { samplerExitDiagnostics(); linuxOtherThreads(); linuxCaptureRetirement(); linuxCpuClockPrefilter(); linuxWaitAndStateCosts(); samplingCadence(); knownDutyWorkers(); return failures ? 1 : 0; }
#endif
#if TC_TEST_WIN_PROFILER
    if (std::getenv("TC_WIN_THREADS_ONLY")) { windowsWireLogic(); windowsOtherThreads(); knownDutyWorkers(); return failures ? 1 : 0; }
#endif
    windowsWireLogic();
#if TC_TEST_MACH_PROFILER
    if (std::getenv("TC_MACH_CPU_EDGES")) { machCpuEdges(); return failures ? 1 : 0; }
    if (std::getenv("TC_MACH_THREADS_ONLY")) { machOtherThreads(); knownDutyWorkers(); return failures ? 1 : 0; }
#endif
    samplerThreadChurn();
#if TC_TEST_MACH_PROFILER
    machStackCopy();
    machDeadThreadResume();
#endif
    check(isProfilingSupported() == static_cast<bool>(TC_TEST_LINUX_PROFILER || TC_TEST_WIN_PROFILER
#if defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))
        || true
#endif
    ), "support query matches available sampler");
    measurementStats();
    interning();
    equivalence();
    samplingIntervals();
    samplingCadence();
    scopes();
    treeDispatch();
    frameWalking();
    otherContext();
    linkRegister();
    offsetNames();
    iltTargets();
    functionStarts();
    callEdges();
    callTrees();
    mcpTool();
#if TC_TEST_LINUX_PROFILER
    samplerExitDiagnostics();
#endif
    threadSelection();
    coreThreadNames();
#if defined(__linux__)
    naming_fixture::run(check);
#endif
    threadEntries();
    threadEntryReadCost();
    threadEntryDeepReadCost();
    cachingAndOrder();
    phaseCounters();
    expiry();
    aggregation();
    profileClassification();
#if TC_TEST_LINUX_PROFILER || TC_TEST_MACH_PROFILER || TC_TEST_WIN_PROFILER
    eventCapture();
    ownAndWaitCapture();
    shortNames();
    frameCounts();
    headlessIdleCapture();
    swapchainBeginCapture();
#if !TC_TEST_WIN_PROFILER
    reloadWaitCapture();
#endif
#endif
#if TC_TEST_LINUX_PROFILER
    linuxMappingsAndStorage();
    elfFrameHeader();
    elfStrippedGuest();
    elfSymbols();
    elfPlt();
    elfReloadSymbols();
    elfGuests();
    linuxCapture();
    linuxOtherThreads();
    linuxCaptureRetirement();
    linuxCpuClockPrefilter();
    linuxWaitAndStateCosts();
#endif
#if TC_TEST_WIN_PROFILER
    windowsCapture();
    windowsOtherThreads();
#endif
#if TC_TEST_LINUX_PROFILER || TC_TEST_MACH_PROFILER || TC_TEST_WIN_PROFILER
    knownDutyWorkers();
#endif
#if TC_TEST_MACH_PROFILER
    machResolution();
    machOtherThreads();
#endif
#if !(defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))) && !TC_TEST_LINUX_PROFILER && !TC_TEST_WIN_PROFILER
    check(!startProfiling() && !startProfiling(200, 10) && !isProfiling(), "unsupported platform returns false repeatedly");
#endif
    stopProfiling(); stopProfiling(); resetProfiling();
    const auto empty = getProfile();
    check(!empty.running && empty.samples == 0 && empty.functions.empty() && empty.edges.empty() && empty.nodes.empty() && empty.classes.empty(),
          "stop/reset/read empty session");
    return failures ? 1 : 0;
}

#else
namespace {
static_assert(std::is_empty_v<tc::internal::ProfileScope>);
}
TC_CORE_TEST_MAIN() {
    using namespace tc;
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
        failures += !ok;
    };
#if defined(__linux__)
    naming_fixture::run(check);
#endif
    check(ProfileThread{}.cpuSeconds == 0, "compiled-out thread CPU field exists and defaults to zero");
    check(!isProfilingSupported(), "compiled-out build is unsupported");
    check(!startProfiling() && !startProfiling(200, 10), "compiled-out start returns false repeatedly");
    stopProfiling(); resetProfiling(); stopProfiling();
    check(!isProfiling(), "compiled-out build never runs");
    for (double seconds : {0.0, 10.0}) {
        const auto p = getProfile(seconds);
        check(!p.running && p.seconds == 0 && p.samples == 0 && p.dropped == 0 && p.truncated == 0 && p.unattributed == 0 &&
            p.functions.empty() && p.edges.empty() && p.nodes.empty() && p.classes.empty(), "compiled-out profile is empty");
    }
    mcp::setToolLevel(mcp::ToolLevel::Control);
    auto& server = mcp::internal::Server::instance();
    for (const char* action : {"read", "start", "stop", "reset"}) {
        auto reply = json::parse(server.processMessage(json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
            {"params", {{"name", "tc_get_profile"}, {"arguments", {{"action", action}}}}}}.dump()));
        const auto result = json::parse(reply["result"]["content"][0]["text"].get<std::string>());
        check(reply["result"].value("isError", false) && result["status"] == "error" &&
            result["supported"] == false && result["running"] == false &&
            result["message"].get<std::string>().find("RelWithDebInfo (or Debug)") != std::string::npos,
            "compiled-out tc_get_profile keeps unsupported error shape and build reason");
    }
    return failures ? 1 : 0;
}
#endif // TC_PROFILER
