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
         "__futex_abstimed_wait_common", "__futex_abstimed_wait_common64", "pthread_cond_wait", "pthread_cond_timedwait"}) {
        assert(isIdleFunction(wait));
        assert(isIdleFunction(std::string("[stub] ") + wait + "(int, void*)"));
    }
    for (const auto* busy : {"", "pollWork", "Foo::poll()", "my_epoll_wait", "mach_msg2_trap_extra", "draw()"})
        assert(!isIdleFunction(busy));
    {
        auto cold = parseProfile(Json::parse(R"json({"functions":[{"name":"_ZN6trussc8internal3popEv.cold.1","samples":1}]})json"));
        assert(cold.functions[0].name == "trussc::internal::pop() [cold.1]");
        assert(profileSource(cold.functions[0], "") == ProfileSource::trussc);
    }
    auto idleView = parseProfile(Json::parse(R"json({"samples":100,"unattributed":60,"functions":[
        {"name":"mach_msg2_trap","self":50,"total":90}, {"name":"poll(int)","self":30},
        {"name":"draw()","self":20}]})json"));
    assert(idleSamples(idleView) == 60);
    idleView.unattributed = 90;
    assert(idleSamples(idleView) == 80);
    idleView.unattributed.reset();
    assert(idleSamples(idleView) == 0);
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
    assert(symbolizeProfile(profile, symbolizer));
    assert(profile.functions[0].name == "[stub] memcmp");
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
