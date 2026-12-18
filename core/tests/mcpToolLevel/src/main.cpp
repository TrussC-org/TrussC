#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcWindowTest.h"
#include "tc/utils/internal/tcProfilerInternal.h"
#include "../../common/tcDisplayTest.h"
#include <cstdio>
#include <set>
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
#include <X11/Xlib.h>
#endif

using namespace tc;

#if defined(TC_PROFILE_SNAPSHOT_PROBE) && TC_PROFILER
namespace {
const std::deque<tc::internal::ProfileSample>* profileProbeSamples = nullptr;
const tc::internal::ProfileSymbols* profileProbeSymbols = nullptr;
std::thread::id profileSnapshotThread;
int profileSnapshotCalls = 0;
}
// The asm labels give the linker names; C++ linkage avoids -Wreturn-type-c-linkage.
tc::internal::ProfileReadSnapshot realSnapshot(double, uint64_t, bool)
    asm("__real__ZN6trussc8internal15snapshotProfileEdmb");
tc::internal::ProfileReadSnapshot wrapSnapshot(double, uint64_t, bool)
    asm("__wrap__ZN6trussc8internal15snapshotProfileEdmb");
tc::internal::ProfileReadSnapshot wrapSnapshot(double seconds, uint64_t thread, bool lifecycle) {
    if (!profileProbeSamples) return realSnapshot(seconds, thread, lifecycle);
    profileSnapshotThread = std::this_thread::get_id();
    ++profileSnapshotCalls;
    auto snapshot = tc::internal::countProfileSamples(*profileProbeSamples, *profileProbeSymbols, 0, 1);
    if (lifecycle) tc::internal::appendProfileLifecycle(snapshot, snapshot, -1);
    snapshot.profile.sampleHz = 1000;
    return snapshot;
}
#endif

