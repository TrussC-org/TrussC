#include <TrussC.h>
#include "tc/utils/internal/tcProfilerInternal.h"
#include "../../common/tcCoreTest.h"
#include <cstdio>
#include <cmath>
#include <stdexcept>

#if (defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__) && (defined(__aarch64__) || defined(__x86_64__)))
#define TC_TEST_LINUX_PROFILER 1
#include <cerrno>
#include <cstring>
#include <dlfcn.h>
#include <elf.h>
#include <filesystem>
#include <bit>
#include <csignal>
#include <poll.h>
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

namespace {
using namespace tc;
using namespace tc::internal;
int failures = 0;
void check(bool ok, const char* description) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", description);
    if (!ok) ++failures;
}
ProfileSymbols symbols;
void measurementStats() {
    std::deque<ProfileSample> samples;
    check(profileSampleStorageBytes(samples) == 0, "empty sample storage is zero");
    samples.resize(3);
    samples[0].frames = {1, 2};
    samples[1].frames.reserve(9);
    samples[1].frames.push_back(3);
    size_t frameCapacity = 0;
    for (const auto& entry : samples) frameCapacity += entry.frames.capacity();
    check(profileSampleStorageBytes(samples) == 3 * sizeof(ProfileSample) + frameCapacity * sizeof(size_t),
        "sample bytes include frame capacity, including unused reserved slots");
    samples[1].frames.clear();
    check(profileSampleStorageBytes(samples) == 3 * sizeof(ProfileSample) + frameCapacity * sizeof(size_t),
        "cleared frame storage retains its capacity bytes");
    samples.pop_back();
    check(profileSampleStorageBytes(samples) == 2 * sizeof(ProfileSample) + frameCapacity * sizeof(size_t),
        "sample bytes exclude removed deque elements");
    ProfileStats stats{7, 123, 40, 1000, 2000, 10};
    stats = {};
    check(stats.suspends == 0 && stats.totalSuspendNs == 0 && stats.maxSuspendNs == 0 &&
        stats.retainedSampleBytes == 0 && stats.symbolBytes == 0 && stats.retainedSamples == 0,
        "session stats reset all counters and storage fields");
    resetProfiling();
    const auto reset = getProfileStats();
    check(reset.suspends == 0 && reset.totalSuspendNs == 0 && reset.maxSuspendNs == 0 &&
        reset.retainedSampleBytes == 0 && reset.retainedSamples == 0, "profiler reset clears measurement stats");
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
ProfileSample sample(double time, uint64_t id, const char* type, ProfilePhase phase) {
    ProfileSample entry;
    entry.time = time; entry.id = id; entry.type = ProfileSymbols::noType;
    // Synthetic classes have independent names, unlike the real RTTI cache.
    if (*type) { entry.type = symbols.types.size(); symbols.types.push_back(type); }
    entry.phase = phase;
    auto resolve = [](uintptr_t pc) { return ProfileFunction{pc == 100 ? "leaf" : "parent", "app", pc, 0, 0}; };
    entry.frames = {symbols.function(100, false, resolve), symbols.function(200, false, resolve), symbols.function(100, false, resolve)};
    return entry;
}
void scopes() {
    const auto* original = currentProfileScope().load();
    {
        ProfileScope outer(0, &typeid(Node), ProfilePhase::Update);
        check(currentProfileScope().load() == &outer, "ID zero scope published while disabled");
        try {
            ProfileScope inner(42, &typeid(App), ProfilePhase::Draw);
            check(inner.prev == &outer && currentProfileScope().load() == &inner, "nested override");
            throw std::runtime_error("restore");
        } catch (const std::runtime_error&) {}
        check(currentProfileScope().load() == &outer, "exception restores outer scope");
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
    ProfileSample entry;
    auto resolve = [](uintptr_t pc) { return ProfileFunction{"fn", "app", pc, 0, 0}; };
    for (size_t i = 0; i < stack.count; ++i)
        entry.frames.push_back(cache.function(stack.addresses[i], i != 0, resolve));
    dropProfileLinkRegister(entry, stack, cache);
    const auto out = aggregateProfile({entry}, cache, 0, 1);
    check(out.functions.size() == 3 && out.functions[0].self == 1 &&
          out.functions[2].address == 0x12ff && out.functions[2].self == 0 && out.functions[2].total == 1,
          "inserted LR contributes leaf samples to the caller total via pc minus one");

    // Walk -> return-PC adjustment -> function starts -> LR filtering -> aggregation,
    // matching the production path after resume. Different cache indices can
    // still share a function start.
    const std::array<uintptr_t, 3> starts{0x1100, 0x1200, 0x1300};
    auto symbolizeStack = [&](const ProfileStack& raw) {
        ProfileSample s;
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
        const auto filtered = aggregateProfile({entry, entry, entry}, cache, 0, 1);
        check(entry.frames.size() == 2 && filtered.functions.size() == 2 &&
              filtered.functions[0].address == 0x1100 && filtered.functions[0].self == 3 &&
              filtered.functions[0].total == 3 && filtered.edges.size() == 1 &&
              filtered.edges[0].callerAddress == 0x1200 && filtered.edges[0].calleeAddress == 0x1100 &&
              filtered.edges[0].samples == 3,
              "same-function LR is dropped without changing self count or the next FP caller edge");
    }
    stack = capture(0x1304, begin);
    entry = symbolizeStack(stack);
    const auto leaf = aggregateProfile({entry}, cache, 0, 1);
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
    const auto recursion = aggregateProfile({entry, entry, entry}, cache, 0, 1);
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
    ProfileSample one, two;
    one.frames = {cache.function(0x108c, false, resolve)};
    two.frames = {cache.function(0x10ac, false, resolve)};
    const auto out = aggregateProfile({one, two}, cache, 0, 1);
    check(out.functions.size() == 1 && out.functions[0].self == 2 && out.functions[0].total == 2,
          "missing-table fallback never produces per-PC rows");
    const auto unnamed = [&](uintptr_t pc) { return nameProfileFunction(pc, module, 0x1000, "", 0, false); };
    cache = {};
    one.frames = {cache.function(0x108c, false, unnamed)};
    two.frames = {cache.function(0x10ac, false, unnamed)};
    check(aggregateProfile({one, two}, cache, 0, 1).functions.size() == 1,
          "unnamed fallback never produces per-PC rows");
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
        ProfileSample s;
        s.frames = {cache.function(pc, caller, resolve)};
        return s;
    };
    auto a = entry(0x1114), b = entry(0x1128), c = entry(0x1140, true);
    auto out = aggregateProfile({a, b, c}, cache, 0, 1);
    check(out.functions.size() == 1 && out.functions[0].self == 3 && out.functions[0].total == 3,
          "several PCs in one function aggregate to one row, including adjusted return PCs");
    auto d = entry(0x1140), e = entry(0x117f);
    // A libm leaf and multiple/recursive PCs in its caller count once in total.
    d.frames.push_back(a.frames[0]); d.frames.push_back(b.frames[0]);
    out = aggregateProfile({a, b, c, d, e}, cache, 0, 1);
    check(out.functions.size() == 2 && out.functions[0].address == 0x1100 && out.functions[0].self == 3 &&
          out.functions[0].total == 4 && out.functions[1].address == 0x1140 && out.functions[1].self == 2,
          "two adjacent functions retain two rows; one caller row includes leaf samples only once");

    const auto rejected = [&](std::span<const uint8_t> data, uint64_t fileOffset, uint64_t offset,
                              uint64_t size, uintptr_t begin = 0x1000, uintptr_t end = 0x1200) {
        const auto table = parseProfileFunctionStarts(data, fileOffset, offset, size, begin, end);
        ProfileSymbols fallback;
        auto name = [&](uintptr_t pc) { return nameProfileFunction(pc, module, 0x1000, "sin", 0x1100, false, table); };
        ProfileSample x, y;
        x.frames = {fallback.function(0x1114, false, name)};
        y.frames = {fallback.function(0x1128, false, name)};
        const auto result = aggregateProfile({x, y}, fallback, 0, 1);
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
        ProfileSample entry;
        entry.time = 1;
        for (auto pc : pcs) entry.frames.push_back(cache.function(pc, !entry.frames.empty(), resolve));
        return entry;
    };
    auto chain = capture({0x310, 0x211, 0x111}); // Leaf-first: main -> a -> b.
    auto out = aggregateProfile({chain}, cache, 0, 2);
    check(out.edges.size() == 2 && out.edges[0].caller == "a" && out.edges[0].callee == "b" &&
          out.edges[1].caller == "main" && out.edges[1].callee == "a" &&
          out.edges[0].samples == 1 && out.edges[1].samples == 1,
          "chain produces caller-to-callee edges with one sample each");
    check(out.edges[0].callerAddress == 0x200 && out.edges[0].calleeAddress == 0x300 &&
          out.edges[1].callerAddress == 0x100,
          "edges reuse function-start keys and function row names");
    auto recursive = capture({0x210, 0x221, 0x231});
    out = aggregateProfile({recursive}, cache, 0, 2);
    check(out.edges.size() == 1 && out.edges[0].caller == "a" && out.edges[0].callee == "a" &&
          out.edges[0].samples == 1, "a -> a -> a counts its self-edge once per sample across distinct PCs");
    auto repeated = capture({0x310, 0x211, 0x311, 0x211});
    out = aggregateProfile({repeated, repeated}, cache, 0, 2);
    check(out.edges.size() == 2 && out.edges[0].samples == 2 && out.edges[1].samples == 2,
          "repeated non-self pair is deduplicated within each sample and counts two across samples");
    const int before = resolutions;
    out = aggregateProfile({chain, recursive, chain}, cache, 0, 2);
    check(out.edges.size() == 3 && out.edges[0].caller == "a" && out.edges[0].callee == "b" &&
          out.edges[1].caller == "main" && out.edges[2].callee == "a" &&
          out.edges[0].samples == 2 && out.edges[1].samples == 2 && out.edges[2].samples == 1,
          "edge sort uses samples descending before caller name");
    out = aggregateProfile({chain, recursive}, cache, 0, 2);
    check(out.edges[0].caller == "a" && out.edges[0].callee == "a" && out.edges[1].callee == "b" &&
          out.edges[2].caller == "main", "equal edge counts sort by caller then callee name");
    check(resolutions == before, "edge aggregation does not symbolize frames again");
    auto dropped = chain; dropped.dropped = true;
    auto retired = chain; retired.retired = true;
    auto expired = chain; expired.time = -1;
    check(aggregateProfile({dropped, retired, expired}, cache, 0, 2).edges.empty(),
          "edges exclude dropped, retirement and out-of-window records");
    ProfileSample empty;
    auto leaf = capture({0x310});
    check(aggregateProfile({empty, leaf}, cache, 0, 2).edges.empty(),
          "empty and single-frame samples have no edges");
}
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
            Json{{"topN", 1001}}, Json{{"topN", 1.5}}, Json{{"topN", "20"}}, Json{{"seconds", nullptr}}}) {
        const auto reply = content(args);
        check(reply["status"] == "error" && reply.contains("supported") && reply.contains("running"),
              "MCP rejects invalid fields before taking action and reports capability/state");
    }
    const auto read = content(Json::object());
