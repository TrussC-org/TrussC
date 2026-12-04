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
    assert(shortFunctionName("operator new(unsigned long)") == "operator new()");
    assert(shortFunctionName("X::operator bool() const") == "X::operator bool()");
    assert(shortFunctionName("mach_msg2_trap") == "mach_msg2_trap");
    assert(shortFunctionName("tan") == "tan");
    assert(shortFunctionName("[stub] foo(int)") == "[stub] foo(int)");
    assert(shortFunctionName("module+0x123") == "module+0x123");
    assert(shortFunctionName("-[AGXG16XFamilyRenderContext drawPrimitives:]") == "-[AGXG16XFamilyRenderContext drawPrimitives:]");
    assert(shortFunctionName("broken<int()") == "broken<int()");
    assert(shortFunctionName(std::string(2000, 'a') + "(int)") == std::string(2000, 'a') + "()");
    auto data = Json::parse(R"({"supported":true,"running":true,"samples":100,"sampleHz":100,"seconds":5,"classes":[{"type":"A","samples":70}],"nodes":[{"id":"1","samples":10},{"id":2,"samples":20}]})");
    auto profile = parseProfile(data, 2);
    assert(profile.supported == true && profile.unattributed == 30);
    assert(profile.nodes[0].id == "1" && profile.nodes[1].id == "2");
    assert(!parseProfile(data, 1).unattributed);
    data["unattributed"] = 8;
    data["nodes"][0]["total"] = 50;
    profile = parseProfile(data, 1);
    assert(profile.unattributed == 8 && profile.nodes[0].total == 50);
    auto tree = parseNodeTree(Json::parse(R"({"tree":{"id":1,"type":"Root","children":[{"id":"2","type":"Child","children":[]}]}})"));
    auto joined = joinProfileTree(tree, profile);
    assert(joined[0].total == 50 && joined[0].children[0].total == 20);
    data["nodes"][0].erase("total");
    joined = joinProfileTree(tree, parseProfile(data));
    assert(joined[0].total == 30);
    auto missing = parseProfile(Json::parse(R"({"samples":"bad","classes":[{"samples":null}]})"));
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
