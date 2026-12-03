#include <TrussC.h>
#include "tc/utils/internal/tcProfilerInternal.h"
#include "../../common/tcCoreTest.h"
#include <cstdio>
#include <stdexcept>

namespace {
using namespace tc;
using namespace tc::internal;
int failures = 0;
void check(bool ok, const char* description) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", description);
    if (!ok) ++failures;
}
ProfileSymbols symbols;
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
#if defined(__APPLE__) && TARGET_OS_OSX && (defined(__aarch64__) || defined(__x86_64__))
    check(read["status"] == "ok" && read["supported"] == true && read["schemaVersion"] == 1 &&
          read["functions"].is_array() && read["nodes"].is_array() && read["classes"].is_array(),
          "MCP default read returns PR1 snapshot lists");
#else
    check(read["status"] == "error" && read["supported"] == false && read["running"] == false,
          "MCP unsupported platform reports capability/state");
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
    entries.push_front(death); // Simulates main-thread retirement preceding pending worker append.
    result = aggregateProfile(entries, symbols, 0, 7);
    check(result.nodes.size() == 2 && result.classes[0].samples == 4 && result.classes[0].instances == 2,
          "dead instance folds into class even when death is outside selected subwindow");
    result = aggregateProfile(entries, symbols, 4, 7);
    check(result.samples == 3 && result.nodes.size() == 1 && result.classes[1].samples == 1,
          "trailing query selects samples without reviving dead instances");
    expireProfileSamples(entries, 6);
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
} // namespace

TC_CORE_TEST_MAIN() {
    scopes();
    treeDispatch();
    frameWalking();
    mcpTool();
    cachingAndOrder();
    aggregation();
#if !defined(__APPLE__) || defined(__EMSCRIPTEN__)
    check(!startProfiling() && !startProfiling(200, 10) && !isProfiling(), "unsupported platform returns false repeatedly");
#endif
    stopProfiling(); stopProfiling(); resetProfiling();
    const auto empty = getProfile();
    check(!empty.running && empty.samples == 0 && empty.functions.empty() && empty.nodes.empty() && empty.classes.empty(),
          "stop/reset/read empty session");
    return failures ? 1 : 0;
}
