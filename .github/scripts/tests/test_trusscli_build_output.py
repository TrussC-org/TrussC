"""Short build output (#1240) through the real trusscli, with a fake cmake.

Set TRUSSCLI to the binary to test. A fake `cmake` first in PATH prints
scripted output on stdout and stderr, so these checks need no compiler and
no real build, and they exercise what only the binary does: reading both
streams in order, the log file, --verbose, and the exit codes. The filter's own
formats are covered by test_trusscli_output_filter.py.
"""

import os
import json
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]
EXE = ".exe" if sys.platform == "win32" else ""
CLI = Path(os.environ.get("TRUSSCLI", ROOT / ("tools/trusscli/bin/trusscli" + EXE))).resolve()

FAKE_CMAKE = r"""#!/bin/sh
# Fake cmake: `--build` prints a scripted build, anything else a configure.
echo "$*" >> cmake-calls
case " $* " in
*" --build "*)
    echo "[ 25%] Building CXX object CMakeFiles/app.dir/main.cpp.o"
    echo "main.cpp:3:5: warning: unused variable 'a'" >&2
    echo "[ 50%] Building CXX object CMakeFiles/app.dir/tcApp.cpp.o"
    echo "tcApp.cpp:9:1: error: expected ';'" >&2
    echo "[100%] Linking CXX executable bin/app"
    echo "Copying OS X content /b/app.app/Contents/Resources/Assets.car"
    echo "Adding CFBundleIconName to Info.plist for Tahoe icon"
    echo "Removing quarantine attribute from app.app"
    echo "Built target app"
    exit "${FAKE_BUILD_RC:-0}"
    ;;
*)
    echo "-- Configuring done"
    mkdir -p build-linux
    type=RelWithDebInfo
    for arg in "$@"; do
        case "$arg" in -DCMAKE_BUILD_TYPE=*) type="${arg#*=}" ;; esac
    done
    echo "CMAKE_BUILD_TYPE:STRING=$type" > build-linux/CMakeCache.txt
    touch build-linux/Makefile
    echo '[{"file": "main.cpp"}, {"file": "tcApp.cpp"}, {"file": "other.cpp"}]' > build-linux/compile_commands.json
    exit "${FAKE_CONFIGURE_RC:-0}"
    ;;
esac
"""


