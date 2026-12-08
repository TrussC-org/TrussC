"""Headless tests for the provisional profiler adapter."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class RunProfileTest(unittest.TestCase):
    def test_adapter(self):
        with tempfile.TemporaryDirectory(prefix="run-profile-") as temporary:
            source = Path(temporary) / "test.cpp"
            source.write_text(r'''
#include "RunProfile.h"
#include "AddressSymbolizer.h"
#include <cassert>
#include <cmath>
using namespace projectOps;
using Json = nlohmann::json;
int main() {
    auto threadProfile = parseProfile(Json::parse(R"json({"threads":[
        {"id":"1","name":"ignored","entry":"","samples":100,"main":true},
        {"id":"2","name":"Audio","entry":"","samples":40,"main":false},
        {"id":"3","name":"","entry":"_Z7oscLoopv","samples":20,"main":false},
        {"id":"4","name":"","entry":"","samples":0,"main":false},
        null, 5, {}, {"id":5,"name":"bad","entry":"","samples":1,"main":false},
        {"id":"bad","name":"bad","entry":"","samples":1,"main":false},
        {"id":"6","name":7,"entry":"","samples":1,"main":false},
        {"id":"7","name":"","entry":false,"samples":1,"main":false},
        {"id":"8","name":"","entry":"","samples":-1,"main":false},
        {"id":"9","name":"","entry":"","samples":1,"main":"false"}]})json"));
    assert(threadProfile.threads.size() == 4);
    assert(threadProfile.threads[0].id == "1" && threadProfile.threads[0].samples == 100);
    assert(profileThreadLabel(threadProfile.threads[0]) == "Main");
    assert(profileThreadLabel(threadProfile.threads[1]) == "Audio");
#ifndef _WIN32
    assert(threadProfile.threads[2].entry == "oscLoop()");
    assert(profileThreadLabel(threadProfile.threads[2]) == "(unnamed) oscLoop");
#endif
    assert(profileThreadLabel(threadProfile.threads[3]) == "(unnamed) #4");
    assert(profileThreadLabel({"5", "", "ns::X::operator()(int)", 1, false, std::nullopt, std::nullopt}) == "(unnamed) ns::X::operator()");
    assert(parseProfile(Json::object()).threads.empty());
    assert(parseProfile(Json{{"threads", nullptr}}).threads.empty());
    assert(parseAtosSymbol("Foo::bar(int) (in App) (foo.cpp:42)") == "Foo::bar(int)");
    assert(parseAtosSymbol("DYLD-STUB$$memcmp (in bvlgari-copy) + 4") == "[stub] memcmp");
    assert(parseAtosSymbol("DYLD-STUB$$__sincosf_stret (in App)") == "[stub] __sincosf_stret");
    assert(!parseAtosSymbol("0x100426290") && !parseAtosSymbol("  0XABCDEF\r"));
    assert(!parseAtosSymbol("") && !parseAtosSymbol("atos: error"));
    assert(unnamedProfileOffset("App+0x426290", "/tmp/App") == 0x426290);
    for (const auto* name : {"Other+0x12", "App+0x", "App+0x12z", "App+0x10000000000000000", "foo()"})
        assert(!unnamedProfileOffset(name, "/tmp/App"));
    assert(shortFunctionName("foo(int, std::vector<float> const&)") == "foo()");
    assert(shortFunctionName("std::__12::vector<int>::at(int) const & noexcept") == "std::vector<…>::at()");
    assert(shortFunctionName("trussc::(anonymous namespace)::Foo<Bar<int>, 3>::run()") == "tc::Foo<…>::run()");
    assert(shortFunctionName("X::f()::$_0::operator()() const") == "X::f() › lambda");
    assert(shortFunctionName("X::f()::'lambda'(int)::operator()(int) const") == "X::f() › lambda");
    assert(shortFunctionName("X::f()::{lambda(int)#1}::operator()(int) const") == "X::f() › lambda");
    assert(shortFunctionName("X<int>::setup()::$_0::operator()() const") == "X<…>::setup() › lambda");
    assert(shortFunctionName("Vec2::operator<(Vec2 const&) const") == "Vec2::operator<()");
    assert(shortFunctionName("X::operator<<(int)") == "X::operator<<()");
    assert(shortFunctionName("X::operator<=>(int)") == "X::operator<=>()");
    assert(shortFunctionName("X::operator->()") == "X::operator->()");
    assert(shortFunctionName("X::operator()(int)") == "X::operator()()");
    assert(shortFunctionName("X::operator[](int)") == "X::operator[]()");
    assert(shortFunctionName("void trussc::Node::forEachMod<trussc::Mod>(std::function<void (trussc::Mod&)> const&)") == "tc::Node::forEachMod<…>()");
    assert(shortFunctionName("std::__1::vector<int, std::__1::allocator<int>> make<int>(int)") == "make<…>()");
    assert(shortFunctionName("void trussc::Node::forEachMod<trussc::Node::updateTree()::'lambda'(trussc::Mod*)>(trussc::Node::updateTree()::'lambda'(trussc::Mod*)&&)") == "tc::Node::forEachMod<…>()");
    assert(shortFunctionName("operator new(unsigned long)") == "operator new()");
    assert(shortFunctionName("X::operator bool() const") == "X::operator bool()");
    assert(shortFunctionName("mach_msg2_trap") == "mach_msg2_trap");
    assert(shortFunctionName("tan") == "tan");
    assert(shortFunctionName("[stub] foo(int)") == "[stub] foo(int)");
    assert(shortFunctionName("module+0x123") == "module+0x123");
    assert(shortFunctionName("-[AGXG16XFamilyRenderContext drawPrimitives:]") == "-[AGXG16XFamilyRenderContext drawPrimitives:]");
    assert(shortFunctionName("broken<int()") == "broken<int()");
    assert(shortFunctionName(std::string(2000, 'a') + "(int)") == std::string(2000, 'a') + "()");
    for (const auto* wait : {"mach_msg2_trap", "mach_msg_trap", "semaphore_wait_trap", "semaphore_timedwait_trap",
         "__psynch_cvwait", "__psynch_mutexwait", "__semwait_signal", "__ulock_wait", "__ulock_wait2", "__select",
         "kevent", "kevent64", "kevent_id", "__workq_kernreturn", "poll", "__pselect",
         "NtWaitForSingleObject", "NtWaitForMultipleObjects", "ZwWaitForSingleObject", "ZwWaitForMultipleObjects",
         "NtDelayExecution", "NtUserMsgWaitForMultipleObjectsEx", "NtUserGetMessage", "NtUserWaitMessage",
         "epoll_wait", "epoll_pwait", "ppoll", "select", "pselect", "nanosleep", "clock_nanosleep", "futex",
         "__futex_abstimed_wait_common", "__futex_abstimed_wait_common64", "pthread_cond_wait", "pthread_cond_timedwait",
         "__poll", "__ppoll", "__nanosleep", "pthread_cond_clockwait", "sem_wait", "sem_timedwait", "sem_clockwait"}) {
        assert(isIdleFunction(wait));
        assert(isIdleFunction(std::string("[stub] ") + wait + "(int, void*)"));
    }
    for (const auto* busy : {"", "pollWork", "Foo::poll()", "my_epoll_wait", "mach_msg2_trap_extra", "draw()"})
        assert(!isIdleFunction(busy));
    {
        auto cold = parseProfile(Json::parse(R"json({"functions":[{"name":"_ZN6trussc8internal3popEv.cold.1","samples":1}]})json"));
        assert(cold.functions[0].name == "trussc::internal::pop() [cold.1]");
        assert(profileSource(cold.functions[0], "") == ProfileSource::trussc);
        auto dollar = parseProfile(Json::parse(R"json({"functions":[{"name":"_ZN6trussc8internal3popEv$special","samples":1}]})json"));
        assert(dollar.functions[0].name == "trussc::internal::pop() [$special]");
        assert(profileSource(dollar.functions[0], "") == ProfileSource::trussc);
        auto lambda = parseProfile(Json::parse(R"json({"functions":[{"name":"_ZZN6trussc8internal15profileCallTreeERKNS0_19ProfileReadSnapshotEyENK3$_0clIRS4_EEN8nlohmann16json_abi_v3_12_010basic_jsonINSt3__13mapENSA_6vectorENSA_12basic_stringIcNSA_11char_traitsIcEENSA_9allocatorIcEEEEbxydSG_NS8_14adl_serializerENSC_IhNSG_IhEEEEvEEOT_RKZNS0_15profileCallTreeES3_yE8TreeNode","samples":1}]})json"));
        assert(lambda.functions[0].name.find("trussc::internal::profileCallTree(") != std::string::npos);
        assert(profileSource(lambda.functions[0], "") == ProfileSource::trussc);
    }
    {
        auto now = parseProfile(Json::parse(R"json({"classes":[{"type":"A","samples":45,"byPhase":[1,2,3,4,5,6,7,8,9]}]})json"));
        assert(now.classes[0].byPhase[phaseUpdate] == 4 && now.classes[0].byPhase[phasePresent] == 7 && now.classes[0].byPhase[phaseCleanup] == 9);
        assert(waitingPhaseSamples(now.classes[0]) == 15);
    }
    auto idleView = parseProfile(Json::parse(R"json({"samples":100,"unattributed":60,"functions":[
        {"name":"mach_msg2_trap","self":50,"total":90}, {"name":"poll(int)","self":30},
        {"name":"draw()","self":20}]})json"));
    assert(idleSamples(idleView) == 60);
    idleView.unattributed = 90;
    assert(idleSamples(idleView) == 80);
    idleView.unattributed.reset();
    assert(idleSamples(idleView) == 0);
    // The wait between frames counted in the App's Idle phase; only 5 idle-leaf samples are unattributed.
    auto phased = parseProfile(Json::parse(R"json({"samples":100,"unattributed":10,
        "classes":[{"type":"tcApp","samples":90,"byPhase":[0,0,0,10,5,0,0,75,0]}],
        "functions":[{"name":"mach_msg2_trap","self":80}]})json"));
    assert(phaseIdleSamples(phased) == 75 && idleSamples(phased) == 80);
    assert(idleSamples(ProfileView{}) == 0);
    assert(!profilePercent(10, 0) && !profilePercent(10, -1));
    ProfileRow sourceRow;
    sourceRow.module = "/Apps/Test.app/Contents/MacOS/Test";
    for (const auto* name : {"Botanical::collect(int)", "foo()"}) {
        sourceRow.name = name;
        assert(profileSource(sourceRow, "Test") == ProfileSource::app);
    }
    for (const auto* name : {"trussc::Node::draw()", "tc::Node::draw()", "sg_draw", "_sg_draw", "sapp_run", "_sapp_run",
         "sgl_begin", "_sgl_begin", "saudio_push", "_saudio_push", "sfetch_send", "stbi_load", "stbtt_InitFont",
         "-[_sapp_delegate run:]", "+[_sapp_delegate run]", "[stub] trussc::Node::draw()",
         "void trussc::internal::Event<int>::notify(int&)"}) {
        sourceRow.name = name;
        assert(profileSource(sourceRow, "Test") == ProfileSource::trussc);
    }
    for (const auto* name : {"tcx::Foo::draw()", "ImGui::Begin()", "ImGui_ImplMetal_RenderDrawData()",
         "ImDrawList::AddLine()", "ImFont::RenderText()", "ImGuiContext", "ImVector<int>::resize()"}) {
        sourceRow.name = name;
        assert(profileSource(sourceRow, "Test") == ProfileSource::addon);
    }
    for (const auto* name : {"std::vector<int>::at(int)", "__cxxabiv1::x", "nlohmann::json::x()", "fmt::format()",
         "boost::x()", "__gnu_cxx::x()", "operator new(unsigned long)", "operator delete(void*)", "_malloc_zone_malloc",
         "malloc", "free", "memcpy", "memmove", "memset"}) {
        sourceRow.name = name;
        assert(profileSource(sourceRow, "Test") == ProfileSource::library);
    }
    for (const auto* name : {"[stub] foo()", "[stub] memcmp", "[stub] sinf"}) {
        sourceRow.name = name;
        assert(profileSource(sourceRow, "Test") == ProfileSource::system);
    }
    sourceRow.stub = true;
    for (const auto* name : {"foo()", "sinf", "memcmp"}) {
        sourceRow.name = name;
        assert(profileSource(sourceRow, "Test") == ProfileSource::system);
    }
    sourceRow.name = "memcpy";
    assert(profileSource(sourceRow, "Test") == ProfileSource::library);
    sourceRow.module = "/usr/lib/libSystem.B.dylib";
    sourceRow.name = "[stub] tcx::Foo::draw()";
    assert(profileSource(sourceRow, "Test") == ProfileSource::addon);
    sourceRow.stub = false;
    sourceRow.name = "trussc::Node::draw()";
    assert(profileSource(sourceRow, "Test") == ProfileSource::system);
    sourceRow.module.clear();
    assert(profileSource(sourceRow, "Test") == ProfileSource::trussc);
    assert(classQualifier("Botanical::collect(int)") == "Botanical");
    assert(classQualifier("ns::Foo<int>::bar()") == "ns::Foo<…>");
    assert(classQualifier("X::f()::$_0::operator()() const") == "X");
    assert(classQualifier("X::f()::'lambda'(int)::operator()(int) const") == "X");
    assert(classQualifier("X::f()::{lambda(int)#1}::operator()(int) const") == "X");
    assert(classQualifier("foo()") == "");
    assert(classQualifier("foo(ns::Type)") == "");
    assert(classQualifier("X::operator()(int)") == "X");
    assert(classQualifier("[stub] ns::X<int>::operator<(int)") == "ns::X<…>");
    assert(classQualifier("void ns::X<int>::f<double>(int)") == "ns::X<…>");
    auto fold = [](const char* json) { return foldStubs(parseProfile(Json::parse(json)).functions); };
    auto folded = fold(R"json({"functions":[{"name":"[stub] foo()","module":"App","self":2,"total":8},
        {"name":"foo()","module":"App","self":3,"total":5}]})json");
    assert(folded.size() == 1 && folded[0].name == "foo()" && folded[0].self == 5 && folded[0].total == 8 && !folded[0].stub);
    folded = fold(R"json({"functions":[{"name":"[stub] foo()","module":"App","self":2,"total":4}]})json");
    assert(folded.size() == 1 && folded[0].name == "foo()" && folded[0].stub && folded[0].self == 2);
    folded = fold(R"json({"functions":[{"name":"foo()","module":"App","self":3,"total":10},
        {"name":"[stub] foo()","module":"libfoo.dylib","self":2,"total":4}]})json");
    assert(folded.size() == 1 && folded[0].self == 5 && folded[0].total == 10);
    folded = fold(R"json({"functions":[{"name":"[stub] foo()","module":"libA.dylib","self":2},
        {"name":"foo()","module":"libB.dylib","self":3}]})json");
    assert(folded.size() == 1 && !folded[0].stub && folded[0].self == 5);
    folded = fold(R"json({"functions":[{"name":"[stub] foo()","module":"libA.dylib","self":2},
        {"name":"foo()","module":"App","self":3}, {"name":"foo()","module":"libA.dylib","self":4}]})json");
    assert(folded.size() == 2 && folded[0].self == 3 && folded[1].self == 6);
    folded = fold(R"json({"functions":[{"name":"[stub] foo()","module":"App","self":2},
        {"name":"[stub] foo()","module":"App","self":3}]})json");
    assert(folded.size() == 1 && folded[0].stub && folded[0].self == 5 && !folded[0].total);
    auto dottedApp = parseProfile(Json::parse(R"json({"functions":[
        {"name":"[stub] foo()","module":"libA.dylib","self":2},
        {"name":"foo()","module":"My.App.v2","self":3},
        {"name":"foo()","module":"/System/Foo.framework/Foo","self":4}]})json")).functions;
    folded = foldStubs(dottedApp, "My.App.v2");
    assert(folded.size() == 2 && folded[0].self == 3 && folded[1].self == 6);
    folded = foldStubs(dottedApp, "Other");
    assert(folded.size() == 2 && folded[0].self == 5 && folded[1].self == 4);
    assert(foldStubs({}).empty());
    auto data = Json::parse(R"json({"supported":true,"running":true,"samples":100,"sampleHz":100,"seconds":5,"classes":[{"type":"A","samples":70}],"nodes":[{"id":"1","samples":10},{"id":2,"samples":20}]})json");
    auto profile = parseProfile(data, 2);
    assert(profile.supported == true && profile.unattributed == 30);
    assert(profile.nodes[0].id == "1" && profile.nodes[1].id == "2");
    assert(!parseProfile(data, 1).unattributed);
    data["unattributed"] = 8;
    data["nodes"][0]["total"] = 50;
    profile = parseProfile(data, 1);
    assert(profile.unattributed == 8 && profile.nodes[0].total == 50);
    auto tree = parseNodeTree(Json::parse(R"json({"tree":{"id":1,"type":"Root","children":[{"id":"2","type":"Child","children":[]}]}})json"));
    auto joined = joinProfileTree(tree, profile);
    assert(joined[0].total == 50 && joined[0].children[0].total == 20);
    data["nodes"][0].erase("total");
    joined = joinProfileTree(tree, parseProfile(data));
    assert(joined[0].total == 30);
    auto missing = parseProfile(Json::parse(R"json({"samples":"bad","classes":[{"samples":null}]})json"));
    assert(!missing.samples && !missing.unattributed && !missing.classes[0].self);
    assert(std::abs(*profileMilliseconds(100, 100, 5, 50) - 4) < 1e-9);
    assert(!profileMilliseconds(100, 100, 5, {}));
    assert(*profilePercent(25, 100) == 25);
    auto parsed = parseProfile(Json::parse(R"json({"callTree":[{"name":"_Z3foov","module":"App","address":"0x1","samples":30,"self":2,"children":[{"name":"bar","address":"0x2","samples":28,"self":28}]}]})json"));
#ifndef _WIN32
    assert(parsed.callTree[0].name == "foo()");
#endif
    assert(parsed.hasCallTree && parsed.callTree[0].total == 30 && parsed.callTree[0].self == 2);
    assert(parsed.callTree[0].id == "0x1" && parsed.callTree[0].module == "App");
    assert(parsed.callTree[0].children[0].address == "0x2" && parsed.callTree[0].children[0].self == 28);
    assert(parseProfile(Json{{"callTree", Json::array()}}).hasCallTree);
    assert(!parseProfile(Json{{"callTree", nullptr}}).hasCallTree);
    auto frame = [](std::string name, double total, double self, std::vector<ProfileRow> children = {},
                    std::string module = "App", std::string address = "") {
        ProfileRow r;
        r.name = name; r.total = total; r.self = self; r.children = children;
        r.module = module; r.address = address;
        return r;
    };
    auto prepared = prepareCallTree({
        frame("[stub] foo", 10, 1, {frame("bar", 9, 9)}),
        frame("foo", 20, 2, {frame("bar", 18, 18)}),
        frame("foo", 3, 3, {}, "Other")});
    assert(prepared.size() == 2 && prepared[0].name == "foo" && prepared[0].total == 30 && prepared[0].self == 3);
    assert(prepared[0].children.size() == 1 && prepared[0].children[0].total == 27);
    assert(prepareCallTree({frame("[stub] foo", 1, 1)})[0].stub);
    auto idleTree = prepareCallTree({frame("root", 100, 0, {
        frame("middle", 100, 30, {frame("mach_msg2_trap", 70, 70, {}, "System")})})});
    assert(idleTree[0].idle == 70 && idleTree[0].children[0].idle == 70);
    auto own = ownCodeTree({frame("Outer::update()", 100, 5, {
        frame("trussc::work()", 65, 10, {
            frame("Inner::update()", 20, 20, {}, "App", "0x2"),
            frame("std::work()", 35, 5, {
                frame("Inner::update()", 30, 30, {}, "App", "0x2")})}),
        frame("mach_msg2_trap", 30, 30, {}, "System")})}, "App");
    assert(own.size() == 1 && own[0].self == 20 && own[0].total == 100 && own[0].idle == 30);
    assert(own[0].children.size() == 1 && own[0].children[0].total == 50 && own[0].children[0].self == 50);
    assert(ownCodeTree(idleTree, "App").size() == 1);
    assert(ownCodeTree({frame("trussc::work()", 10, 10)}, "App").empty());
    // Windows: the Hub passes the bare target name; MSVC lambdas start with a backquote; the CRT entry is not app code.
    assert(executableModule("C:/p/bin/HubWin.EXE", "HubWin") && appModule("C:/p/bin/HubWin.exe", "HubWin"));
    assert(!executableModule("C:/p/bin/HubWinX.exe", "HubWin") && !executableModule("x.exe", ""));
    ProfileRow lambda; lambda.name = "`trussc::Window::prepareAppEvents'::`2'::<lambda_2>::operator()"; lambda.module = "HubWin.exe";
    assert(profileSource(lambda, "HubWin") == ProfileSource::trussc);
    auto crt = ownCodeTree(prepareCallTree({frame("__scrt_common_main_seh", 10, 0, {frame("invoke_main", 10, 0, {frame("tcApp::update()", 10, 10, {}, "HubWin.exe")}, "HubWin.exe")}, "HubWin.exe")}), "HubWin");
    assert(crt.size() == 1 && crt[0].name == "tcApp::update()");
    // cpuSeconds / alive per thread (absent on older cores).
    auto cpu = parseProfile(Json::parse(R"json({"threads":[{"id":"1","name":"","entry":"","samples":5,"main":true,"cpuSeconds":0.2,"alive":true},
        {"id":"2","name":"w","entry":"","samples":1,"main":false,"cpuSeconds":0.05,"alive":false},{"id":"3","name":"x","entry":"","samples":1,"main":false}]})json"));
    assert(cpu.threads.size() == 3 && cpu.threads[0].cpuSeconds == 0.2 && cpu.threads[1].alive == false && !cpu.threads[2].cpuSeconds && !cpu.threads[2].alive);
    // The OS's worker threads share one label so they group into one row.
    for (const auto* entry : {"__workq_kernreturn", "_dispatch_workloop_worker_thread", "start_wqthread", "RtlUserThreadStart"})
        assert(profileThreadLabel({"9", "", entry, 1, false, std::nullopt, std::nullopt}) == "(system threads)");
    assert(profileThreadLabel({"9", "", "oscLoop()", 1, false, std::nullopt, std::nullopt}) == "(unnamed) oscLoop");
    assert(profileThreadLabel({"9", "", "_MyApp::worker()", 1, false, std::nullopt, std::nullopt}) == "(unnamed) _MyApp::worker");
    // Compiler-split cold parts keep their function's identity (clang " (.cold.1)", GCC " [clone .cold]").
    assert(withoutCloneSuffix("Particles::step(float) (.cold.2)") == "Particles::step(float)");
    assert(withoutCloneSuffix("foo() [clone .isra.0] [clone .cold]") == "foo()");
    assert(withoutCloneSuffix("tcApp::update()") == "tcApp::update()");
    ProfileRow coldTrussc; coldTrussc.module = "App";
    coldTrussc.name = "bool trussc::internal::appendTargetRecording<std::__1::vector<trussc::internal::DeferredShaderDraw, std::__1::allocator<trussc::internal::DeferredShaderDraw>>, trussc::internal::DeferredShaderDraw>(trussc::internal::RenderTarget&, std::__1::vector<trussc::internal::DeferredShaderDraw, std::__1::allocator<trussc::internal::DeferredShaderDraw>>&, trussc::internal::DeferredShaderDraw&&) (.cold.1)";
    assert(profileSource(coldTrussc, "App") == ProfileSource::trussc);
    assert(shortFunctionName("Particles::step(float) (.cold.2)") == "Particles::step()");
    // std::thread trampolines: the user's callable is read from the template arguments (it was inlined there).
    assert(threadCallable("void* std::__1::__thread_proxy[abi:ne220106]<std::__1::tuple<std::__1::unique_ptr<std::__1::__thread_struct, std::__1::default_delete<std::__1::__thread_struct>>, tcApp::setup()::$_0>>(void*)") == std::string("tcApp::setup()::$_0"));
    assert(threadCallable("std::thread::_State_impl<std::thread::_Invoker<std::tuple<Worker::run()::{lambda()#1}>>>::_M_run()") == std::string("Worker::run()::{lambda()#1}"));
    assert(!threadCallable("std::thread::_Invoke<std::tuple<void (__cdecl*)(int), int>, 0, 1>"));  // a function pointer names no function
    assert(!threadCallable("void* std::__1::__thread_proxy[abi:ne220106]<std::__1::tuple<std::__1::unique_ptr<std::__1::__thread_struct, std::__1::default_delete<std::__1::__thread_struct>>, trussc::Thread::start()::$_0>>(void*)"));
    assert(!threadCallable("tcApp::update()"));
    assert(threadCallableLabel("tcApp::setup()::$_0") == "tcApp::setup lambda");
    ProfileThread unnamedLambda{"7", "", "void* std::__1::__thread_proxy[abi:ne220106]<std::__1::tuple<std::__1::unique_ptr<std::__1::__thread_struct, std::__1::default_delete<std::__1::__thread_struct>>, tcApp::setup()::$_0>>(void*)", 3, false, std::nullopt, std::nullopt};
    assert(profileThreadLabel(unnamedLambda) == "(unnamed) tcApp::setup lambda");
    auto proxied = ownCodeTree(prepareCallTree({frame(unnamedLambda.entry, 10, 2, {frame("std::sin", 8, 8, {}, "App")}, "App")}), "App");
    assert(proxied.size() == 1 && proxied[0].name == "tcApp::setup()::$_0" && proxied[0].self == 10);
    // Windows incremental-link thunks come as "[stub] <target>", even for the app's own functions: never My code rows.
    auto thunks = ownCodeTree(prepareCallTree({frame("tcApp::update()", 10, 2, {
        frame("[stub] tcApp::helper()", 5, 5, {}, "HubWin.exe"), frame("[stub] trussc::Node::endDraw", 3, 3, {}, "HubWin.exe")}, "HubWin.exe")}), "HubWin");
    assert(thunks.size() == 1 && thunks[0].children.empty() && thunks[0].self == 10);
    // Hot reload: a changed guest function at a reused address stays its own row (address + module + name).
    auto reused = ownCodeTree(prepareCallTree({frame("main", 20, 0, {
        frame("tcApp::update()", 10, 10, {}, "libguest.dylib.0.tmp.so", "0x10"),
        frame("tcApp::draw()", 10, 10, {}, "libguest.dylib.1.tmp.so", "0x10")})}), "App");
    assert(reused.size() == 2);
    // Hot reload: the guest library's numbered copies are the app's code.
    assert(appModule("/p/build-macos/libguest.dylib.3.tmp.so", "/p/bin/App.app/Contents/MacOS/App"));
    assert(appModule("C:/p/build/guest.dll.0.tmp.dll", "App.exe") && appModule("libguest.so", "App"));
    assert(!appModule("libguestbook.dylib", "App") && !appModule("libSystem.B.dylib", "App"));
    auto guestOwn = ownCodeTree(prepareCallTree({frame("main", 10, 0, {frame("tcApp::update()", 10, 10, {}, "libguest.dylib.0.tmp.so")})}), "App");
    assert(guestOwn.size() == 1 && guestOwn[0].name == "tcApp::update()");
    // Linux: unnamed glibc stubs under __poll belong to the wait; the executable's _start is not app code.
    auto linuxWait = prepareCallTree({frame("_start", 100, 0, {frame("main", 100, 0, {
        frame("tcApp::draw()", 100, 10, {frame("__poll", 90, 0, {frame("libc.so.6+0x8ef40", 90, 90, {}, "libc.so.6")}, "libc.so.6")})}, "App")}, "App")});
    assert(linuxWait[0].idle == 90);
    const auto& stub = linuxWait[0].children[0].children[0].children[0].children[0];
    assert(stub.name == "libc.so.6+0x8ef40" && stub.idle == 90);
    auto linuxOwn = ownCodeTree(linuxWait, "App");
    assert(linuxOwn.size() == 1 && linuxOwn[0].name == "tcApp::draw()" && linuxOwn[0].self == 10 && linuxOwn[0].idle == 90);
    for (const auto* entry : {"main", "_start", "main(int, char**)", "WinMain", "wWinMain", "wmain"}) {
        auto entryTree = ownCodeTree({frame(entry, 10, 0, {frame("tcApp::update()", 10, 10)})}, "App");
        assert(entryTree.size() == 1 && entryTree[0].name == "tcApp::update()");
    }
    auto sameName = ownCodeTree({frame("parent", 10, 0, {
        frame("trussc::a", 5, 0, {frame("child", 5, 5)}),
        frame("trussc::b", 5, 0, {frame("child", 5, 5)})})}, "App");
    assert(sameName[0].children.size() == 1 && sameName[0].children[0].self == 10);
    auto appLeaf = frame("tcApp::update()", 40, 40);
    auto nodeUpdate = frame("trussc::Node::updateTree()", 40, 0, {appLeaf});
    auto chain = frame("trussc::windowTick()", 40, 0, {
        frame("trussc::notify()", 40, 0, {nodeUpdate})});
    auto loop = frame("__CFRunLoopRun", 100, 0, {
        frame("mach_msg2_trap", 60, 60, {}, "System"), chain}, "System");
    auto collapsed = collapseCallChains({frame("start", 100, 0, {
        frame("main", 100, 0, {frame("sapp_run", 100, 0, {loop})}),
        frame("(other)", 1, 1)}), frame("(other)", 1, 1)}, "App");
    assert(collapsed.size() == 1 && collapsed[0].name == "__CFRunLoopRun");
    assert((collapsed[0].collapsed == std::vector<std::string>{"start", "main", "sapp_run"}));
    const auto& collapsedChain = collapsed[0].children[1];
    assert(collapsedChain.name == "trussc::Node::updateTree()");
    assert((collapsedChain.collapsed == std::vector<std::string>{"trussc::windowTick()", "trussc::notify()"}));
    assert(collapsedChain.children[0].name == "tcApp::update()" && collapsedChain.children[0].collapsed.empty());
    auto boundary = collapseCallChains({frame("trussc::begin", 10, 0, {
        frame("trussc::self", 10, 1, {frame("trussc::after", 9, 0, {appLeaf})})}), loop}, "App");
    assert(boundary[0].name == "trussc::self" && boundary[0].children[0].name == "trussc::after");
    auto appBoundary = collapseCallChains({frame("trussc::begin", 10, 0, {
        frame("Own::work()", 10, 0, {frame("trussc::after", 10, 10)})}), loop}, "App");
    assert(appBoundary[0].name == "trussc::begin" && appBoundary[0].children[0].name == "Own::work()");
    auto significantOther = collapseCallChains({frame("trussc::begin", 100, 0, {
        frame("trussc::after", 98, 98), frame("(other)", 2, 2)})}, "App");
    assert(significantOther[0].name == "trussc::begin");

}
''', encoding="utf-8")
            driver = Path(temporary) / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "core/include"), "-I", str(ROOT / "tools/src"), str(source),
                            str(ROOT / "tools/src/RunProfile.cpp"),
                            str(ROOT / "tools/src/AddressSymbolizer.cpp"),
                            str(ROOT / "tools/src/ProcessCapture.cpp"),
                            *[str(ROOT / ("tools/src/" + name + ".cpp")) for name in
                              ("ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout")], "-o", str(driver)], check=True)
            subprocess.run([str(driver)], check=True)

    def test_report(self):
        """trusscli profile's text renderer: Hub row sets, 80 columns, footer and thread table."""
        with tempfile.TemporaryDirectory(prefix="run-profile-report-") as temporary:
            source = Path(temporary) / "test.cpp"
            source.write_text(r'''
#include "ProfileReport.h"
#include <cassert>
#include <iostream>
using namespace projectOps;
int main() {
    assert(profileGraphTop({1.9, 2.1}, 2, 2) == 5); // 1.2 * 2.1 exceeds 2.5
    assert(profileGraphTop({1.9, 2.0}, 2, 2) == 2.5);
    assert(profileGraphTop({0.2}, 2, 2) == 2);
    assert(profileGraphTop({100, 0.2}, 0, 2) == 2);
    assert(renderProfileGraph({0}, 1, 1, 2, 16.7, false, 16.7)[0] == " "); // budget above the scale: no guide
    auto graph = renderProfileGraph({0, 0.25, 0.5, 1}, 4, 1, 1, 1, false);
    assert(graph.size() == 1 && graph[0] == " ▂▄█");
    assert(renderProfileGraph({1}, 3, 1, 1, 1, false)[0] == "  █"); // newest point at the right edge
    auto tall = renderProfileGraph({0.5, 0.75}, 2, 2, 1, 1, false);
    assert(tall[0] == " ▄" && tall[1] == "██");
    auto guided = renderProfileGraph({0}, 1, 2, 2, 1, false, 1);
    assert(guided[0] == "·" && guided[1] == " ");
    auto frame = [](std::string name, double total, double self, std::vector<ProfileRow> children = {},
                    std::string module = "App") {
        ProfileRow r;
        r.name = name; r.total = total; r.self = self; r.children = children; r.module = module;
        return r;
    };
    ProfileView profile;
    profile.supported = true; profile.running = false; profile.hasCallTree = true;
    profile.sampleHz = 1000; profile.seconds = 5; profile.samples = 5000;
    // main -> tcApp::draw (own) -> trussc::drawCircle (library) -> leaf; plus a wait leaf.
    profile.callTree = {frame("main", 5000, 0, {
        frame("tcApp::draw()", 2000, 200, {
            frame("trussc::drawCircle(float, float, float)", 1800, 1800, {}, "App"),
        }),
        frame("tcApp::update()", 500, 500),
        frame("__poll", 2500, 2500, {}, "libc.so.6")})};
    profile.threads = {{"1", "", "", 5000, true, 2.5, true}, {"2", "Audio", "", 200, false, 0.4, true},
                       {"3", "", "", 10, false, 0.01, true}};
    ProfileReportInput input;
    input.appName = "App"; input.pid = 42; input.profile = &profile; input.fps = 60;
    ProfileReportOptions options;
    auto lines = renderProfileReport(input, options);
    for (const auto& line : lines) std::cerr << line << "\n";
    for (const auto& line : lines) assert(line.size() <= 80 + 6);  // "  idle" may trail a wait row
    auto find = [&](const std::string& text) {
        for (const auto& line : lines) if (line.find(text) != std::string::npos) return line;
        return std::string();
    };
    // Header: 5 s, 5000 samples, fps and the frame budget.
    assert(find("App  main thread  5.0 s  5000 samples  60 fps = 16.7 ms/frame") != "");
    // My code: draw 2000 samples = 400 ms/s / 60 fps = 6.67 ms/frame, 40 % of one core; update 500 = 1.67.
    assert(find("tcApp::draw()").find("6.67") != std::string::npos);
    assert(find("tcApp::draw()").find("40.0") != std::string::npos);
    assert(find("tcApp::update()").find("1.67") != std::string::npos);
    // Library frames are hidden in "my code"; the wait leaf is idle, not "not your code".
    assert(find("drawCircle") == "");
    assert(find("(not your code)") == "");
    assert(find("(idle)").find("8.33") != std::string::npos);
    // Thread table: Main 2500 busy samples = 50 %, Audio 0.4 s CPU = 8 %, thread 3 is quiet, all = 2.91 s = 58.2 %.
    assert(find("THREADS") != "" && find("CPU of one core") != "");
    assert(find("Main").find("50.0%") != std::string::npos);
    assert(find("Audio").find("8.0%") != std::string::npos);
    assert(find("+1 quiet threads") != "");
    assert(find("All threads").find("58.2%") != std::string::npos);
    options.styled = true;
    lines = renderProfileReport(input, options);
    assert(find("CALLSTACK").find("\x1b[30;42m") != std::string::npos);
    assert(find("tcApp::draw()").find("\x1b[32m") != std::string::npos);
    options.styled = false;
    // --all starts below the entry chain (main) and keeps the library frame: draw's own self is 0.67, not 6.67.
    options.allCode = true;
    lines = renderProfileReport(input, options);
    for (const auto& line : lines) assert(line.rfind("main ", 0) != 0);
    assert(find("tcApp::draw()").find("0.67") != std::string::npos);
    assert(find("CALLSTACK  all") != "");
    // --thread: id, unique label prefix (case-insensitive), ambiguity.
    std::string error;
    assert(resolveProfileThread(profile, "2", &error) == "2");
    assert(resolveProfileThread(profile, "aud", &error) == "2");
    assert(resolveProfileThread(profile, "(unnamed) #3", &error) == "3");
    assert(resolveProfileThread(profile, "nothing", &error) == "" && error.find("No thread matches") == 0);
    return 0;
}
''', encoding="utf-8")
            driver = Path(temporary) / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "core/include"), "-I", str(ROOT / "tools/src"), str(source),
                            str(ROOT / "tools/src/ProfileReport.cpp"),
                            str(ROOT / "tools/src/RunProfile.cpp"),
                            str(ROOT / "tools/src/AddressSymbolizer.cpp"),
                            str(ROOT / "tools/src/ProcessCapture.cpp"),
                            *[str(ROOT / ("tools/src/" + name + ".cpp")) for name in
                              ("ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout")], "-o", str(driver)], check=True)
            subprocess.run([str(driver)], check=True)

    def test_symbolizer_worker(self):
        with tempfile.TemporaryDirectory(prefix="profile-symbolizer-") as temporary:
            source = Path(temporary) / "test.cpp"
            source.write_text(r'''
#include "AddressSymbolizer.h"
#include "RunProfile.h"
#include "ProcessCapture.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <thread>
using namespace projectOps;
#ifdef __APPLE__
std::atomic<int> bases{0}, batches{0};
std::atomic<bool> release{false};
std::thread::id mainThread;
namespace projectOps {
ProcessResult runProcess(const std::vector<std::string>& args,
    const std::function<void(const char*, size_t)>& output, const ProcessOptions&) {
    assert(std::this_thread::get_id() != mainThread);
    std::string text;
    if (args[0] == "/usr/bin/otool") {
        assert(args.size() == 3 && args[1] == "-l");
        ++bases;
        text = "App:\nLoad command 0\n      cmd LC_SEGMENT_64\n  cmdsize 72\n  segname __TEXT\n   vmaddr 0x200000000\n";
    } else {
        assert(args[0] == "/usr/bin/atos" && args[1] == "-o" && args[3] == "-l");
        assert(args[4] == "0x200000000");
        ++batches;
        // Hold the first request to prove lookup returns before symbolization completes.
        while (!release) std::this_thread::yield();
        for (size_t i = 5; i < args.size(); ++i) {
            if (args[i] == "0x200000010") text += "DYLD-STUB$$memcmp (in App) + 4\n";
            else { assert(args[i] == "0x200000020"); text += "0x200000020\n"; }
        }
    }
    output(text.data(), text.size());
    return {0, false, false};
}
}
#endif
int main(int argc, char** argv) {
    assert(argc == 2);
    const std::filesystem::path path = std::filesystem::path(argv[1]) / "App with spaces";
    std::ofstream(path) << "fixture";
#ifdef __APPLE__
    mainThread = std::this_thread::get_id();
#endif
    AddressSymbolizer symbolizer;
    assert(!symbolizer.lookup(path.string(), 0x10));
#ifdef __APPLE__
    release = true;
    auto until = [](const std::function<bool()>& ready) {
        auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!ready()) {
            assert(std::chrono::steady_clock::now() < deadline);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    until([&] { return symbolizer.lookup(path.string(), 0x10).has_value(); });
    assert(symbolizer.lookup(path.string(), 0x10) == "[stub] memcmp");
    ProfileView profile;
    ProfileRow row;
    row.name = path.filename().string() + "+0x10";
    row.module = path.string();
    profile.functions.push_back(row);
    ProfileRow root;
    root.children.push_back(row);
    profile.callTree.push_back(root);
    assert(symbolizeProfile(profile, symbolizer));
    assert(profile.functions[0].name == "[stub] memcmp");
    assert(profile.callTree[0].children[0].name == "[stub] memcmp");
    profile.callTree[0].children[0].name = row.name;
    assert(symbolizeProfile(profile, symbolizer));
    assert(!symbolizeProfile(profile, symbolizer));
    assert(!symbolizer.lookup(path.string(), 0x20));
    until([&] { return batches == 2; });
    // Wait for publication by repeatedly reading the known cached address.
    for (int i = 0; i < 30; ++i) {
        assert(!symbolizer.lookup(path.string(), 0x20));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(bases == 1 && batches == 2); // Both successes and misses are cached.
    std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::seconds(5));
    assert(!symbolizer.lookup(path.string(), 0x10));
    until([&] { return symbolizer.lookup(path.string(), 0x10).has_value(); });
    assert(bases == 2 && batches == 3);
    assert(!symbolizer.lookup((path / "missing").string(), 0x10));
#else
    assert(!symbolizer.lookup(path.string(), 0x10));
#endif
}
''', encoding="utf-8")
            driver = Path(temporary) / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread",
                            "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "core/include"),
                            "-I", str(ROOT / "tools/src"), str(source),
                            str(ROOT / "tools/src/AddressSymbolizer.cpp"), "-o", str(driver)], check=True)
            subprocess.run([str(driver), temporary], check=True)
