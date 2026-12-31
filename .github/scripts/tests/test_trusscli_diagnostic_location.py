"""Headless tests for the Hub's parsing of a compiler diagnostic's file and line."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


@unittest.skipUnless(shutil.which("c++"), "needs a C++ compiler on PATH")
class DiagnosticLocationTest(unittest.TestCase):
    def test_gcc_clang_and_msvc_forms(self):
        with tempfile.TemporaryDirectory(prefix="diag-location-") as temporary:
            root = Path(temporary)
            source = root / "test.cpp"
            source.write_text(r'''
#include "DiagnosticLocation.h"
#include <cassert>
static void expect(const std::string& text, const std::string& path, int line) {
    const auto location = diagnosticLocation(text);
    assert(location.path == path);
    assert(location.line == line);
}
int main() {
    // GCC / Clang
    expect("/home/u/app/src/tcApp.cpp:44:21: error: use of undeclared identifier", "/home/u/app/src/tcApp.cpp", 44);
    expect("src/tcApp.cpp:7: error: something", "src/tcApp.cpp", 7);
    expect("/a (copy)/b.cpp:3:1: error: x", "/a (copy)/b.cpp", 3);
    expect("C:/dev/app/src/tcApp.cpp:12:5: error: x", "C:/dev/app/src/tcApp.cpp", 12);
    // MSVC
    expect("C:\\dev\\app\\src\\tcApp.cpp(44,21): error C2065: 'undefinedThing': undeclared identifier",
           "C:\\dev\\app\\src\\tcApp.cpp", 44);
    expect("C:\\dev\\app\\src\\tcApp.cpp(9): error C2143: syntax error", "C:\\dev\\app\\src\\tcApp.cpp", 9);
    expect("src\\tcApp.cpp(3,1): warning C4100: x\nnext line", "src\\tcApp.cpp", 3);
    // Only the first line counts; text without a location gives nothing.
    expect("App failed (exit code 3).\n/a/b.cpp:1:1: error", "", 0);
    expect("ld: library not found for -lfoo", "", 0);
    expect("clang: error: linker command failed with exit code 1 (use -v to see invocation)", "", 0);
    expect("", "", 0);
    return 0;
}
''', encoding="utf-8")
            binary = root / "test"
            subprocess.run(["c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "tools/trusscli/src/hub"),
                            str(source), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == "__main__":
    unittest.main()
