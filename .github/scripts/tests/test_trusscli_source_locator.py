"""Headless tests for profiler source lookup."""
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class SourceLocatorTest(unittest.TestCase):
    @unittest.skipIf(shutil.which(os.environ.get("CXX", "c++")) is None, "builds its driver with a GCC/Clang-style c++")
    def test_source_locator(self):
        with tempfile.TemporaryDirectory(prefix="source-locator-") as temporary:
            root = Path(temporary)
            project = root / "project with spaces"
            for name in ("Simulation.cpp", "src/Simulation.cpp", "longer/path/Simulation.cpp",
                         "build/Fake.cpp", "build-debug/Fake.cpp", "addons/Fake.cpp",
                         "bin/Fake.cpp", ".hidden/Fake.cpp", "vendor/Fake.cpp",
                         "third_party/Fake.cpp", "src/dir.with.dot/NoExtension"):
                path = project / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text("// source\n", encoding="utf-8")
            source = root / "test.cpp"
            source.write_text(r'''
#include "SourceLocator.h"
#include <cassert>
using namespace projectOps;
int main(int argc, char** argv) {
    assert(argc == 2);
    const std::filesystem::path project(argv[1]);
    const auto check = [](const std::string& text, const std::string& file, int line) {
        const auto location = parseAtosLocation(text);
        assert(location && location->first == file && location->second == line);
    };
    check("Simulation::step(float) (in bvlgari-copy) (Simulation.cpp:395)", "Simulation.cpp", 395);
    check("-[MyClass draw:] (in App) (MyClass.mm:42)", "MyClass.mm", 42);
    check("foo() (in App) (/my project/src/Foo.cpp:12)\r\n", "/my project/src/Foo.cpp", 12);
    check("foo() (in App) (dir.with.dot/NoExtension:9)", "dir.with.dot/NoExtension", 9);
    for (const auto* text : {"", "0x104dc82f0", "foo() (in App)", "foo() (in App) + 5",
                            "atos: error", "foo (file.cpp:0)", "foo (file.cpp:-1)",
                            "foo (file.cpp:12x)", "foo (:12)", "foo (file.cpp:)",
                            "foo (file.cpp:999999999999999)", "foo (file.cpp:12) junk"})
        assert(!parseAtosLocation(text));
    assert(findProjectSource(project, "Simulation.cpp", {}) == "Simulation.cpp");
    assert(findProjectSource(project, "Simulation.cpp", {"src/Simulation.cpp"}) == "src/Simulation.cpp");
    assert(findProjectSource(project, "Simulation.cpp", {"longer/path/Simulation.cpp"}) == "longer/path/Simulation.cpp");
    assert(findProjectSource(project, "/original/path/Simulation.cpp", {"src/Simulation.cpp"}) == "src/Simulation.cpp");
    assert(findProjectSource(project, "Simulation.cpp", {(project / "src/Simulation.cpp").string()}) == "src/Simulation.cpp");
    assert(findProjectSource(project, "Fake.cpp", {}).empty());
    assert(findProjectSource(project, "missing.cpp", {}).empty());
    assert(findProjectSource(project, "", {}).empty());
    assert(findProjectSource(project / "missing", "Simulation.cpp", {}).empty());
    assert(!locateAddress(0, "0x1234"));
    assert(!locateAddress(123, "--bad"));
}
''', encoding="utf-8")
            driver = root / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "tools/trusscli/src"), str(source),
                            str(ROOT / "tools/trusscli/src/SourceLocator.cpp"),
                            str(ROOT / "tools/trusscli/src/ProcessCapture.cpp"), "-o", str(driver)], check=True)
            subprocess.run([str(driver), str(project)], check=True)