namespace {
int failures = 0;
void check(const char* name, bool ok) {
    std::printf("%-64s %s\n", name, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}

json request(const std::string& method, const json& params = json::object()) {
    return json::parse(mcp::internal::Server::instance().processMessage(
        json{{"jsonrpc", "2.0"}, {"id", "level-test"}, {"method", method},
             {"params", params}}.dump()));
}
std::set<std::string> listed() {
    std::set<std::string> names;
    const auto reply = request("tools/list");
    for (const auto& entry : reply["result"]["tools"])
        names.insert(entry["name"].get<std::string>());
    return names;
}
json call(const std::string& name) {
    return request("tools/call", {{"name", name}, {"arguments", json::object()}});
}
bool callable(const std::string& name) {
    const auto reply = call(name);
    return reply.contains("result") && !reply["result"].value("isError", false);
}

#if TC_PROFILER
void profileSerialization() {
    tc::internal::ProfileSymbols symbols;
    symbols.functions = {{"b", {}, "app", 0x30}, {"a", {}, "app", 0x2a}, {"main", {}, "app", 0x10}};
    tc::internal::ProfileCapturedSample chain, recursion;
    symbols.types = {"PhaseProbe"};
    chain.scoped = true; chain.type = 0; chain.id = 123;
    chain.phase = ProfilePhase::Event;
    chain.frames = {0, 1, 2};
    recursion.frames = {1, 1, 1};
    tc::internal::ProfileStacks stacks;
    std::deque<tc::internal::ProfileSample> samples;
    for (auto entry : {chain, chain, recursion})
        tc::internal::storeProfileSample(samples, stacks, std::move(entry));
    const auto profile = tc::internal::aggregateProfile(samples, symbols, 0, 1);
    // The tool uses this exact serializer after platform/action validation.
    const auto all = tc::internal::profileToJson(profile, true, 20);
    check("profile new fields reach MCP", all["waitSamples"] == 0 && all["functions"][0]["wait"] == false && all["functions"][0]["own"] == 0);
    const json expected = json::array({
        {{"caller", "a"}, {"callerShort", "a"}, {"callerAddress", "0x2a"}, {"callee", "b"}, {"calleeShort", "b"}, {"calleeAddress", "0x30"}, {"samples", 2}},
        {{"caller", "main"}, {"callerShort", "main"}, {"callerAddress", "0x10"}, {"callee", "a"}, {"calleeShort", "a"}, {"calleeAddress", "0x2a"}, {"samples", 2}},
        {{"caller", "a"}, {"callerShort", "a"}, {"callerAddress", "0x2a"}, {"callee", "a"}, {"calleeShort", "a"}, {"calleeAddress", "0x2a"}, {"samples", 1}}});
    check("profile edges have names, hex addresses, sample counts and sorted order", all["edges"] == expected);
    check("profile unattributed agrees with C++ snapshot", profile.unattributed == 1 && all["unattributed"] == profile.unattributed);
    const size_t phaseCount = static_cast<size_t>(ProfilePhase::Count);
    check("profile JSON Node/class phase lengths follow enum count",
        profile.nodes[0].byPhase.size() == phaseCount && profile.classes[0].byPhase.size() == phaseCount &&
        all["nodes"][0]["byPhase"].size() == phaseCount && all["classes"][0]["byPhase"].size() == phaseCount &&
        all["nodes"][0]["byPhase"][static_cast<size_t>(ProfilePhase::Event)] == 2);
    check("profile response keeps schemaVersion 1", all["schemaVersion"] == 1 && all["status"] == "ok");
    for (int top : {1, 2, 3, 1000}) {
        const auto limited = tc::internal::profileToJson(profile, true, top);
        check("profile topN limits sorted edges and functions independently",
            limited["edges"].size() == std::min(size_t(top), profile.edges.size()) &&
            limited["functions"].size() == std::min(size_t(top), profile.functions.size()) &&
            limited["edges"][0] == expected[0]);
    }
    Profile threadFields;
    threadFields.threads = {{17, "live", 3, false, {}, 1.25, true}, {18, "exited", 2, false, {}, 0.5, false}};
    const auto serialized = tc::internal::profileToJson(threadFields, true, 20);
    for (size_t i = 0; i < threadFields.threads.size(); ++i)
        check("MCP preserves live/exited thread CPU seconds and alive", serialized["threads"][i]["cpuSeconds"] == threadFields.threads[i].cpuSeconds &&
            serialized["threads"][i]["alive"] == threadFields.threads[i].alive);
    check("empty profile serializes an edges array",
        tc::internal::profileToJson(Profile{}, true, 20)["edges"] == json::array());
}

void profileThreadSelection() {
    if (!isProfilingSupported()) return;
    using namespace tc::internal;
    const auto previous = mcp::getToolLevel();
    mcp::setToolLevel(mcp::ToolLevel::Control);
    auto read = [](json args) {
        const auto response = request("tools/call", {{"name", "tc_get_profile"}, {"arguments", args}});
        return json::parse(response["result"]["content"][0]["text"].get<std::string>());
    };
    check("MCP thread run starts", startProfiling(100, 10));
    const std::string odd = std::string("odd\"\n\t\x01") + char(0xff);
    const auto worker = registerProfileThread(811, 1, odd);
    const auto other = registerProfileThread(812, 1, "other");
    const std::vector<ProfileFunction> functions{{"worker-leaf", {}, "test", 0x101}, {"worker-root", {}, "test", 0x102},
        {"other-leaf", {}, "test", 0x201}};
    ProfileCapturedSample sample;
    sample.time = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    sample.frames = {0, 1}; sample.scoped = true; sample.type = 0; sample.id = 4; sample.phase = ProfilePhase::Draw;
    appendProfileThreadSample(worker, sample, functions);
    sample.frames = {2}; appendProfileThreadSample(other, sample, functions);
    for (const auto& bad : {json(17), json(1.5), json(true), json(nullptr), json("audio"), json(""), json("0"),
            json("-1"), json("+1"), json(" 1"), json("1x"), json("18446744073709551616"), json("18446744073709551615")}) {
        const auto response = read({{"action", "stop"}, {"thread", bad}});
        check("invalid thread is rejected before stop side effect", response["status"] == "error" && response["running"] == true && isProfiling());
    }
    for (const char* action : {"start", "reset"}) {
        const auto response = read({{"action", action}, {"thread", std::to_string(worker)}});
        check("thread rejected on start/reset without clearing counts", response["status"] == "error" && isProfiling() && getProfile(0, worker).samples == 1);
    }
    const auto findThread = [](const json& result, uint64_t id) -> const json& {
        const auto& rows = result["threads"];
        return *std::find_if(rows.begin(), rows.end(), [=](const auto& row) {
            return row["id"] == std::to_string(id);
        });
    };
    const auto response = read({{"thread", std::to_string(worker)}, {"tree", true}, {"treeMinSamples", 1}, {"topN", 1}});
    check("MCP selected worker has functions/tree and empty main attribution", response["status"] == "ok" && response["samples"] == 1 &&
        response["unattributed"] == 1 && response["functions"][0]["name"] == "worker-leaf" && !response["callTree"].empty() &&
        response["nodes"].empty() && response["classes"].empty() && response["edges"].empty());
    check("MCP complete thread list ignores topN, main first then IDs", response["threads"].size() >= 3 &&
        response["threads"][0]["main"] == true && findThread(response, worker)["id"] == std::to_string(worker) &&
        findThread(response, other)["id"] == std::to_string(other) && findThread(response, worker)["samples"] == 1 &&
        std::is_sorted(response["threads"].begin(), response["threads"].end(), [](const auto& a, const auto& b) {
            return std::stoull(a["id"].template get<std::string>()) < std::stoull(b["id"].template get<std::string>());
        }));
    check("MCP entry belongs to every row independently of selection", findThread(response, worker)["entry"] == "worker-root" && findThread(response, other)["entry"] == "other-leaf");
    check("OS thread labels escape controls and replace invalid UTF-8", findThread(response, worker)["name"] == std::string("odd\"\n\t\x01\xef\xbf\xbd") &&
        json::parse(response.dump()) == response);
    const auto stopped = read({{"action", "stop"}, {"thread", std::to_string(other)}});
    const auto cpp = tc::getProfile();
    for (const auto& row : cpp.threads) {
        const auto& jsonRow = findThread(stopped, row.id);
        check("MCP thread CPU seconds and liveness match C++", jsonRow.contains("cpuSeconds") && jsonRow.contains("alive") &&
            jsonRow["cpuSeconds"] == row.cpuSeconds && jsonRow["alive"] == row.alive);
    }
    check("valid stop freezes selected thread and returns entire list", stopped["status"] == "ok" && stopped["running"] == false &&
        stopped["threads"].size() >= response["threads"].size() && stopped["functions"][0]["name"] == "other-leaf");
    {
        tcCoreTest::WindowFixture receiver;
        auto* target = &WindowRequestAccess::context(*receiver.window);
        target->fbWidth = target->fbHeight = 64;
        auto promise = std::make_shared<std::promise<mcp::internal::ReplyThunk>>();
        auto future = promise->get_future();
        const auto body = json{{"jsonrpc", "2.0"}, {"id", "selected-stages"}, {"method", "tools/call"},
            {"params", {{"name", "tc_get_profile"}, {"arguments", {{"thread", std::to_string(worker)}, {"tree", true}, {"treeMinSamples", 1}}}}}}.dump();
        mcp::internal::getHttpChannel().send(mcp::McpRequest{body, promise});
        mcp::processHttpQueue();
        check("selected thread read waits for deferred main stage", future.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
        mcp::internal::drainDeferredResponses(target);
        resetProfiling();
        auto thunk = future.get();
        auto finished = std::async(std::launch::async, [thunk = std::move(thunk)] { return json::parse(thunk()); });
        const auto envelope = finished.get();
        const auto selected = json::parse(envelope["result"]["content"][0]["text"].get<std::string>());
        check("selected deferred tree and thread list survive reset", selected["samples"] == 1 && selected["threads"].size() == stopped["threads"].size() &&
            selected["functions"][0]["name"] == "worker-leaf" && selected["edges"].empty() && !selected["callTree"].empty());
        mcp::internal::resetDeferralState();
    }
    check("MCP thread replacement starts", startProfiling(100, 10));
    const auto stale = read({{"action", "stop"}, {"thread", std::to_string(worker)}});
    check("MCP stale thread rejects stop and leaves new run active", stale["status"] == "error" && stale["running"] == true && isProfiling());
    stopProfiling();
    const auto main = read(json::object());
#if (defined(__APPLE__) && TARGET_OS_OSX) || defined(__linux__) || \
    (defined(_WIN32) && defined(_MSC_VER) && defined(_M_X64) && !defined(_M_ARM64EC))
    check("MCP default read lists main first", !main["threads"].empty() && main["threads"][0]["main"] == true);
#else
    check("MCP default read lists only main in production", main["threads"].size() == 1 && main["threads"][0]["main"] == true);
    check("MCP capture remains main only without an all-thread sampler", response["threads"].size() == 3);
#endif
    mcp::setToolLevel(previous);
}

void profileToolStages() {
#if defined(TC_PROFILE_SNAPSHOT_PROBE) && TC_PROFILER
    using namespace tc::internal;
    const auto previous = mcp::getToolLevel();
    mcp::setToolLevel(mcp::ToolLevel::Control);
    mcp::internal::resetHttpChannel();
    ProfileSymbols symbols;
    ProfileStacks stacks;
    std::deque<ProfileSample> samples;
    auto populate = [&] {
        symbols.functions = {{"b", {}, "app", 0x30}, {"a", {}, "app", 0x2a}, {"main", {}, "app", 0x10}};
        for (auto frames : {std::vector<size_t>{0, 1, 2}, {0, 1, 2}, {1, 1, 1}}) {
            ProfileCapturedSample sample; sample.frames = std::move(frames);
            sample.phase = ProfilePhase::Draw;
            storeProfileSample(samples, stacks, std::move(sample));
        }
    };
    populate();
    profileProbeSamples = &samples;
    profileProbeSymbols = &symbols;
    auto snapshot = countProfileSamples(samples, symbols, 0, 1);
    appendProfileLifecycle(snapshot, snapshot, -1);
    auto expected = profileSnapshotToJson(snapshot, true, 20, false, 1);
    check("profile stage fixture includes unpruned Draw lifecycle stacks",
        expected["lifecycleClasses"].size() == 1 && expected["lifecycleClasses"][0]["byPhase"][2] == 3);
    expected["sampleHz"] = 1000.0;
    const auto lifecycleFlat = expected.dump();
    expected.erase("lifecycleClasses");
    const auto flat = expected.dump();
    expected["callTree"] = profileCallTree(samples, symbols, 0, 1, 1);
    const auto tree = expected.dump();
    expected["lifecycleClasses"] = profileSnapshotToJson(snapshot, true, 20, false, 1)["lifecycleClasses"];
    const auto lifecycleTree = expected.dump();
    auto reference = [&](bool includeTree, int lifecycle) -> const std::string& {
        return lifecycle == 1 ? (includeTree ? lifecycleTree : lifecycleFlat) : (includeTree ? tree : flat);
    };
    auto enqueue = [](json args) {
        auto promise = std::make_shared<std::promise<mcp::internal::ReplyThunk>>();
        auto future = promise->get_future();
        const auto body = json{{"jsonrpc", "2.0"}, {"id", "profile-stages"}, {"method", "tools/call"},
            {"params", {{"name", "tc_get_profile"}, {"arguments", args}}}}.dump();
        mcp::internal::getHttpChannel().send(mcp::McpRequest{body, promise});
        mcp::processHttpQueue();
        return future;
    };
    auto content = [](mcp::internal::ReplyThunk reply) {
        const auto envelope = json::parse(reply());
        return envelope["result"]["content"][0]["text"].get<std::string>();
    };
    // -1 omits lifecycle; 0/1 explicitly disable/enable the extra pass.
    for (const char* action : {"read", "stop"}) for (bool includeTree : {false, true}) for (int lifecycle : {-1, 0, 1}) {
        json args = {{"action", action}, {"tree", includeTree}, {"treeMinSamples", 1}};
        if (lifecycle >= 0) args["lifecycle"] = bool(lifecycle);
        auto fallback = enqueue(args);
        check("headless profile read/stop completes synchronously", fallback.wait_for(std::chrono::seconds(0)) == std::future_status::ready);
        check("headless tool profile matches synthetic reference bytes", content(fallback.get()) == reference(includeTree, lifecycle));
    }
    {
        auto headlessOwner = std::make_shared<AppOwner>();
        AppOwnerScope scope(headlessOwner);
        auto headless = enqueue(json::object());
        check("headless App owner uses synchronous profile fallback", content(headless.get()) == flat);
    }
    {
        tcCoreTest::WindowFixture receiver;
        auto* target = &WindowRequestAccess::context(*receiver.window);
        target->fbWidth = target->fbHeight = 64;
        auto invalid = enqueue({{"tree", "yes"}});
        const auto error = json::parse(content(invalid.get()));
        check("profile validation error is unchanged and never deferred", error["status"] == "error" &&
            error["message"] == "tree must be a boolean" && error["supported"] == true && error["running"] == false);
        auto badLifecycle = enqueue({{"lifecycle", "yes"}});
        check("lifecycle requires a boolean", json::parse(content(badLifecycle.get()))["status"] == "error");
        for (const char* action : {"start", "reset"}) {
            auto invalidAction = enqueue({{"action", action}, {"lifecycle", true}});
            check("lifecycle rejected on start/reset", json::parse(content(invalidAction.get()))["status"] == "error");
        }
        for (bool includeTree : {false, true}) for (int lifecycle : {-1, 0, 1}) {
            const int before = profileSnapshotCalls;
            json args = {{"tree", includeTree}, {"treeMinSamples", 1}};
            if (lifecycle >= 0) args["lifecycle"] = bool(lifecycle);
            auto read = enqueue(args);
            args["action"] = "stop";
            auto stop = enqueue(args);
            check("overlapping profile read/stop wait for afterFrame snapshot", profileSnapshotCalls == before &&
                read.wait_for(std::chrono::seconds(0)) == std::future_status::timeout &&
                stop.wait_for(std::chrono::seconds(0)) == std::future_status::timeout);
            mcp::internal::drainDeferredResponses(target);
            check("profile main stages copy on the dispatch thread", profileSnapshotCalls == before + 2 &&
                profileSnapshotThread == std::this_thread::get_id());
            // Destroy both synthetic and real state after the main stage. The
            // worker must retain every path/name/count without consulting either.
            clearProfileSamples(samples, stacks);
            symbols = {};
            resetProfiling();
            auto first = std::async(std::launch::async, content, read.get());
            auto second = std::async(std::launch::async, content, stop.get());
            check("deferred worker replies own their snapshot across reset and overlap",
                first.get() == reference(includeTree, lifecycle) && second.get() == reference(includeTree, lifecycle));
            populate();
        }
        target->fbWidth = 0;
        auto unavailable = enqueue(json::object());
        check("non-presenting window uses synchronous profile fallback", content(unavailable.get()) == flat);
        target->fbWidth = 64;
        WindowRequestAccess::binding(*receiver.window).metadata.hidden = true;
        auto hidden = enqueue(json::object());
        check("hidden window uses synchronous profile fallback", content(hidden.get()) == flat);
        WindowRequestAccess::binding(*receiver.window).metadata.hidden = false;
        // Unowned ambiguous windows retain the same synchronous fallback.
        tcCoreTest::WindowFixture peer(102);
        auto ambiguous = enqueue(json::object());
        check("ambiguous unowned windows use synchronous profile fallback", content(ambiguous.get()) == flat);
    }
    profileProbeSamples = nullptr;
    profileProbeSymbols = nullptr;
    mcp::internal::resetDeferralState();
    mcp::setToolLevel(previous);
#endif
}
#endif // TC_PROFILER


void logs() {
    const auto consoleLevel = getLogger().getConsoleLogLevel();
    setConsoleLogLevel(LogLevel::Silent);
    mcp::internal::startLogCapture();
    auto read = [](json args = json::object()) {
        const auto reply = request("tools/call", {{"name", "tc_get_logs"}, {"arguments", args}});
        return json::parse(reply["result"]["content"][0]["text"].get<std::string>());
    };
    for (int i = 0; i < 2005; ++i) logNotice(i < 5 ? "Evicted" : i == 5 ? "Oldest" : "Ring") << i;
    check("log default last is 50", read()["entries"].size() == 50);
    auto result = read({{"last", 500}});
    check("log ring wraps at 2000 and counts dropped entries", result["dropped"] == 5 &&
          result["lastSeq"] == 2005 && result["entries"].size() == 500 &&
          result["entries"].front()["seq"] == 1506);
    check("log ring retains exactly the newest 2000 entries",
          read({{"module", "Evicted"}})["entries"].empty() &&
          read({{"module", "Oldest"}})["entries"].size() == 1);
    const auto wrapped = read({{"contains", "Ring"}, {"since", 0}, {"last", 500}, {"context", 20}});
    check("last limits matching lines, context may add older lines", wrapped["entries"].size() == 520);
    mcp::internal::stopLogCapture();
    logError("Absent") << "not captured";
    check("stopped log capture releases ring", read()["entries"].empty() && read()["lastSeq"] == 0);
    mcp::internal::startLogCapture();
    logVerbose("Shader") << "before";
    logError("Shader") << "Compile FAILED";
    logNotice("Other") << "middle";
    logWarning("Shader") << "missing file";
    logVerbose("Other") << "after";
    check("default log level excludes verbose", read()["entries"].size() == 3);
    check("error minimum filters warnings", read({{"level", "error"}})["entries"].size() == 1);
    check("warning minimum includes errors", read({{"level", "warning"}})["entries"].size() == 2);
    check("verbose minimum includes all lines", read({{"level", "verbose"}})["entries"].size() == 5);
    check("module filter is exact", read({{"module", "shader"}})["entries"].empty() &&
          read({{"module", "Shader"}})["entries"].size() == 2);
    check("contains searches module and message without case", read({{"contains", "sHaDeR"}})["entries"].size() == 2 &&
          read({{"contains", "fAiLeD"}})["entries"].size() == 1 &&
          read({{"contains", ".*"}})["entries"].empty());
    result = read({{"module", "Shader"}, {"level", "warning"}, {"context", 1}});
    check("overlapping context merges without duplicates", result["entries"].size() == 5 &&
          result["entries"][0]["context"] == true && result["entries"][1]["context"] == false &&
          result["entries"][2]["context"] == true && result["entries"][3]["context"] == false);
    check("last selects newest matching lines", read({{"last", 1}})["entries"][0]["seq"] == 4);
    const auto cursor = read()["lastSeq"];
    logError("Shader") << "new";
    result = read({{"since", cursor}, {"context", 20}});
    check("since pages strictly after cursor including context", result["entries"].size() == 1 &&
          result["entries"][0]["seq"] == 6 && read({{"since", result["lastSeq"]}})["entries"].empty());
    result = read({{"since", uint64_t(9223372036854775808ULL)}});
    check("unsigned since above INT64_MAX returns no entries without error",
          result.contains("entries") && result["entries"].empty() && !result.contains("status"));
    for (auto args : {json{{"last", 501}}, json{{"last", 0}}, json{{"context", 21}},
                      json{{"context", -1}}, json{{"level", "fatal"}}, json{{"since", -1}},
                      json{{"last", uint64_t(4294967297)}}, json{{"context", 1.5}},
                      json{{"since", 1.5}}, json{{"last", "50"}}}) {
        const auto reply = request("tools/call", {{"name", "tc_get_logs"}, {"arguments", args}});
        check("invalid log limits return tool errors", reply["result"].value("isError", false));
    }
    logError("Tail") << std::string(5000, 'a') << "searchable tail";
    result = read({{"contains", "searchable tail"}});
    check("log search uses full messages before reply truncation", result["entries"].size() == 1 &&
          result["entries"][0]["message"].get<std::string>().size() == 4096);
    const std::string large(10000, '\x01');
    const auto beforeLarge = read()["lastSeq"].get<uint64_t>();
    for (int i = 0; i < 100; ++i) logError("Large") << large;
    result = read({{"last", 500}});
    const auto reply = request("tools/call", {{"name", "tc_get_logs"}, {"arguments", {{"last", 500}}}});
    check("log reply is bounded after nested JSON escaping", reply.dump().size() < 256 * 1024 + 1024 &&
          result["entries"].size() < 100 && result["entries"].back()["message"].get<std::string>().size() == 4096);
    std::set<uint64_t> returned;
    for (const auto& entry : result["entries"]) returned.insert(entry["seq"].get<uint64_t>());
    bool cursorRetainsMatches = returned.count(beforeLarge + 100) != 0;
    for (uint64_t seq = beforeLarge + 1; seq <= beforeLarge + 100; ++seq)
        if (!returned.count(seq)) cursorRetainsMatches &= result["lastSeq"].get<uint64_t>() < seq;
    check("clipped reply keeps newest matches and cursor does not skip omitted matches", cursorRetainsMatches);
    logError("UTF8") << std::string(4095, 'a') << "日本語";
    check("message truncation preserves UTF-8", read({{"last", 1}})["entries"][0]["message"].get<std::string>().size() == 4095);
    logError("UTF8") << std::string(4093, 'a') << "😀";
    check("four-byte UTF-8 truncation does not fabricate a replacement character",
          read({{"last", 1}})["entries"][0]["message"].get<std::string>() == std::string(4093, 'a'));
    logError("Bytes") << std::string(4096, '\xff');
    check("invalid log bytes follow MCP replacement within the message bound",
          read({{"last", 1}})["entries"][0]["message"].get<std::string>().size() <= 4096);
    mcp::internal::stopLogCapture();
    mcp::internal::startLogCapture();
    logError("Shader") << "Compile FAILED";
    for (int i = 0; i < 20; ++i) logVerbose("Worker") << std::string(4096, '\\');
    result = read({{"level", "error"}, {"module", "Shader"}, {"context", 20}, {"last", 1}});
    bool contextOrdered = true;
    for (size_t i = 1; i < result["entries"].size(); ++i)
        contextOrdered &= result["entries"][i - 1]["seq"].get<uint64_t>() < result["entries"][i]["seq"].get<uint64_t>();
    check("reply clipping reserves room for the match before verbose context",
          !result["entries"].empty() && result["entries"][0]["message"] == "Compile FAILED" &&
          result["entries"][0]["context"] == false && result["entries"].size() > 1 &&
          result["entries"].size() < 21 && contextOrdered && result["entries"].back()["seq"] == 21);
#ifndef __EMSCRIPTEN__
    // Web builds have no pthreads.
    mcp::internal::stopLogCapture();
    mcp::internal::startLogCapture();
    auto emit = [] { for (int i = 0; i < 100; ++i) logNotice("Worker") << i; };
    std::thread first(emit), second(emit);
    first.join();
    second.join();
    result = read({{"last", 500}});
    bool ordered = result["entries"].size() == 200;
    for (size_t i = 0; i < result["entries"].size(); ++i)
        ordered &= result["entries"][i]["seq"] == i + 1;
    check("log listener captures worker threads with unique ordered sequences", ordered);
#endif
    mcp::internal::stopLogCapture();
    setConsoleLogLevel(consoleLevel);
}

#ifndef __EMSCRIPTEN__
// Display-test modes exercise startup after the main App has run setup().
bool grantInSetup = false;
bool envSetupRan = false;
bool envUpdateRan = false;
mcp::ToolLevel expectedEnvGrant = mcp::ToolLevel::Public;
struct EnvGrantApp : App {
    void setup() override {
        envSetupRan = true;
        if (expectedEnvGrant == mcp::ToolLevel::Public && !grantInSetup)
            check("health-only initialize omits standard instructions",
                  !request("initialize")["result"].contains("instructions"));
        check("environment does not raise the code grant",
              mcp::getToolLevel() == expectedEnvGrant);
        check("screenshots require a code grant", bool(listed().count("tc_get_screenshot")) ==
              (expectedEnvGrant >= mcp::ToolLevel::ReadOnly));
        check("environment exposes Control only when code granted it",
              bool(listed().count("tc_mouse_click")) == (expectedEnvGrant == mcp::ToolLevel::Control));
        if (grantInSetup) mcp::setToolLevel(mcp::ToolLevel::Control);
        check("App::setup can retain or raise the environment grant",
              mcp::getToolLevel() == (grantInSetup ? mcp::ToolLevel::Control : expectedEnvGrant));
        check("Control exposure follows the final app grant",
              bool(listed().count("tc_mouse_click")) == mcp::isDebuggerEnabled());
        check("mainWindowTitle reflects build kind", mcp::internal::markedWindowTitle("MCP startup test") ==
              (mcp::internal::isDevBuild() ? "MCP startup test [MCP]" : "MCP startup test"));
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
        if (sapp_x11_get_display()) {
            auto nativeTitle = [] {
                char* title = nullptr;
                auto* display = static_cast<Display*>(const_cast<void*>(sapp_x11_get_display()));
                const auto window = static_cast<::Window>(reinterpret_cast<uintptr_t>(sapp_x11_get_window()));
                XFetchName(display, window, &title);
                const std::string result = title ? title : "";
                if (title) XFree(title);
                return result;
            };
            check("initial native title reflects build kind", nativeTitle() ==
                  mcp::internal::markedWindowTitle("MCP startup test"));
            setWindowTitle("Retitled");
            check("native main window retains dev marker after retitle", nativeTitle() ==
                  mcp::internal::markedWindowTitle("Retitled"));
        }
#endif
    }
    void update() override {
        envUpdateRan = true;
        check("startup opens HTTP unless environment disables it", (mcp::getHttpPort() > 0) ==
              !mcp::internal::environmentClosesMcp());
        if (mcp::getToolLevel() == mcp::ToolLevel::Public)
            check("startup environment exposes health only", listed() == std::set<std::string>{"tc_get_health"});
        exitApp();
    }
};

int envStartup(const std::string& mode) {
    const char* envMcp = std::getenv("TRUSSC_MCP");
    check("startup test has TRUSSC_MCP=1 or is a dev build", mcp::internal::isDevBuild() ||
          (envMcp && std::string(envMcp) == "1"));
    if (mcp::internal::isDevBuild()) expectedEnvGrant = mcp::ToolLevel::Control;
    if (failures) return 1;
    grantInSetup = mode == "--env-control-setup";
    if (mode == "--env-control-before") {
        mcp::setToolLevel(mcp::ToolLevel::Control);
        expectedEnvGrant = mcp::ToolLevel::Control;
    }
    WindowSettings settings;
    settings.width = settings.height = 64;
    settings.title = "MCP startup test";
    return tcCoreTest::runDisplayTest<EnvGrantApp>(settings, failures, [] {
        check("environment startup and shutdown succeed", internal::appExitCode() == 0);
        check("environment test reached App::setup and update", envSetupRan && envUpdateRan);
    });
}
#endif

// Only this compatibility test deliberately calls deprecated APIs. Keep it
// compiling under TC_DEPRECATED_ERRORS=1 on each supported compiler.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#elif defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
void aliases() {
    mcp::registerControlTools();
    check("control alias grants Control", mcp::getToolLevel() == mcp::ToolLevel::Control);
    check("debugger query reflects Control", mcp::isDebuggerEnabled());
    mcp::registerInspectionTools();
    check("inspection alias lowers to ReadOnly", mcp::getToolLevel() == mcp::ToolLevel::ReadOnly);
    check("debugger query reflects downgrade", !mcp::isDebuggerEnabled());
    check("inspection alias keeps tools registered", mcp::hasTool("tc_mouse_click"));
    mcp::registerDebuggerTools();
    check("older debugger alias grants Control", mcp::isDebuggerEnabled());
}
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
#ifndef __EMSCRIPTEN__
    if (argc > 1) {
        const std::string mode = argv[1];
        if (mode == "--env-health" || mode == "--env-control-before" || mode == "--env-control-setup" || mode == "--dev-startup")
            return envStartup(mode);
    }
#endif
#ifndef __EMSCRIPTEN__
    // This mode tests levels only. Server opt-in is covered by mcpHttpGuard.
#ifdef _WIN32
    _putenv_s("TRUSSC_MCP", "0");
#else
    setenv("TRUSSC_MCP", "0", 1);
#endif
#endif
    // Run the same exposure contract on native and Web; only HTTP is native.
    check("initial grant is Public", mcp::getToolLevel() == mcp::ToolLevel::Public);
    mcp::addInstructions("");
    // First use may be from a hot reload guest; core tools must remain host-owned.
    int owner = 0;
    mcp::internal::setRegistrationOwner(&owner);
    mcp::addInstructions("Early app section.");
    const auto initial = request("initialize")["result"];
    check("core initialization preserves registration owner", mcp::internal::registrationOwner() == &owner);
    mcp::internal::setRegistrationOwner(nullptr);
    check("initialize uses serverInfo with unchanged identity",
          initial["serverInfo"] == json{{"name", "TrussC App"}, {"version", getVersion()}} &&
          !initial.contains("server"));
    check("instructions can be registered before core registry initialization",
          initial["instructions"] == "Early app section.");
    mcp::internal::removeRegistrationsOwnedBy(&owner);
    check("Public without app sections omits instructions",
          !request("initialize")["result"].contains("instructions"));
    mcp::addInstructions("App first.");
    mcp::addInstructions("");
    check("app-only Public instructions contain no TrussC guidance",
          request("initialize")["result"]["instructions"] == "App first.");
    mcp::addInstructions("App second.");
    check("next initialize sees ordered additions separated by a blank line",
          request("initialize")["result"]["instructions"] == "App first.\n\nApp second.");
    mcp::internal::setRegistrationOwner(&owner);
    check("Public lists only built-in health", listed() == std::set<std::string>{"tc_get_health"});
    mcp::addInstructions("Guest section.");
    mcp::tool("guest_level_probe", "").bind([]() -> json { return true; });
    mcp::internal::setRegistrationOwner(nullptr);

    int invoked = 0;
    auto handler = [&]() -> json { ++invoked; return true; };
    mcp::tool("public_probe", "").bind(handler);
    mcp::tool("readonly_probe", "").level(mcp::ToolLevel::ReadOnly).bind(handler);
    mcp::tool("control_probe", "").level(mcp::ToolLevel::Control).bind(handler);
    mcp::tool("tcx_probe", "").bind(handler);
    int rejectedLogs = 0;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level == LogLevel::Error && e.message.find("tc_ is reserved") != std::string::npos)
            ++rejectedLogs;
    });
    mcp::tool("tc_rejected", "").bind(handler);
    mcp::tool("tc_get_health", "replacement").bind(handler);
    check("reserved prefix logs errors without throwing", rejectedLogs == 2);
    check("reserved prefix is not registered", !mcp::hasTool("tc_rejected"));
    const auto healthReply = call("tc_get_health");
    const auto healthContent = json::parse(healthReply["result"]["content"][0]["text"].get<std::string>());
    // Health may report no Window; its metadata still identifies the core handler.
    check("rejected replacement does not run", healthContent.contains("pid") &&
          healthContent.contains("buildKind") && invoked == 0);
    check("tcx prefix is allowed", callable("tcx_probe"));

    const std::set<std::string> controls = {"tc_get_profile", "tc_quit", "tc_set_window", "tc_mouse_move", "tc_mouse_press",
        "tc_mouse_release", "tc_mouse_click", "tc_mouse_scroll", "tc_key_press",
        "tc_key_release", "tc_type_text", "tc_select_node", "tc_set_node_members"};
    mcp::setToolLevel(mcp::ToolLevel::Control);
    const auto all = listed();
    std::vector<std::string> ordered;
    const auto orderedReply = request("tools/list");
    for (const auto& entry : orderedReply["result"]["tools"])
        if (entry["name"].get<std::string>().starts_with("tc_")) ordered.push_back(entry["name"]);
    const std::vector<std::string> first = {"tc_get_screenshot", "tc_get_node_tree", "tc_get_profile", "tc_get_logs", "tc_list_windows", "tc_set_window",
        "tc_mouse_move", "tc_mouse_press", "tc_mouse_release", "tc_mouse_click", "tc_mouse_scroll",
        "tc_key_press", "tc_key_release", "tc_type_text", "tc_set_node_members"};
    check("standard tools begin with inspection and actions in registration order",
          ordered.size() >= first.size() && std::equal(first.begin(), first.end(), ordered.begin()));

    for (auto grant : {mcp::ToolLevel::Public, mcp::ToolLevel::ReadOnly, mcp::ToolLevel::Control,
                       mcp::ToolLevel::ReadOnly, mcp::ToolLevel::Public}) {
        mcp::setToolLevel(grant);
        check("getter returns current grant", mcp::getToolLevel() == grant);
        const auto names = listed();
        const auto instructions = request("initialize")["result"]["instructions"].get<std::string>();
        const std::string appSections = "App first.\n\nApp second.\n\nGuest section.";
        std::string expected = appSections;
        if (grant != mcp::ToolLevel::Public) {
            expected = "TrussC app (C++ creative-coding framework, openFrameworks-like, namespace tc). Tool results are JSON text or image content; failures carry isError and a message.\n"
                "Look: tc_get_screenshot returns the next rendered frame as an image (use width=512, format \"jpg\" while iterating). tc_save_screenshot only writes a file. tc_get_node_tree shows the live scene: the default depth is 2; drill in by id. tc_get_logs shows errors the screen can't (shader compile errors, missing files).\n";
            if (grant == mcp::ToolLevel::Control)
                expected += "Act: tc_mouse_*, tc_key_* and tc_type_text inject real input events; tc_set_node_members changes a node's live values without a rebuild (not saved to source). After each action take tc_get_screenshot again; it captures the next rendered frame.\n";
            expected += "Units: input coordinates and tc_list_windows width/height use app window units, origin top-left (points by default, pixels in pixel-perfect mode); rotation in radians (rotationDeg in degrees); colors RGBA 0-1.\n"
                "Nothing here edits source code. If a trussc_search tool is available, use it for TrussC API questions instead of guessing from openFrameworks.\n\n" + appSections;
        }
        check("instructions match level, default first, app sections in order", instructions == expected);
        check("user tool defaults to Public", names.count("public_probe") && callable("public_probe"));
        for (const auto& name : all) {
            if (name.rfind("tc_", 0) != 0) continue;
            const auto required = name == "tc_get_health" ? mcp::ToolLevel::Public :
                controls.count(name) ? mcp::ToolLevel::Control : mcp::ToolLevel::ReadOnly;
            check(name.c_str(), bool(names.count(name)) == (required <= grant));
        }
        for (const auto& probe : {std::make_pair("readonly_probe", mcp::ToolLevel::ReadOnly),
                                 std::make_pair("control_probe", mcp::ToolLevel::Control)}) {
            const bool exposed = probe.second <= grant;
            check("list obeys level", bool(names.count(probe.first)) == exposed);
            const int before = invoked;
            check("call obeys level", callable(probe.first) == exposed);
            check("hidden handler never runs", invoked == before + (exposed ? 1 : 0));
        }
        check("debugger query follows current grant", mcp::isDebuggerEnabled() == (grant == mcp::ToolLevel::Control));
    }
    const auto hiddenReadOnly = call("readonly_probe");
    const json expectedReadOnlyResult = {
        {"isError", true}, {"content", json::array({{{"type", "text"},
            {"text", "Tool 'readonly_probe' requires ReadOnly, current level is Public"}}})}};
    check("hidden ReadOnly error retains id and names both levels", hiddenReadOnly == json{
        {"jsonrpc", "2.0"}, {"id", "level-test"}, {"result", expectedReadOnlyResult}});
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
    const auto hidden = call("control_probe");
    const json expectedResult = {
        {"isError", true}, {"content", json::array({{{"type", "text"},
            {"text", "Tool 'control_probe' requires Control, current level is ReadOnly"}}})}};
    check("hidden error retains id and names both levels", hidden == json{
        {"jsonrpc", "2.0"}, {"id", "level-test"}, {"result", expectedResult}});
    check("ReadOnly core status callable", callable("tc_get_status"));
    check("ReadOnly core alerts callable", callable("tc_get_alerts"));
    check("ReadOnly logs callable", callable("tc_get_logs"));
    logs();