#if (defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))) || TC_TEST_LINUX_PROFILER
    check(read["status"] == "ok" && read["supported"] == true && read["schemaVersion"] == 1 &&
          read["edges"].is_array() && read["functions"].is_array() && read["nodes"].is_array() && read["classes"].is_array(),
          "MCP default read returns PR1 snapshot lists");
#else
    check(read["status"] == "error" && read["supported"] == false && read["running"] == false,
          "MCP unsupported platform reports capability/state");
#endif
#if TC_TEST_LINUX_PROFILER
    const auto started = content(Json{{"action", "start"}});
    check(started["status"] == "ok" && started["supported"] == true && started["running"] == true,
        "MCP starts Linux profiling with unchanged defaults");
    const auto stopped = content(Json{{"action", "stop"}});
    check(stopped["status"] == "ok" && stopped["running"] == false, "MCP stops Linux profiling");
#endif
    mcp::setToolLevel(previous);
}
void cachingAndOrder() {
    ProfileSymbols cache;
    int resolutions = 0, demangles = 0;
    auto resolve = [&](uintptr_t lookup) { ++resolutions; return ProfileFunction{"fn", "app", lookup, 0, 0}; };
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
    symbols.functions.push_back({"third", "app", 300, 0, 0});
    symbols.functions.push_back({"busy", "app", 400, 0, 0});
    a.frames.push_back(extra); b.frames = {extra + 1, extra, a.frames[0]}; c.frames = b.frames;
    const auto out = aggregateProfile({a, b, c}, symbols, 0, 4);
    check(out.functions.size() == 4 && out.functions[0].address == 400 && out.functions[1].address == 100 &&
          out.functions[2].address == 300 && out.functions[3].address == 200,
          "functions sort by self descending with total descending for ties");
    check(out.nodes[0].id == 9 && out.nodes[0].samples == 2 && out.classes[0].type == "Z" && out.classes[0].samples == 2,
          "nodes and classes sort by samples descending");
}
void expiry() {
    ProfileSample death; death.time = 6; death.id = 42; death.retired = true;
    auto earlier = sample(5.9, 42, "Particle", ProfilePhase::Update);
    earlier.truncated = true;
    auto staleDeath = death; staleDeath.time = 5.9; staleDeath.id = 7;
    ProfileSample dropped; dropped.time = 6.2; dropped.dropped = true;
    auto staleDropped = dropped; staleDropped.time = 5.9;
    std::deque<ProfileSample> entries{
        sample(1, 42, "Particle", ProfilePhase::Setup), death, earlier, staleDeath, staleDropped,
        sample(6.1, 43, "Emitter", ProfilePhase::Draw), dropped,
        sample(7, 43, "Emitter", ProfilePhase::Update)};
    expireProfileSamples(entries, 6);
    check(entries.size() == 7 && entries.front().retired && entries.front().time == 6,
          "front expiry removes expired samples and retains the exact cutoff");
    check(entries[1].time == 5.9 && entries[2].retired && entries[3].dropped,
          "expiry stops at the first non-expired record, retaining older records behind it");
    const auto result = aggregateProfile(entries, symbols, 6, 6.5);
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
    std::deque<ProfileSample> entries{
        sample(1, 0, "Particle", ProfilePhase::Setup),
        sample(2, 0, "Particle", ProfilePhase::Update),
        sample(3, 42, "Particle", ProfilePhase::Draw),
        sample(4, 43, "Emitter", ProfilePhase::Cleanup),
        sample(5, 42, "Particle", ProfilePhase::Event)};
    entries[2].truncated = true;
    auto wait = sample(6, 0, "", ProfilePhase::GpuWait);
    entries.push_back(wait);
    ProfileSample dropped; dropped.time = 7; dropped.dropped = true;
    entries.push_back(dropped);
    auto result = aggregateProfile(entries, symbols, 0, 7);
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
    ProfileSample death; death.time = 8; death.id = 42; death.retired = true;
    entries.push_back(death);
    result = aggregateProfile(entries, symbols, 0, 7);
    check(result.nodes.size() == 2 && result.classes[0].samples == 4 && result.classes[0].instances == 2,
          "dead instance folds into class even when death is outside selected subwindow");
    result = aggregateProfile(entries, symbols, 4, 7);
    check(result.samples == 3 && result.nodes.size() == 1 && result.classes[1].samples == 1,
          "trailing query selects samples without reviving dead instances");
    expireProfileSamples(entries, 6);
    check(entries.size() == 3 && entries.front().time == 6,
          "window expiry removes the expired prefix before aggregation");
    result = aggregateProfile(entries, symbols, 6, 9);
    check(result.samples == 1 && result.dropped == 1 && result.nodes.empty() && result.classes.empty(),
          "window expiry removes instance and class rows at exact synthetic times");
    auto gpu = aggregateProfile({sample(1, 99, "App", ProfilePhase::GpuWait)}, symbols, 0, 2);
    check(gpu.nodes[0].byPhase[static_cast<size_t>(ProfilePhase::GpuWait)] == 1 &&
          gpu.classes[0].byPhase[static_cast<size_t>(ProfilePhase::GpuWait)] == 1,
          "GPU wait phase reaches instance and class results");
    auto idle = aggregateProfile({sample(1, 99, "App", ProfilePhase::None)}, symbols, 0, 2);
    check(idle.classes[0].byPhase[static_cast<size_t>(ProfilePhase::None)] == 1, "None phase indexes the final counter");
    expireProfileSamples(entries, 9);
    check(entries.empty(), "retirement records expire with the window");
}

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
        ProfileSample entry; entry.time = 1;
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
        const auto out = aggregateProfile({entry}, cache, 0, 2);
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
        const auto fallback = match ? ProfileFunction{match->name, "app", match->start, 0, 0} :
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

