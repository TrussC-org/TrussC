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
    const std::string home = argv[1];
    assert(homeShortened(home + "/hubTour") == "~/hubTour");
    assert(homeShortened(home) == "~");
    assert(homeShortened("TrussC: " + home + "/a (b)\nlog " + home + "/c") == "TrussC: ~/a (b)\nlog ~/c");
    // Only whole path components.
    assert(homeShortened(home + "x/hubTour") == home + "x/hubTour");
    assert(homeShortened("/elsewhere/project") == "/elsewhere/project");
    // Never in the middle of another path ("/private" + home), but the resolved home counts.
    assert(homeShortened("/private" + home + "/x") == "/private" + home + "/x");
    assert(homeShortened(std::string(argv[2]) + "/x") == "~/x");
    return 0;
}
''', encoding="utf-8")
            binary = root / "test"
            subprocess.run(["c++", "-std=c++20", "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "tools/gui2/src"),
                            str(source), "-o", str(binary)], check=True)
            real = root / "real home"
            real.mkdir()
            home = root / "linked home"
            home.symlink_to(real)  # HOME behind a symlink, like macOS /var -> /private/var
            subprocess.run([str(binary), str(home), str(real.resolve())], check=True, env=dict(os.environ, HOME=str(home)))


if __name__ == "__main__":
    unittest.main()
