"""Generated projects explain missing core paths (#948 item 12).

Set TRUSSCLI to a trusscli built from this tree. No dependencies are downloaded.
"""

import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
EXE = ".exe" if sys.platform == "win32" else ""
CLI = Path(os.environ.get("TRUSSCLI", ROOT / ("tools/trusscli/bin/trusscli" + EXE))).resolve()
HOST_PRESET = {"darwin": "macos", "linux": "linux", "win32": "windows"}[sys.platform]


sys.path.insert(0, str(ROOT / '.github/scripts'))
from offline_shdc import preflight_shdc


class CoreGuardTests(unittest.TestCase):
    def setUp(self):
        if sys.platform.startswith("linux"):
            preflight_shdc(ROOT)
        self.scratch = tempfile.TemporaryDirectory(prefix="trusscli-core-guard-")
        self.addCleanup(self.scratch.cleanup)
        self.base = Path(self.scratch.name).resolve()
        # Keep the generated project outside its selected framework, even when
        # TMPDIR points inside this checkout for a worktree-confined test run.
        self.framework = self.base / "framework"
        self.framework.mkdir()
        shutil.copytree(ROOT / "core", self.framework / "core",
                        ignore=shutil.ignore_patterns("build*", "*.o", "*.a"))
        # trusscli new only reads the project template; copy it (a symlink needs
        # Developer Mode or admin rights on Windows).
        shutil.copytree(ROOT / "examples/templates", self.framework / "examples/templates")
        self.project = self.base / "sample"
        self.run_command([CLI, "new", self.project, "--tc-root", self.framework, "--ide", "cmake"])

    def run_command(self, command, *, cwd=None, success=True):
        result = subprocess.run(list(map(str, command)), cwd=cwd,
                                capture_output=True, text=True,
                                encoding="utf-8", errors="replace")
        if success:
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout + result.stderr

    def assert_guard(self):
        text = (self.project / "CMakeLists.txt").read_text(encoding="utf-8")
        self.assertIn('set(TRUSSC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../core")', text)
        self.assertLess(text.index('get_filename_component(_TRUSSC_CORE_FILE'),
                        text.index('if(NOT EXISTS "${_TRUSSC_CORE_FILE}")'))
        self.assertLess(text.index('if(NOT EXISTS "${_TRUSSC_CORE_FILE}")'),
                        text.index('include("${TRUSSC_DIR}/cmake/trussc_app.cmake")'))
        self.assertNotIn(str(ROOT), text)
        self.assertFalse((self.project / "../../../core").exists())
        output = self.run_command(["cmake", "-S", self.project,
                                   "-B", self.project / "build-missing"], success=False)
        # CMake wraps message text according to terminal width.
        output = " ".join(output.split())
        for message in ("TrussC core not found.", "trusscli update",
                        "cmake --preset " + HOST_PRESET,
                        "-DTRUSSC_DIR=<TrussC-root>/core"):
            self.assertIn(message, output)
        self.assertNotIn("include could not find requested file", output)

    def test_new_and_update_guard_and_supported_configures(self):
        self.assert_guard()
        self.run_command([CLI, "update", "-p", self.project,
                          "--tc-root", self.framework, "--ide", "cmake"])
        self.assert_guard()
        offline = ["--no-warn-unused-cli", "-DFETCHCONTENT_FULLY_DISCONNECTED=ON"]
        self.run_command(["cmake", "-S", self.project, "-B", self.project / "build-explicit",
                          "-DTRUSSC_DIR=" + str(ROOT / "core"), *offline])
        self.run_command(["cmake", "--preset", HOST_PRESET, *offline], cwd=self.project)

    def test_source_relative_core_from_another_directory(self):
        try:
            relative_core = os.path.relpath(ROOT / "core", self.project)
        except ValueError:
            # Windows: checkout and temp directory on different drives.
            self.skipTest("no relative path from the temp directory to the checkout")
        caller = self.base / "caller" / "nested"
        caller.mkdir(parents=True)
        self.assertTrue((self.project / relative_core / "cmake/trussc_app.cmake").is_file())
        self.assertFalse((caller / relative_core / "cmake/trussc_app.cmake").exists())
        for state in ("new", "updated"):
            with self.subTest(state=state):
                if state == "updated":
                    self.run_command([CLI, "update", "-p", self.project,
                                      "--tc-root", self.framework, "--ide", "cmake"])
                self.run_command(["cmake", "-S", self.project,
                                  "-B", self.project / ("build-relative-" + state),
                                  "-DTRUSSC_DIR=" + relative_core,
                                  "--no-warn-unused-cli", "-DFETCHCONTENT_FULLY_DISCONNECTED=ON"],
                                 cwd=caller)

    def test_host_preset_names_in_cmake_guard(self):
        text = (self.project / "CMakeLists.txt").read_text(encoding="utf-8")
        guard = text[text.index('get_filename_component(_TRUSSC_CORE_FILE'):text.index('include(')]
        for system, preset in (("Darwin", "macos"), ("Linux", "linux"), ("Windows", "windows")):
            with self.subTest(system=system):
                script = self.base / "guard.cmake"
                script.write_text(f'set(CMAKE_HOST_SYSTEM_NAME "{system}")\n'
                                  f'set(TRUSSC_DIR "{self.base.as_posix()}/missing core")\n' + guard,
                                  encoding="utf-8")
                output = self.run_command(["cmake", "-P", script], success=False)
                self.assertIn("cmake --preset " + preset, " ".join(output.split()))


if __name__ == "__main__":
    unittest.main()