void elfGuests() {
    char directory[] = "/tmp/tc-profiler-elf-XXXXXX";
    if (!mkdtemp(directory)) { check(false, "create ELF guest temp directory"); return; }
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
    check(sigaction(signal, nullptr, &original) == 0 && original.sa_handler == SIG_DFL,
        "reserved signal initially has default disposition");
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
    check(!profile.nodes.empty() && profile.nodes[0].id == 123 &&
        profile.nodes[0].byPhase[static_cast<size_t>(ProfilePhase::Update)] > 0,
        "Linux capture copies scope ID, RTTI and phase");
    check(getProfileStats().suspends > 0, "Linux capture updates shared diagnostics");
    stopProfiling();
    profileElfBeforeReadForTest.store(nullptr);
    check(elfReadOnSampler.load() && elfReadStoreAvailable.load(),
        "cold ELF parse runs on the sampler while another thread can read the profile store");
    sigaction(signal, nullptr, &restored);
    check(restored.sa_handler == original.sa_handler &&
        (restored.sa_flags & (SA_SIGINFO | SA_RESTART)) == (original.sa_flags & (SA_SIGINFO | SA_RESTART)),
        "stop restores the previous signal action");
    sigaction(signal, &occupied, nullptr);
    syscall(SYS_tgkill, getpid(), getpid(), signal);
    check(straySignals == 1, "safe stray tgkill after stop reaches restored test handler");
    sigaction(signal, &original, nullptr);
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
    check(!sigismember(&pending, signal), "stop drains a delayed outstanding profiler signal");
    pthread_sigmask(SIG_SETMASK, &originalMask, nullptr);
    check(startProfiling(500, 10), "restart after an outstanding request succeeds");
    stopProfiling();
}
#endif
} // namespace

TC_CORE_TEST_MAIN() {
    measurementStats();
    samplingIntervals();
    scopes();
    treeDispatch();
    frameWalking();
    linkRegister();
    offsetNames();
    functionStarts();
    callEdges();
    mcpTool();
    cachingAndOrder();
    expiry();
    aggregation();
#if TC_TEST_LINUX_PROFILER
    elfFrameHeader();
    elfStrippedGuest();
    elfSymbols();
    elfGuests();
    linuxCapture();
#endif
#if !(defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))) && !TC_TEST_LINUX_PROFILER
    check(!startProfiling() && !startProfiling(200, 10) && !isProfiling(), "unsupported platform returns false repeatedly");
#endif
    stopProfiling(); stopProfiling(); resetProfiling();
    const auto empty = getProfile();
    check(!empty.running && empty.samples == 0 && empty.functions.empty() && empty.edges.empty() && empty.nodes.empty() && empty.classes.empty(),
          "stop/reset/read empty session");
    return failures ? 1 : 0;
}