#if TC_PROFILER
    profileSerialization();
    profileToolStages();
    profileThreadSelection();
#endif
    mcp::tool("registered_later", "").level(mcp::ToolLevel::Control).bind(handler);
    check("register after setting level stays hidden", !listed().count("registered_later") && !callable("registered_later"));
    mcp::setToolLevel(mcp::ToolLevel::Control);
    check("raising level exposes existing registrations", listed().count("registered_later") && callable("registered_later"));
    mcp::tool("after_grant", "").level(mcp::ToolLevel::Control).bind(handler);
    check("register after grant is immediately exposed", listed().count("after_grant") && callable("after_grant"));
    mcp::internal::removeRegistrationsOwnedBy(&owner);
    check("reload cleanup drops guest instructions",
          request("initialize")["result"]["instructions"].get<std::string>().find("Guest section.") == std::string::npos);
    check("reload cleanup drops guest tool", !mcp::hasTool("guest_level_probe"));
    check("reload cleanup preserves grant and core tools", mcp::getToolLevel() == mcp::ToolLevel::Control && mcp::hasTool("tc_get_health") && mcp::hasTool("tc_mouse_click"));
    aliases();
#ifndef __EMSCRIPTEN__
    check("TRUSSC_MCP=0 prevents HTTP even after code grants", mcp::getHttpPort() == 0 && !mcp::internal::getHttpServer());
#endif
    return failures ? 1 : 0;
}
