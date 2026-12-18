"""Headless LF/atomic-write regressions for #761 PR-D; set TRUSSCLI to test."""

import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[3]
EXE = ".exe" if sys.platform == "win32" else ""
sys.path.insert(0, str(ROOT / ".github/scripts"))
from check_build_warnings import run_build
CLI = Path(os.environ.get("TRUSSCLI", ROOT / ("tools/trusscli/bin/trusscli" + EXE))).resolve()


class WriteTests(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory(prefix="trusscli-writes-")
        self.addCleanup(self.scratch.cleanup)
        self.base = Path(self.scratch.name)
        self.project = self.base / "sample"
        (self.project / "src").mkdir(parents=True)
        (self.project / "CMakeLists.txt").write_bytes(b"# TRUSSC_DIR\r\n")
        (self.project / "addons.make").write_bytes(
            b"# TrussC addons - one addon per line\n")

    def cli(self, *args, success=True, env=None):
        result = run_build(
            [str(CLI), *map(str, args)], cwd=self.project,
            env=dict(os.environ, TRUSSC_DIR=str(ROOT), **(env or {})),
            capture_output=True, text=True, check=False,
            encoding="utf-8", errors="replace",
        )
        if success:
            self.assertEqual(result.returncode, 0, result.stdout)
        else:
            self.assertNotEqual(result.returncode, 0, result.stdout)
            self.assertEqual(result.stdout.count("Error:"), 1, result.stdout)
        return result

    def snapshot(self, project=None):
        project = project or self.project
        # Configure logs can disappear when regeneration stops at a later write.
        # This snapshot checks generated project files, not operational logs.
        return {p.relative_to(project).as_posix(): p.read_bytes()
                for p in project.rglob("*") if p.is_file() and p.name != "build.log"}

    def assert_lf(self, files):
        for name, data in files.items():
            self.assertNotIn(b"\r", data, name)
            self.assertFalse(name.endswith(".tmp"), name)

    def assert_regenerated_snapshot_equal(self, before, after):
        # RAM-derived jobs may change during regeneration. Preserve byte-for-byte
        # comparison of every other field, including preset formatting.
        jobs_line = re.compile(rb'^(\s*"jobs": )([1-9][0-9]*)(,?)$', re.MULTILINE)

        def normalize(files):
            files = dict(files)
            data = files["CMakePresets.json"]
            jobs = [preset["jobs"] for preset in json.loads(data)["buildPresets"]]
            self.assertTrue(jobs)
            for value in jobs:
                self.assertIs(type(value), int)
                self.assertGreaterEqual(value, 1)
            # Only the generated build-preset jobs lines may be normalized.
            self.assertEqual([int(match[1]) for match in jobs_line.findall(data)], jobs)
            files["CMakePresets.json"] = jobs_line.sub(rb'\g<1>1\g<3>', data)
            return files

        self.assertEqual(normalize(before), normalize(after))

    def test_update_add_remove_are_lf_and_repeatable(self):
        self.cli("update", "--ide", "cmake")
        before = self.snapshot()
        self.assert_lf(before)
        self.cli("update")
        self.assert_regenerated_snapshot_equal(before, self.snapshot())
        self.cli("addon", "add", "tcxOsc")
        self.assertIn(b"tcxOsc\n", (self.project / "addons.make").read_bytes())
        added = self.snapshot()
        self.assert_lf(added)
        self.cli("update")
        self.assert_regenerated_snapshot_equal(added, self.snapshot())
        self.cli("addon", "remove", "tcxOsc")
        self.assert_regenerated_snapshot_equal(before, self.snapshot())
        self.assert_lf(self.snapshot())

    def test_update_preserves_equal_crlf_bytes_and_mtime(self):
        self.cli("update", "--ide", "cmake")
        names = ("addons.make", "CMakeLists.txt")
        before = {}
        for name in names:
            path = self.project / name
            path.write_bytes(path.read_bytes().replace(b"\n", b"\r\n"))
            # A fixed old timestamp makes accidental rewrites visible without sleeping.
            os.utime(path, ns=(1_000_000_000, 1_000_000_000))
            before[name] = (path.read_bytes(), path.stat().st_mtime_ns)
        self.cli("update")
        for name in names:
            path = self.project / name
            self.assertEqual((path.read_bytes(), path.stat().st_mtime_ns), before[name], name)
        self.cli("addon", "add", "tcxOsc")
        addons = self.project / "addons.make"
        self.assertEqual(addons.read_bytes(), before["addons.make"][0].replace(b"\r\n", b"\n") + b"tcxOsc\n")
        self.assertNotEqual(addons.stat().st_mtime_ns, before["addons.make"][1])

    def force_changed(self, name):
        path = self.project / name
        if name.endswith(".json"):
            path.write_text(json.dumps(json.loads(path.read_bytes())), encoding="utf-8")
        else:
            path.write_bytes(b"# stale\n" + path.read_bytes())

    @unittest.skipUnless(sys.platform == "linux", "mocks the Linux cmake command")
    def test_build_preserves_equal_crlf_presets(self):
        self.cli("update", "--ide", "cmake")
        commands = self.base / "commands"
        commands.mkdir()
        cmake = commands / "cmake"
        cmake.write_bytes(b"#!/bin/sh\nexit 0\n")
        cmake.chmod(0o755)
        env = {"PATH": str(commands) + os.pathsep + os.environ["PATH"]}
        # The first explicit Release build legitimately remembers a new preference.
        self.cli("build", "--release", "--yes", env=env)
        presets = self.project / "CMakePresets.json"
        self.assertEqual(json.loads(presets.read_bytes())["vendor"]["trussc"]["buildType"], "Release")
        presets.write_bytes(presets.read_bytes().replace(b"\n", b"\r\n"))
        os.utime(presets, ns=(1_000_000_000, 1_000_000_000))
        before = (presets.read_bytes(), presets.stat().st_mtime_ns)
        self.cli("build", "--release", "--yes", env=env)
        self.assertEqual((presets.read_bytes(), presets.stat().st_mtime_ns), before)

    @unittest.skipUnless(sys.platform == "linux", "mocks curl with a shell script")
    def test_identical_registry_refresh_updates_fetch_time(self):
        commands = self.base / "commands"
        commands.mkdir()
        curl = commands / "curl"
        curl.write_bytes(b'#!/bin/sh\nprintf \'{"addons": []}\\n\'\n')
        curl.chmod(0o755)
        cache = self.base / "cache"
        registry = cache / "trusscli/registry.json"
        registry.parent.mkdir(parents=True)
        registry.write_bytes(b'{"addons": []}\r\n')
        os.utime(registry, ns=(1_000_000_000, 1_000_000_000))
        before = (registry.read_bytes(), registry.stat().st_mtime_ns)
        self.cli("addon", "list", "--remote", "--names", env={
            "PATH": str(commands) + os.pathsep + os.environ["PATH"],
            "XDG_CACHE_HOME": str(cache),
        })
        self.assertEqual(registry.read_bytes(), before[0])
        self.assertGreater(registry.stat().st_mtime_ns, before[1])

    @unittest.skipIf(sys.platform == "win32", "symlinks need privileges on Windows")
    def test_update_keeps_symlinked_build_dir(self):
        # #1102: regenerating clears the linked folder, keeps the link, and
        # never follows a symlink found inside it
        native = {"linux": "linux", "darwin": "macos"}[sys.platform]
        target = self.base / "elsewhere"
        outside = self.base / "outside"
        (target / "sub").mkdir(parents=True)
        outside.mkdir()
        (target / "stale.o").write_text("stale", encoding="utf-8")
        (target / "sub/deep.o").write_text("stale", encoding="utf-8")
        (outside / "canary.txt").write_text("keep", encoding="utf-8")
        (target / "link").symlink_to(outside, target_is_directory=True)
        link = self.project / ("build-" + native)
        link.symlink_to(target, target_is_directory=True)
        self.cli("update", "--ide", "cmake")
        self.assertTrue(link.is_symlink())
        self.assertEqual(Path(os.readlink(link)), target)
        self.assertEqual(list(target.iterdir()), [])
        self.assertEqual((outside / "canary.txt").read_text(encoding="utf-8"), "keep")

    def test_new_normalizes_crlf_template(self):
        framework = self.base / "framework"
        # --tc-root validates a temporary local TrussC selection.
        core = framework / "core/cmake"
        core.mkdir(parents=True)
        (core / "trussc_app.cmake").write_text("", encoding="utf-8")
        template = framework / "examples/templates/emptyExample"
        shutil.copytree(ROOT / "examples/templates/emptyExample", template,
                        ignore=shutil.ignore_patterns("build*", "CMakePresets.json"))
        expected = {}
        for path in template.rglob("*"):
            if path.is_file():
                data = path.read_bytes().replace(b"\r\n", b"\n")
                expected[path.relative_to(template).as_posix()] = data
                path.write_bytes(data.replace(b"\n", b"\r\n"))
        # An opaque icon must not be normalized along with template text.
        icon = b"\x00\x01\r\n\xff"
        (template / "icon/app.ico").write_bytes(icon)
        # Batch files get CRLF on every line (.gitattributes: *.bat eol=crlf),
        # whatever endings the template has.
        (template / "tool.bat").write_bytes(b"@echo off\nrem a\r\necho done\n")
        (template / "tool.cmd").write_bytes(b"@echo off\necho done\n")
        destination = self.base / "new_project"
        self.cli("new", destination, "--ide", "cmake", "--tc-root", framework)
        actual = self.snapshot(destination)
        self.assertEqual(actual.pop("icon/app.ico"), icon)
        self.assertEqual(actual.pop("tool.bat"), b"@echo off\r\nrem a\r\necho done\r\n")
        self.assertEqual(actual.pop("tool.cmd"), b"@echo off\r\necho done\r\n")
        self.assert_lf(actual)
        for name, data in expected.items():
            self.assertEqual(actual[name], data, name)

    def test_update_failure_preserves_file_and_reports_once(self):
        self.cli("update", "--ide", "cmake")
        for name in ("addons.make", "CMakeLists.txt", "CMakePresets.json"):
            with self.subTest(name=name):
                # Only writes of different content should encounter a blocker.
                path = self.project / name
                original = path.read_bytes()
                if name == "addons.make":
                    path.write_bytes(original.rstrip(b"\n"))
                else:
                    self.force_changed(name)
                before = self.snapshot()
                # A nonempty directory blocks opening the fixed .tmp file even
                # when tests run as root; it must not damage the previous file.
                blocker = self.project / (name + ".tmp")
                blocker.mkdir()
                (blocker / "keep").write_bytes(b"keep")
                try:
                    result = self.cli("update", success=False)
                    self.assertIn(name, result.stdout)
                    self.assertEqual((self.project / name).read_bytes(), before[name])
                finally:
                    shutil.rmtree(blocker)
                self.assertEqual(before, self.snapshot())
                path.write_bytes(original)

    def test_add_remove_write_failure_propagates(self):
        self.cli("update", "--ide", "cmake")
        self.cli("addon", "add", "tcxOsc")
        before = self.snapshot()
        blocker = self.project / "addons.make.tmp"
        blocker.mkdir()
        (blocker / "keep").write_bytes(b"keep")
        for command in ("add", "remove"):
            with self.subTest(command=command):
                self.cli("addon", command, "tcxInputReplay" if command == "add" else "tcxOsc", success=False)
                self.assertEqual((self.project / "addons.make").read_bytes(),
                                 before["addons.make"])

    def test_parent_creation_failure_propagates(self):
        self.cli("update", "--ide", "cmake")
        (self.project / ".vscode").write_bytes(b"not a directory")
        self.cli("update", "--ide", "vscode", success=False)
        self.assertEqual((self.project / ".vscode").read_bytes(), b"not a directory")

    @unittest.skipUnless(sys.platform == "linux", "mocks the Linux cmake command")
    def test_ide_and_web_outputs_use_checked_lf_writes(self):
        commands = self.base / "commands"
        commands.mkdir()
        cmake = commands / "cmake"
        cmake.write_bytes(b"#!/bin/sh\nexit 0\n")
        cmake.chmod(0o755)
        env = {"PATH": str(commands) + os.pathsep + os.environ["PATH"]}
        self.cli("update", "--ide", "vscode", "--web", env=env)
        before = self.snapshot()
        self.assert_lf(before)
        outputs = (".vscode/launch.json", ".vscode/settings.json",
                   ".vscode/tasks.json", ".vscode/extensions.json", "build-web.sh")
        for name in outputs:
            self.assertIn(name, before)
        self.assertTrue(os.access(self.project / "build-web.sh", os.X_OK))
        self.cli("update", env=env)
        self.assert_regenerated_snapshot_equal(before, self.snapshot())
        for name in outputs:
            with self.subTest(name=name):
                self.force_changed(name)
                stale = (self.project / name).read_bytes()
                blocker = self.project / (name + ".tmp")
                blocker.mkdir()
                (blocker / "keep").write_bytes(b"keep")
                try:
                    result = self.cli("update", success=False, env=env)
                    self.assertIn(name, result.stdout)
                    self.assertEqual((self.project / name).read_bytes(), stale)
                finally:
                    shutil.rmtree(blocker)
                (self.project / name).write_bytes(before[name])
                self.assert_regenerated_snapshot_equal(before, self.snapshot())

    @unittest.skipUnless(os.name == "posix" and Path("/dev/full").exists(),
                         "requires /dev/full")
    def test_full_disk_keeps_previous_file_and_removes_temporary(self):
        self.cli("update", "--ide", "cmake")
        (self.project / "addons.make").write_bytes(b"# TrussC addons - one addon per line")
        before = self.snapshot()
        temporary = self.project / "addons.make.tmp"
        temporary.symlink_to("/dev/full")
        result = self.cli("update", success=False)
        self.assertIn("Write error", result.stdout)
        self.assertFalse(temporary.is_symlink())
        self.assertEqual(before, self.snapshot())


if __name__ == "__main__":
    unittest.main()
