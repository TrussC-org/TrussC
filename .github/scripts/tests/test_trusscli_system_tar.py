"""Exercise the production System32 tar lookup with filesystem fixtures.

Run through tcbuild.sh because this test compiles a small header-only probe.
"""

import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]


@unittest.skipUnless(sys.platform == "linux", "Linux compiler probe")
class SystemTarTests(unittest.TestCase):
    def test_system_root_lookup(self):
        compiler = os.environ.get("CXX") or shutil.which("c++")
        if not compiler:
            self.skipTest("requires a C++ compiler")
        with tempfile.TemporaryDirectory(prefix="system-tar-") as scratch:
            base = Path(scratch)
            source = base / "probe.cpp"
            binary = base / "probe"
            source.write_text('''
#include "SystemTar.h"
#include <iostream>
int main(int argc, char** argv) {
    if (argc != 2) return 1;
    if (!trusscliArchive::findSystemTar(nullptr).empty()) return 2;
    if (!trusscliArchive::findSystemTar("").empty()) return 3;
    if (trusscliArchive::tarExecutable() != "tar") return 4;
    const auto explicitPath = trusscliArchive::findSystemTar(argv[1]);
    if (explicitPath != trusscliArchive::findSystemTar()) return 5;
    std::cout << explicitPath.string();
}
''', encoding="utf-8")
            subprocess.run([compiler, "-std=c++17", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "tools/trusscli/src"), str(source), "-o", str(binary)],
                           check=True, capture_output=True, text=True, encoding="utf-8")
            # A fake PATH tar must never satisfy the System32 lookup.
            path_dir = base / "path"
            path_dir.mkdir()
            (path_dir / "tar.exe").write_text("wrong tar", encoding="utf-8")
            system_root = base / "Windows root with spaces"
            candidate = system_root / "System32/tar.exe"
            environment = dict(os.environ, SystemRoot=str(system_root), PATH=str(path_dir))

            def lookup():
                result = subprocess.run([str(binary), str(system_root)], env=environment,
                                        check=True, capture_output=True, text=True, encoding="utf-8")
                return result.stdout

            self.assertEqual(lookup(), "")  # Missing SystemRoot.
            candidate.mkdir(parents=True)
            self.assertEqual(lookup(), "")  # A directory is not an executable file.
            candidate.rmdir()
            candidate.write_text("fixture tar", encoding="utf-8")
            self.assertEqual(lookup(), str(candidate))
            candidate.unlink()
            self.assertEqual(lookup(), "")


if __name__ == "__main__":
    unittest.main()
