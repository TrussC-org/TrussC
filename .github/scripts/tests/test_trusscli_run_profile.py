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
#include <cassert>
#include <cmath>
using namespace projectOps;
using Json = nlohmann::json;
int main() {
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
    for (const auto* name : {"Botanical::collect(int)", "foo()", "[stub] foo()"}) {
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
    sourceRow.module = "/usr/lib/libSystem.B.dylib";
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
    assert(folded.size() == 2 && folded[0].stub && folded[0].self == 2);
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
    assert(folded.size() == 2 && folded[0].self == 5 && folded[1].self == 4);
    folded = foldStubs(dottedApp, "Other");
    assert(folded.size() == 3 && folded[0].stub);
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
                            *[str(ROOT / ("tools/src/" + name + ".cpp")) for name in
                              ("ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout")], "-o", str(driver)], check=True)
            subprocess.run([str(driver)], check=True)
