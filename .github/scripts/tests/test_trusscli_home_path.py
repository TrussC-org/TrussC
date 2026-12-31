"""Headless tests for the Hub's "~" shortening of home-directory paths."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


@unittest.skipIf(sys.platform == "win32", "POSIX homes; Windows uses USERPROFILE")
class HomePathTest(unittest.TestCase):
    def test_home_shortened(self):
        with tempfile.TemporaryDirectory(prefix="home-path-") as temporary:
            root = Path(temporary)
            source = root / "test.cpp"
            source.write_text(r'''
#include "HomePath.h"
#include <cassert>
int main(int argc, char** argv) {
    assert(argc == 3);
    assert(middleElided("~/short", [](const auto& s) { return s.size() <= 20; }) == "~/short");
    assert(middleElided("~/very/long/cache/emsdk/6.0.2", [](const auto& s) { return s.size() <= 16; }) == "~/very/.../6.0.2");
    const std::string unicode = "あいうえおかきくけこ";
    assert(middleElided(unicode, [](const auto& s) { return s.size() <= 15; }) == "あい...けこ");
    assert(middleElided("long", [](const auto& s) { return s.size() <= 2; }).empty());
    const std::string home = argv[1];
    assert(homeShortened(home + "/hubTour") == "~/hubTour");
    assert(homeShortened(home) == "~");
    assert(homeShortened("TrussC: " + home + "/a (b)\nlog " + home + "/c") == "TrussC: ~/a (b)\nlog ~/c");
    // Only whole path components.
    std::string sibling = home + "x/hubTour";
    std::string expected = sibling;
    // A scratch HOME may itself live under the account home.
    if (const passwd* account = getpwuid(getuid()); account && account->pw_dir) {
        const std::string accountHome = account->pw_dir;
        if (expected.starts_with(accountHome + "/")) expected.replace(0, accountHome.size(), "~");
    }
    assert(homeShortened(sibling) == expected);
    assert(homeShortened("/elsewhere/project") == "/elsewhere/project");
    // Never in the middle of another path ("/private" + home), but the resolved home counts.
    assert(homeShortened("/private" + home + "/x") == "/private" + home + "/x");
    assert(homeShortened(std::string(argv[2]) + "/x") == "~/x");
    return 0;
}
''', encoding="utf-8")
            binary = root / "test"
            subprocess.run(["c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "tools/trusscli/src/hub"),
                            str(source), "-o", str(binary)], check=True)
            real = root / "real home"
            real.mkdir()
            home = root / "linked home"
            home.symlink_to(real)  # HOME behind a symlink, like macOS /var -> /private/var
            subprocess.run([str(binary), str(home), str(real.resolve())], check=True, env=dict(os.environ, HOME=str(home)))


if __name__ == "__main__":
    unittest.main()