@unittest.skipUnless(sys.platform == "linux", "fake cmake is a POSIX shell script")
class BuildOutputTests(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory(prefix="build-output-test-")
        self.addCleanup(self.scratch.cleanup)
        base = Path(self.scratch.name)
        (base / "bin").mkdir()
        fake = base / "bin" / "cmake"
        fake.write_text(FAKE_CMAKE, encoding="utf-8")
        fake.chmod(fake.stat().st_mode | stat.S_IXUSR)
        self.path = f"{base / 'bin'}{os.pathsep}{os.environ['PATH']}"
        self.project = base / "sampleApp"
        (self.project / "src").mkdir(parents=True)
        (self.project / "bin").mkdir()
        (self.project / "CMakeLists.txt").write_text(
            "cmake_minimum_required(VERSION 3.20)\nproject(sample NONE)\n", encoding="utf-8")
        (self.project / "addons.make").write_text("", encoding="utf-8")
        (self.project / "CMakePresets.json").write_text(
            '{"version": 3, "configurePresets": [{"name": "linux", '
            '"binaryDir": "${sourceDir}/build-linux"}], '
            '"buildPresets": [{"name": "linux", "configurePreset": "linux"}]}\n',
            encoding="utf-8")
        self.log = self.project / "build-linux" / "build.log"

    def cli(self, *args, env=None):
        environment = dict(os.environ, TRUSSC_DIR=str(ROOT), PATH=self.path)
        environment.pop("CMAKE_BUILD_PARALLEL_LEVEL", None)
        environment.update(env or {})
        return subprocess.run([str(CLI), *map(str, args)], cwd=self.project, env=environment,
                              capture_output=True, encoding="utf-8", errors="replace",
                              check=False)

    def test_short_output_with_streams_in_order(self):
        result = self.cli("build", "-p", self.project, env={"FAKE_BUILD_RC": "0"})
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        out = result.stdout
        # The warning (stderr) lands between the dots (stdout), on its own line.
        self.assertIn("Building sampleApp (3 files) .....\n"
                      "main.cpp:3:5: warning: unused variable 'a'\n", out)
        self.assertIn("tcApp.cpp:9:1: error: expected ';'\n", out)
        # Noise is hidden, the configure line too
        for hidden in ("Building CXX object", "Linking CXX", "Built target", "-- Configuring",
                       "Copying OS X content", "Adding CFBundleIconName", "Removing quarantine"):
            self.assertNotIn(hidden, out)
        self.assertIn("Done: 2 files, 1 up to date (", out)
        self.assertIn("Full log: build-linux/build.log\n", out)
        self.assertIn("ERROR: 1 (tcApp.cpp)\nWARNING: 1 (main.cpp)\n", out)

    def test_exit_code_is_the_build_tools(self):
        for rc in (2, 7):
            with self.subTest(rc=rc):
                result = self.cli("build", "-p", self.project, env={"FAKE_BUILD_RC": str(rc)})
                self.assertEqual(result.returncode, rc, result.stdout + result.stderr)
                self.assertIn("Failed: stopped after 2 files (", result.stdout)

    def test_log_has_the_full_ordered_output_and_is_overwritten(self):
        self.cli("build", "-p", self.project)
        first = self.log.read_text(encoding="utf-8")
        self.assertEqual(first,
            "-- Configuring done\n"
            "[ 25%] Building CXX object CMakeFiles/app.dir/main.cpp.o\n"
            "main.cpp:3:5: warning: unused variable 'a'\n"
            "[ 50%] Building CXX object CMakeFiles/app.dir/tcApp.cpp.o\n"
            "tcApp.cpp:9:1: error: expected ';'\n"
            "[100%] Linking CXX executable bin/app\n"
            "Copying OS X content /b/app.app/Contents/Resources/Assets.car\n"
            "Adding CFBundleIconName to Info.plist for Tahoe icon\n"
            "Removing quarantine attribute from app.app\n"
            "Built target app\n")
        self.cli("build", "-p", self.project)   # the cache exists now: no configure
        second = self.log.read_text(encoding="utf-8")
        self.assertNotIn("-- Configuring done", second)
        self.assertTrue(second.startswith("[ 25%] Building"), second)

    def test_verbose_shows_everything(self):
        result = self.cli("build", "-p", self.project, "--verbose")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for shown in ("-- Configuring done\n", "[ 25%] Building CXX object", "Built target app\n",
                      "Copying OS X content /b/app.app/Contents/Resources/Assets.car\n",
                      "Adding CFBundleIconName to Info.plist for Tahoe icon\n",
                      "Removing quarantine attribute from app.app\n",
                      "main.cpp:3:5: warning: unused variable 'a'\n"):
            self.assertIn(shown, result.stdout)
        self.assertNotIn("Done:", result.stdout)
        self.assertTrue(self.log.is_file())
        self.assertIn("-- Configuring done", self.log.read_text(encoding="utf-8"))

    def test_failed_configure_names_the_log(self):
        result = self.cli("build", "-p", self.project, env={"FAKE_CONFIGURE_RC": "1"})
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("Failed: configure stopped (", result.stdout)
        self.assertIn("Full log: build-linux/build.log", result.stdout)
        self.assertNotIn("Building sampleApp", result.stdout)

    def test_run_shortens_only_the_build(self):
        app = self.project / "bin" / "sampleApp"
        app.write_text("#!/bin/sh\n"
                       "echo '-- app output stays'\n"
                       "echo '[ 50%] Building like a build line'\n"
                       "echo 'Built target app'\n", encoding="utf-8")
        app.chmod(app.stat().st_mode | stat.S_IXUSR)
        result = self.cli("run", "-p", self.project)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Done: 2 files", result.stdout)
        self.assertNotIn("Building CXX object", result.stdout)
        # trusscli's own text comes before the app's output, also through a pipe
        self.assertLess(result.stdout.index("Launching sampleApp"),
                        result.stdout.index("-- app output stays"), result.stdout)
        # Everything the app prints is shown as it is
        self.assertIn("-- app output stays\n[ 50%] Building like a build line\n"
                      "Built target app\n", result.stdout)

    def test_run_verbose_forwards_to_the_build(self):
        app = self.project / "bin" / "sampleApp"
        app.write_text("#!/bin/sh\necho started\n", encoding="utf-8")
        app.chmod(app.stat().st_mode | stat.S_IXUSR)
        result = self.cli("run", "-p", self.project, "--verbose")
        self.assertIn("[ 25%] Building CXX object", result.stdout)
        self.assertNotIn("Done:", result.stdout)

    def presets(self):
        return json.loads((self.project / "CMakePresets.json").read_text(encoding="utf-8"))

    def set_vendor(self, value):
        data = self.presets()
        data["vendor"] = value
        (self.project / "CMakePresets.json").write_text(json.dumps(data), encoding="utf-8")

    def calls(self):
        return (self.project / "cmake-calls").read_text(encoding="utf-8").splitlines()

    def test_remembers_release_for_build_and_run_then_replaces_it(self):
        self.set_vendor({"trussc": {"ide": "cmake"}, "custom": {"keep": 123}})
        output = self.cli("build", "--release").stdout
        self.assertIn("Config: Release, opengl\n", output)
        self.assertEqual(self.presets()["vendor"]["trussc"]["buildType"], "Release")
        self.assertEqual(self.presets()["vendor"]["custom"], {"keep": 123})
        self.assertIn("-DCMAKE_BUILD_TYPE=Release", self.calls()[0])
        count = len(self.calls())
        self.assertIn("Config: Release, opengl", self.cli("build").stdout)
        app = self.project / "bin/sampleApp"
        app.write_text("#!/bin/sh\necho launched\n", encoding="utf-8")
        app.chmod(0o755)
        result = self.cli("run")
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("Config: Release, opengl", result.stdout)
        self.assertIn("launched", result.stdout)
        self.assertEqual(len(self.calls()), count + 2)
        self.assertTrue(all("--build" in call and "--config Release" in call
                            for call in self.calls()[count:]))
        for flag, value in (("--debug", "Debug"), ("--relwithdebinfo", "RelWithDebInfo")):
            self.cli("build", flag)
            # RelWithDebInfo is the default, so remembering it removes the key.
            self.assertEqual(self.presets()["vendor"]["trussc"].get("buildType", "RelWithDebInfo"), value)
            self.assertIn("Config: " + value + ", opengl", self.cli("build").stdout)
        self.cli("run", "--release")
        self.assertEqual(self.presets()["vendor"]["trussc"]["buildType"], "Release")

    def test_multi_config_uses_config_without_reconfigure(self):
        build = self.project / "build-linux"
        build.mkdir()
        (build / "build.ninja").touch()
        (build / "CMakeCache.txt").write_text(
            "CMAKE_CONFIGURATION_TYPES:STRING=Debug;Release;RelWithDebInfo\n", encoding="utf-8")
        for command in (("build", "--release"), ("build",), ("build", "--debug"), ("build",)):
            result = self.cli(*command)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(len(self.calls()), 4)
        self.assertTrue(all("--build" in call for call in self.calls()))
        self.assertIn("--config Release", self.calls()[1])
        self.assertIn("--config Debug", self.calls()[3])

    def test_missing_or_malformed_vendor_defaults_without_rewriting(self):
        for vendor in (None, [], "invalid", {"trussc": []}, {"trussc": "invalid"},
                       {"trussc": {"buildType": 7}}, {"trussc": {"buildType": "Other"}}):
            with self.subTest(vendor=vendor):
                self.set_vendor(vendor)
                before = (self.project / "CMakePresets.json").read_bytes()
                result = self.cli("build")
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("Config: RelWithDebInfo, opengl\n", result.stdout)
                self.assertEqual((self.project / "CMakePresets.json").read_bytes(), before)

    def test_dist_selects_its_type_without_replacing_memory(self):
        self.cli("build", "--debug")
        before = (self.project / "CMakePresets.json").read_bytes()
        for args, value in (((), "RelWithDebInfo"), (("--release",), "Release")):
            # Packaging can fail on the missing fixture executable after build.
            self.cli("pack", *args)
            self.assertIn("--config " + value, self.calls()[-1])
            self.assertEqual((self.project / "CMakePresets.json").read_bytes(), before)

    def test_clean_and_cross_targets_leave_memory_unchanged(self):
        # Cross-target builds require the target to be present in the project.
        data = self.presets()
        for target in ("web", "android"):
            data["configurePresets"].append({"name": target, "binaryDir": "${sourceDir}/build-" + target})
            data["buildPresets"].append({"name": target, "configurePreset": target})
        (self.project / "CMakePresets.json").write_text(json.dumps(data), encoding="utf-8")
        self.cli("build", "--release")
        before = (self.project / "CMakePresets.json").read_bytes()
        self.cli("clean")
        self.assertEqual((self.project / "CMakePresets.json").read_bytes(), before)
        self.assertIn("Config: Release, opengl", self.cli("build").stdout)
        for target, value in (("--web", "MinSizeRel"), ("--android", "Release")):
            result = self.cli("build", target, "--debug", "--dry-run")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("--config " + value, result.stdout)
            self.assertIn("Config:", result.stdout)
            self.assertEqual((self.project / "CMakePresets.json").read_bytes(), before)
        self.cli("build", "--debug", "--dry-run")
        self.assertEqual((self.project / "CMakePresets.json").read_bytes(), before)

    def test_help_mentions_verbose_and_the_log(self):
        for command in ("build", "run"):
            with self.subTest(command=command):
                text = self.cli(command, "--help").stdout
                self.assertIn("--verbose", text)
        self.assertIn("build.log", self.cli("build", "--help").stdout)


if __name__ == "__main__":
    unittest.main()
