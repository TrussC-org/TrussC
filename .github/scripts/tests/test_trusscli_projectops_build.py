"""Offline build operations and cancellation of owned process groups.

Run through tcbuild.sh. Conditions have bounded waits; no elapsed-time verdicts.
"""
import json
import errno
import os
from pathlib import Path
import select
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]
EXE = ".exe" if sys.platform == "win32" else ""
CLI = Path(os.environ.get("TRUSSCLI", ROOT / ("tools/trusscli/bin/trusscli" + EXE))).resolve()


def pe_fixture(pdb_path=None, pe32=False):
    """One raw-data section, optionally containing a CodeView RSDS entry."""
    data = bytearray(1024)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 0x3c, 0x80)
    data[0x80:0x84] = b'PE\0\0'
    optional_size = 224 if pe32 else 240
    struct.pack_into('<HH', data, 0x84, 0x14c if pe32 else 0x8664, 1)
    struct.pack_into('<H', data, 0x94, optional_size)
    optional = 0x98
    struct.pack_into('<H', data, optional, 0x10b if pe32 else 0x20b)
    directories = optional + (96 if pe32 else 112)
    struct.pack_into('<I', data, directories - 4, 16)
    section = optional + optional_size
    struct.pack_into('<IIII', data, section + 8, 512, 0x1000, 512, 512)
    if pdb_path is not None:
        rsds = b'RSDS' + bytes(range(16)) + struct.pack('<I', 1) + pdb_path.encode() + b'\0'
        struct.pack_into('<II', data, directories + 6 * 8, 0x1000, 28)
        struct.pack_into('<IIII', data, 512 + 12, 2, len(rsds), 0x1040, 576)
        data[576:576 + len(rsds)] = rsds
    return data


def host_uses_deb():
    if sys.platform != "linux":
        return False
    release = Path("/etc/os-release").read_text(encoding="utf-8")
    fields = dict(line.split("=", 1) for line in release.splitlines() if "=" in line)
    ids = (fields.get("ID", "").strip('"') + " " + fields.get("ID_LIKE", "").strip('"')).split()
    for value in ids:
        if value in ("arch", "debian", "ubuntu"):
            return value != "arch"
    return False


def wait_for(condition, timeout=20):
    deadline = time.monotonic() + timeout
    while not condition():
        if time.monotonic() >= deadline:
            raise AssertionError("condition was not reached")
        time.sleep(0.01)


@unittest.skipUnless(os.name == "posix", "requires POSIX process groups, signals, and PTYs")
class BuildOperationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory(prefix="projectops-build-driver-")
        cls.addClassCleanup(cls.build.cleanup)
        scratch = Path(cls.build.name)
        (scratch / "TrussC.h").write_text(
            '#pragma once\n#include <nlohmann/json.hpp>\n'
            '#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13\n'
            '#pragma GCC diagnostic ignored "-Wdangling-reference"\n#endif\n'
            'namespace tc { using Json = nlohmann::json; }\n', encoding="utf-8")
        cls.driver = scratch / "driver"
        sources = ["ProjectDist", "Dist", "ProjectRun", "RunMcpInfo", "RunMonitor", "RunProfile", "AddressSymbolizer", "ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout", "ProjectBuild", "UpdateAdvice", "ProjectOps", "ProjectGenerator", "ProjectState",
                   "BuildSetup", "BuildOutputFilter", "IdeHelper", "VsDetector",
                   "AddonVersions", "TrussCVersion", "ProcessCapture"]
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread", "-Wall", "-Wextra", "-Werror",
                        "-Wno-missing-field-initializers",  # Dist.cpp uses defaulted CopyItem fields.
                        "-include", str(scratch / "TrussC.h"), "-I", str(scratch),
                        "-I", str(ROOT / "tools/trusscli/src"), "-I", str(ROOT / "core/include"),
                        str(ROOT / ".github/scripts/tests/projectops_build_driver.cpp"),
                        *[str(ROOT / "tools/trusscli/src" / (name + ".cpp")) for name in sources],
                        *(["-Wl,--wrap=access"] if sys.platform == "linux" else []),
                        "-o", str(cls.driver)], check=True)

    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory(prefix="projectops-build-")
        self.addCleanup(self.scratch.cleanup)
        self.base = Path(self.scratch.name)
        self.preset = "macos" if sys.platform == "darwin" else "linux"
        self.project = self.base / "sample"
        self.build_dir = self.project / ("build-" + self.preset)
        self.app = self.project / ("bin/sample.app/Contents/MacOS/sample"
                                   if sys.platform == "darwin" else "bin/sample")
        (self.project / "src").mkdir(parents=True)
        (self.project / "addons.make").touch()
        (self.project / "CMakeLists.txt").write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(sample LANGUAGES CXX)\n'
            'add_executable(sample src/main.cpp)\n'
            f'set_target_properties(sample PROPERTIES RUNTIME_OUTPUT_DIRECTORY "{self.app.parent}")\n',
            encoding="utf-8")
        (self.project / "src/main.cpp").write_text('int main() { return 0; }\n', encoding="utf-8")
        (self.project / "CMakePresets.json").write_text(json.dumps({
            "version": 3, "configurePresets": [{"name": self.preset, "generator": "Unix Makefiles",
            "binaryDir": "${sourceDir}/build-" + self.preset, "cacheVariables": {"FETCHCONTENT_FULLY_DISCONNECTED": "ON"}}],
            "buildPresets": [{"name": self.preset, "configurePreset": self.preset}]}), encoding="utf-8")
        self.env = dict(os.environ)
        self.x11_directory = self.base / "fake-x11"
        self.x11_directory.mkdir()
        self.env["TEST_X11_DIRECTORY"] = str(self.x11_directory)

    def web_sdk_fixture(self, installed):
        pin_text = (ROOT / 'tools/trusscli/src/EmscriptenPin.inc').read_text(encoding='utf-8')
        version = json.loads(pin_text.split('R"EMSDKPIN(', 1)[1].split(')EMSDKPIN"', 1)[0])['version']
        cache = self.base / 'sdk-cache'
        sdk = cache / 'emsdk' / version
        toolchain = sdk / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        if installed:
            for relative in ('upstream/emscripten/emcc', 'upstream/emscripten/em++', 'upstream/emscripten/emcmake', 'node/bin/node', '.emscripten',
                             'upstream/bin/clang', 'upstream/bin/wasm-opt'):
                path = sdk / relative
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text('fixture', encoding='utf-8')
            toolchain.parent.mkdir(parents=True, exist_ok=True)
            toolchain.write_text('fixture', encoding='utf-8')
            host = ('macos' if sys.platform == 'darwin' else 'linux') + ('-arm64' if os.uname().machine in ('arm64', 'aarch64') else '-x86_64')
            (sdk / '.installed.json').write_text(json.dumps({'version': version, 'host': host}), encoding='utf-8')
        fake_bin = self.base / 'sdk-bin'
        fake_bin.mkdir()
        calls = self.base / 'sdk-cmake-calls.jsonl'
        cmake = fake_bin / 'cmake'
        cmake.write_text(f'#!{sys.executable}\n' +
                         'import json, os, sys\n'
                         'with open(os.environ["SDK_TEST_CALLS"], "a", encoding="utf-8") as output:\n'
                         ' output.write(json.dumps({"args": sys.argv[1:], "config": os.environ.get("EM_CONFIG"), "python": os.environ.get("EMSDK_PYTHON")}) + "\\n")\n',
                         encoding='utf-8')
        cmake.chmod(0o755)
        (fake_bin / 'python3').symlink_to(sys.executable)
        self.env.update(TRUSSC_CACHE_DIR=str(cache), EMSDK='', PATH=str(fake_bin),
                        SHELL='/bin/false', SDK_TEST_CALLS=str(calls))
        (self.project / 'CMakePresets.json').write_text(json.dumps({
            'version': 3, 'configurePresets': [{'name': 'web', 'generator': 'Unix Makefiles',
                                               'binaryDir': '${sourceDir}/build-web'}],
            'buildPresets': [{'name': 'web', 'configurePreset': 'web'}]}), encoding='utf-8')
        return sdk, toolchain, calls

    def test_web_build_reuses_sdk_with_child_only_configuration(self):
        sdk, toolchain, calls = self.web_sdk_fixture(True)
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assertFalse(report['fetchAsked'])
        commands = [json.loads(line) for line in calls.read_text(encoding='utf-8').splitlines()]
        self.assertTrue(any('-DCMAKE_TOOLCHAIN_FILE=' + str(toolchain) in command['args'] for command in commands), commands)
        self.assertTrue(all(command['config'] == str(sdk / '.emscripten') for command in commands), commands)
        self.assertTrue(all(command['python'] == str(self.base / 'sdk-bin/python3') for command in commands), commands)
        self.assertTrue((sdk / '.last-used').is_file())

    def test_web_build_returns_deduplicated_app_api_warnings(self):
        from test_trusscli_web_warnings import compiler_transcript, FIXTURE
        source = self.project / 'src'
        source.mkdir(exist_ok=True)
        for file in FIXTURE.iterdir():
            shutil.copyfile(file, source / file.name)
        _, _, _ = self.web_sdk_fixture(True)
        transcript = self.base / 'diagnostics.txt'
        external = str(self.project / 'addons/tcxExternal/internal.h')
        # Model repeated TUs, an addon-internal call, and an unrelated warning.
        transcript.write_text(compiler_transcript(source) * 2 +
            external + ':3:5: warning: not available on Web (works on: linux) [-Wuser-defined-warnings]\n' +
            external + ":1:1: note: from 'diagnose_if' attribute on 'external'\n" +
            str(source / 'main.cpp') + ':1:1: warning: unrelated [-Wunused-variable]\n', encoding='utf-8')
        cmake = self.base / 'sdk-bin/cmake'
        cmake.write_text(f'#!{sys.executable}\nimport sys\n' +
            'if "--build" in sys.argv:\n' +
            ' sys.stderr.write(open(' + repr(str(transcript)) + ', encoding="utf-8").read())\n', encoding='utf-8')
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        warnings = report['webWarnings']
        self.assertEqual(len(warnings), 9, warnings)
        self.assertTrue(all(w['file'] in ('src/main.cpp', 'src/helper.h') for w in warnings))
        self.assertTrue(all(w['line'] > 0 and w['column'] > 0 and w['api'] for w in warnings))
        self.assertTrue(any('use WebSocket' in w['message'] for w in warnings))
        # Collection must leave the original per-line compiler output visible.
        self.assertIn('warning: not available on Web', report['output'])

    def test_web_build_through_symlinked_sdk_cache(self):
        sdk, toolchain, calls = self.web_sdk_fixture(True)
        root = sdk.parent.parent
        real = self.base / 'relocated-sdk-cache'
        root.rename(real)
        root.symlink_to(real, target_is_directory=True)
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assertFalse(report['fetchAsked'])
        commands = [json.loads(line) for line in calls.read_text(encoding='utf-8').splitlines()]
        self.assertTrue(any('-DCMAKE_TOOLCHAIN_FILE=' + str(toolchain.resolve()) in command['args'] for command in commands), commands)
        self.assertTrue(all(command['config'] == str((sdk / '.emscripten').resolve()) for command in commands), commands)
        self.assertTrue((sdk / '.last-used').is_file())

    def sdk_switch_fixture(self):
        # Real CMake and the production shared-core runner; tiny host-compiler
        # SDKs have the same version and never use FetchContent or downloads.
        host_compiler = shutil.which('clang++')
        if not host_compiler:
            self.skipTest('Clang required for the --check-web compiler flags')
        self.base = self.base.resolve()
        self.project = self.project.resolve()
        sdk, first, _ = self.web_sdk_fixture(True)
        second_sdk = self.base / 'second-cache/emsdk' / sdk.name
        shutil.copytree(sdk, second_sdk)
        second = second_sdk / first.relative_to(sdk)
        (self.base / 'sdk-bin/cmake').unlink()
        (self.base / 'sdk-bin/cmake').symlink_to(shutil.which('cmake'))
        for name in ('make', 'c++', 'as', 'ld', 'ar', 'ranlib', 'ccache'):
            executable = shutil.which(name)
            if executable:
                (self.base / 'sdk-bin' / name).symlink_to(executable)
        for selected_sdk, toolchain in ((sdk, first), (second_sdk, second)):
            (selected_sdk / 'upstream/emscripten/emcc').chmod(0o755)
            compiler = selected_sdk / 'upstream/emscripten/em++'
            compiler.write_text('#!/bin/sh\nexec "' + host_compiler + '" "$@"\n', encoding='utf-8')
            compiler.chmod(0o755)
            toolchain.write_text('set(CMAKE_CXX_COMPILER "' + compiler.as_posix() + '")\n', encoding='utf-8')
        core = self.base / 'fixture-core'
        core.mkdir()
        (core / 'fixture.cpp').write_text('int fixture() { return 42; }\n', encoding='utf-8')
        (core / 'CMakeLists.txt').write_text(
            'cmake_minimum_required(VERSION 3.20)\n'
            'include("${CMAKE_BINARY_DIR}/tc_app_settings.cmake")\n'
            'project(core_fixture LANGUAGES CXX)\n'
            'add_library(TrussC STATIC fixture.cpp)\n', encoding='utf-8')
        self.web_core = self.base / 'shared-core/Release'
        runner = (ROOT / 'core/cmake/tc_build_core.cmake').as_posix()
        (self.project / 'settings.in').write_text(
            'set(CMAKE_TOOLCHAIN_FILE [=[@CMAKE_TOOLCHAIN_FILE@]=] CACHE FILEPATH "" FORCE)\n',
            encoding='utf-8')
        (self.project / 'request.in').write_text(''.join(
            'set(' + key + ' [=[' + value + ']=])\n' for key, value in {
                'root': self.web_core.parent.as_posix(), 'entry': self.web_core.as_posix(),
                'core': core.as_posix(), 'settings': '@CMAKE_BINARY_DIR@/settings.cmake',
                'web_toolchain': '@CMAKE_TOOLCHAIN_FILE@',
                'generator_args': '-G;Unix Makefiles',
            }.items()), encoding='utf-8')
        (self.project / 'CMakeLists.txt').write_text(
            'cmake_minimum_required(VERSION 3.20)\n'
            'project(sdk_switch LANGUAGES CXX)\n# TRUSSC_DIR fixture\n'
            'set(CMAKE_EXPORT_COMPILE_COMMANDS ON)\n'
            'add_executable(app src/main.cpp)\n'
            'file(APPEND "${CMAKE_BINARY_DIR}/configure-calls" "configure\\n")\n'
            'configure_file(settings.in settings.cmake @ONLY)\n'
            'configure_file(request.in request.cmake @ONLY)\n'
            'execute_process(COMMAND "${CMAKE_COMMAND}" -Drequest=${CMAKE_BINARY_DIR}/request.cmake '
            '-Dmode=configure -P "' + runner + '" COMMAND_ERROR_IS_FATAL ANY)\n'
            'add_custom_target(core_build ALL COMMAND "${CMAKE_COMMAND}" '
            '-Drequest=${CMAKE_BINARY_DIR}/request.cmake -Dmode=build -Dconfig=Release -P "' + runner + '")\n',
            encoding='utf-8')
        return first, second

    def assert_web_sdk(self, toolchain):
        for build in (self.project / 'build-web', self.web_core):
            cache = (build / 'CMakeCache.txt').read_text(encoding='utf-8')
            self.assertIn('CMAKE_TOOLCHAIN_FILE:', cache)
            self.assertIn(toolchain.as_posix(), cache)
            compilers = list((build / 'CMakeFiles').glob('*/CMakeCXXCompiler.cmake'))
            self.assertTrue(compilers)
            self.assertTrue(all(str(toolchain.parents[3] / 'em++') in p.read_text(encoding='utf-8')
                                for p in compilers))
            systems = list((build / 'CMakeFiles').glob('*/CMakeSystem.cmake'))
            self.assertTrue(systems)
            self.assertTrue(all(toolchain.as_posix() in p.read_text(encoding='utf-8') for p in systems))

    def test_web_sdk_switch_existing_locations_and_incremental_reuse(self):
        first, second = self.sdk_switch_fixture()
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assert_web_sdk(first)
        for build in (self.project / 'build-web', self.web_core):
            (build / 'CMakeFiles/old-sdk-state').touch()
        self.env['TRUSSC_CACHE_DIR'] = str(second.parents[7])
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assertEqual(report['output'].count('Emscripten SDK location changed'), 1, report)
        self.assert_web_sdk(second)
        for build in (self.project / 'build-web', self.web_core):
            self.assertFalse((build / 'CMakeFiles/old-sdk-state').exists())
            (build / 'CMakeFiles/same-sdk-state').touch()
        tracked = [p for root in (self.project / 'build-web', self.web_core) for p in root.rglob('*')
                   if p.suffix == '.o' or p.name in ('configure-calls', 'CMakeCache.txt')]
        self.assertTrue(any(p.suffix == '.o' for p in tracked))
        before = {p: p.stat().st_mtime_ns for p in tracked}
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assertNotIn('Emscripten SDK location changed', report['output'])
        self.assertEqual(before, {p: p.stat().st_mtime_ns for p in tracked})
        for build in (self.project / 'build-web', self.web_core):
            self.assertTrue((build / 'CMakeFiles/same-sdk-state').exists())

    def test_web_sdk_selection_precedence_and_check_web(self):
        first, second = self.sdk_switch_fixture()
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.env['EMSDK'] = str(second.parents[5])
        report = self.operate('sdk-web-check')
        self.assertTrue(report['success'], report)
        self.assertEqual(report['output'].count('Emscripten SDK location changed'), 1, report)
        self.assert_web_sdk(second)
        self.env.pop('EMSDK')
        # PATH takes precedence over the explicit cache root (still SDK A).
        (self.base / 'sdk-bin/emcc').symlink_to(second.parents[3] / 'emcc')
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assertNotIn('Emscripten SDK location changed', report['output'])
        self.assert_web_sdk(second)
        # EMSDK wins over PATH and the explicit cache.
        self.env['EMSDK'] = str(first.parents[5])
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assertEqual(report['output'].count('Emscripten SDK location changed'), 1, report)
        self.assert_web_sdk(first)

    def test_web_sdk_no_environment_selection_preserves_recorded_sdk(self):
        first, second = self.sdk_switch_fixture()
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.env.pop('EMSDK')
        self.env.pop('TRUSSC_CACHE_DIR')
        home = self.base / 'home'
        shutil.copytree(second.parents[7], home / '.trussc')
        self.env['HOME'] = str(home)
        presets = self.project / 'CMakePresets.json'
        data = json.loads(presets.read_text(encoding='utf-8'))
        data['configurePresets'][0]['toolchainFile'] = str(second)
        presets.write_text(json.dumps(data), encoding='utf-8')
        build = self.project / 'build-web'
        (build / 'CMakeFiles/keep-state').touch()
        calls = (build / 'configure-calls').read_bytes()
        for selection in (None, str(self.base / 'incomplete-cache')):
            if selection:
                self.env['TRUSSC_CACHE_DIR'] = selection
            report = self.operate('sdk-web-build')
            self.assertTrue(report['success'], report)
            self.assertNotIn('Emscripten SDK location changed', report['output'])
            self.assertTrue((build / 'CMakeFiles/keep-state').exists())
            self.assertEqual((build / 'configure-calls').read_bytes(), calls)
            self.assert_web_sdk(first)

    def test_web_sdk_symlinked_cache_root_preserves_recorded_spelling(self):
        first, _ = self.sdk_switch_fixture()
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        alias = self.base / 'cache-alias'
        alias.symlink_to(first.parents[7], target_is_directory=True)
        self.env['TRUSSC_CACHE_DIR'] = str(alias)
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assertNotIn('Emscripten SDK location changed', report['output'])
        self.assert_web_sdk(first)

    def test_web_sdk_switch_reports_when_shared_core_already_matches(self):
        first, second = self.sdk_switch_fixture()
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.env['EMSDK'] = str(second.parents[5])
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        # Model another app having already switched the shared entry, with
        # this project's cache still recording the previous SDK.
        cache = self.project / 'build-web/CMakeCache.txt'
        cache.write_text(cache.read_text(encoding='utf-8').replace(second.as_posix(), first.as_posix()),
                         encoding='utf-8')
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assertEqual(report['output'].count('Emscripten SDK location changed'), 1, report)
        self.assert_web_sdk(second)

    def test_web_sdk_missing_recorded_toolchain_switches(self):
        first, second = self.sdk_switch_fixture()
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        first.unlink()
        self.env['EMSDK'] = str(second.parents[5])
        report = self.operate('sdk-web-build')
        self.assertTrue(report['success'], report)
        self.assertEqual(report['output'].count('Emscripten SDK location changed'), 1, report)
        self.assert_web_sdk(second)

    def test_cached_sdk_environment_does_not_reach_native_build(self):
        _, _, calls = self.web_sdk_fixture(True)
        self.env.pop('EM_CONFIG', None)
        self.env.pop('EMSDK_PYTHON', None)
        presets = self.project / 'CMakePresets.json'
        data = json.loads(presets.read_text(encoding='utf-8'))
        data['configurePresets'].append({'name': self.preset, 'generator': 'Unix Makefiles',
                                         'binaryDir': '${sourceDir}/build-' + self.preset})
        data['buildPresets'].append({'name': self.preset, 'configurePreset': self.preset})
        presets.write_text(json.dumps(data), encoding='utf-8')
        report = self.operate()
        self.assertTrue(report['success'], report)
        commands = [json.loads(line) for line in calls.read_text(encoding='utf-8').splitlines()]
        self.assertTrue(commands)
        self.assertTrue(all(command['config'] is None and command['python'] is None for command in commands), commands)
        self.assertNotIn('EM_CONFIG', presets.read_text(encoding='utf-8'))
        self.assertNotIn('EMSDK_PYTHON', presets.read_text(encoding='utf-8'))

    def test_web_build_uses_confirmation_hook_before_configure(self):
        sdk, _, calls = self.web_sdk_fixture(False)
        report = self.operate('sdk-web-build')
        self.assertFalse(report['success'])
        self.assertTrue(report['fetchAsked'])
        self.assertIn('download was not approved', report['error'])
        self.assertFalse(calls.exists())
        self.assertFalse(sdk.exists())

    def test_empty_fetch_callback_keeps_missing_version_offline(self):
        (self.project / ".trussc-version").write_text("vMissing\n", encoding="utf-8")
        cache = self.base / "empty-cache"
        self.env["TRUSSC_CACHE_DIR"] = str(cache)
        # Run logs (and the registry cache) go to a scratch cache, never the user's.
        self.env["XDG_CACHE_HOME"] = str(self.base / "xdg-cache")
        report = self.operate()
        self.assertFalse(report["success"])
        self.assertIn("version is unavailable; run `trusscli update`", report["error"])
        self.assertNotIn("Download now?", report["output"])
        self.assertFalse((cache / "versions/TrussC-org/TrussC/vMissing").exists())

    def operate(self, mode="build", *args):
        result = subprocess.run([str(self.driver), mode, str(self.project), *args],
                                env=self.env, capture_output=True, text=True, encoding="utf-8", timeout=40)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stderr, "")
        report = json.loads(result.stdout)
        self.assertTrue(report["cwdRestored"])
        self.assertTrue(report["cwdUnchangedDuringProcess"])
        if mode not in ("noisy", "run-noisy"):
            self.assertEqual(report["logs"], [event["message"] for event in report["events"]])
        return report

    @unittest.skipUnless(sys.platform == 'linux', 'checks Linux owned-child reaping')
    def test_native_cli_sigterm_reaps_child(self):
        import signal
        import time
        self.env['TRUSSC_DIR'] = str(ROOT)
        pid_file = self.base / 'app-pid'
        (self.project / 'src/main.cpp').write_text(
            '#include <unistd.h>\n#include <fstream>\nint main() {\n'
            f' std::ofstream("{pid_file.as_posix()}") << getpid() << std::endl;\n'
            ' for (;;) pause();\n}\n', encoding='utf-8')
        process = subprocess.Popen([str(CLI), 'run', '-p', str(self.project)], env=self.env,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE, encoding='utf-8')
        child_pid = None
        try:
            deadline = time.monotonic() + 40
            while not pid_file.exists() or not pid_file.read_text(encoding='utf-8').strip():
                self.assertIsNone(process.poll(), 'CLI exited before app started')
                self.assertLess(time.monotonic(), deadline, 'app did not start')
                time.sleep(0.02)
            child_pid = int(pid_file.read_text(encoding='utf-8'))
            process.send_signal(signal.SIGTERM)
            stdout, stderr = process.communicate(timeout=15)
            self.assertEqual(process.returncode, -signal.SIGTERM, stdout + stderr)
            self.assertFalse(Path(f'/proc/{child_pid}').exists(), 'child was not reaped')
        finally:
            if process.poll() is None:
                process.kill()
            process.communicate()
            if child_pid and Path(f'/proc/{child_pid}').exists():
                os.kill(child_pid, signal.SIGKILL)

    def test_run_log_contains_app_output_and_is_overwritten(self):
        # One build, two runs: the app prints a token file, so the second run
        # differs without depending on a rebuild.
        token = self.base / "run-token.txt"
        source = self.project / "src/main.cpp"
        source.write_text('#include <cstdio>\nint main() { char line[64] = {};\n'
                          f'FILE* f = fopen("{token.as_posix()}", "r");\n'
                          'if (f) { fgets(line, sizeof line, f); fclose(f); }\n'
                          'printf("%s stdout\\n", line); fprintf(stderr, "%s stderr\\n", line); }\n',
                          encoding="utf-8")
        token.write_text("first", encoding="utf-8")
        report = self.operate("run")
        self.assertTrue(report["success"], report)
        log = self.build_dir / "run-monitor.log"
        self.assertEqual(set(log.read_text(encoding="utf-8").splitlines()), {"first stdout", "first stderr"})
        token.write_text("second", encoding="utf-8")
        report = self.operate("run")
        self.assertTrue(report["success"], report)
        self.assertEqual(set(log.read_text(encoding="utf-8").splitlines()), {"second stdout", "second stderr"})

    def test_configure_build_type_and_compile_failure(self):
        report = self.operate("build", "Release")
        self.assertTrue(report["success"], report)
        self.assertIn("Built target sample", report["output"])
        self.assertTrue(self.app.is_file())
        self.assertEqual(report["phases"], [0, 1])
        self.assertTrue(report["progress"])
        self.assertEqual(report["progress"][-1]["compiled"], 1)
        report = self.operate("build", "Debug")
        self.assertTrue(report["success"], report)
        self.assertIn("CMAKE_BUILD_TYPE:STRING=Debug", (self.build_dir / "CMakeCache.txt").read_text(encoding="utf-8"))
        (self.project / "src/main.cpp").write_text("compile_error\n", encoding="utf-8")
        # Make 3.81 compares whole seconds; force this rewrite past the object.
        modified = time.time() + 2
        os.utime(self.project / "src/main.cpp", (modified, modified))
        report = self.operate()
        self.assertFalse(report["success"])
        self.assertFalse(report["stopped"])
        self.assertNotEqual(report["exitCode"], 0)
        self.assertIn("error:", (self.build_dir / "build.log").read_text(encoding="utf-8"))
        diagnostic = report["progress"][-1]
        self.assertIn("error:", diagnostic["firstError"])
        self.assertIn("main.cpp:1", diagnostic["location"])
        self.assertIn(diagnostic["firstError"], report["output"])

    def test_configure_fatal_error_keeps_original_strip_diagnostic(self):
        with (self.project / "CMakeLists.txt").open("a", encoding="utf-8") as stream:
            stream.write('message(FATAL_ERROR "WORKSHOP_CONFIGURE_FAILURE: missing WorkshopSDK")\n')
        report = self.operate()
        self.assertFalse(report["success"])
        self.assertEqual(report["phases"], [0])
        diagnostic = report["progress"][-1]["firstError"]
        self.assertIn("CMake Error at CMakeLists.txt:", diagnostic)
        self.assertIn("WORKSHOP_CONFIGURE_FAILURE: missing WorkshopSDK", diagnostic)
        self.assertIn(diagnostic, report["output"])

    def test_build_parallel_budget_reaches_nested_commands(self):
        (self.project / "budget.cmake").write_text(
            'file(WRITE "${CMAKE_CURRENT_LIST_DIR}/budget.txt" "$ENV{CMAKE_BUILD_PARALLEL_LEVEL}")\n',
            encoding="utf-8")
        with (self.project / "CMakeLists.txt").open("a", encoding='utf-8') as recipe:
            recipe.write('add_custom_target(budget ALL COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/budget.cmake")\n')
        self.env.update(CMAKE_BUILD_PARALLEL_LEVEL="8", MAKEFLAGS="-j8")
        report = self.operate()
        self.assertTrue(report["success"], report)
        # The driver requests one job, overriding the inherited defaults.
        self.assertEqual((self.project / "budget.txt").read_text(encoding='utf-8'), "1")

    @unittest.skipUnless(sys.platform == "linux", "fake tools on PATH")
    def test_update_build_and_run_in_special_character_path(self):
        folder = self.base / "a&b space 日本語 $(touch MARKER) `touch MARKER`"
        folder.mkdir()
        self.project = self.project.rename(folder / "sample")
        (self.project / "CMakeLists.txt").write_text("# TRUSSC_DIR\n", encoding="utf-8")
        self.build_dir = self.project / "build-linux"
        self.app = self.project / "bin/sample"
        self.app.parent.mkdir()
        self.app.write_text('#!/bin/sh\nprintf "app ran\\n"\n', encoding="utf-8")
        self.app.chmod(0o755)
        framework = self.base / "framework"
        (framework / "core/cmake").mkdir(parents=True)
        (framework / "core/cmake/trussc_app.cmake").touch()
        fake_bin = self.base / "fake-bin"
        fake_bin.mkdir()
        cmake = fake_bin / "cmake"
        cmake.write_text(f'#!{sys.executable}\n' + '''import json, os, sys
from pathlib import Path
with open(os.environ["CMAKE_CALLS"], "a", encoding="utf-8") as log:
    log.write(json.dumps([os.getcwd(), sys.argv[1:]]) + "\\n")
build = Path("build-linux")
if "--preset" in sys.argv:
    build.mkdir(exist_ok=True)
    (build / "Makefile").touch()
    (build / "CMakeCache.txt").write_text("CMAKE_BUILD_TYPE:STRING=RelWithDebInfo\\n")
elif "--build" not in sys.argv:
    sys.exit(2)
''', encoding="utf-8")
        cmake.chmod(0o755)
        ninja = fake_bin / "ninja"
        ninja.write_text('#!/bin/sh\necho 1.11.1\n', encoding="utf-8")
        ninja.chmod(0o755)
        calls_path = self.base / "cmake-calls.jsonl"
        self.env.update(PATH=str(fake_bin), TRUSSC_DIR=str(framework),
                        CMAKE_CALLS=str(calls_path))
        # Direct update uses the generator executor. Missing metadata on build
        # uses ProjectBuild's command runner for the same configure operation.
        for mode in ("update", "build", "run"):
            if mode == "build":
                (self.project / "CMakeLists.txt").unlink()
                (self.project / "CMakePresets.json").unlink()
            report = self.operate(mode)
            self.assertTrue(report["success"], report)
            if mode == "run":
                self.assertIn("app ran", report["output"])
        self.assertFalse((self.base / "MARKER").exists())
        self.assertFalse((self.project / "MARKER").exists())
        calls = [json.loads(line) for line in calls_path.read_text(encoding="utf-8").splitlines()]
        self.assertEqual(len(calls), 4, calls)
        self.assertTrue(all(cwd == str(self.project) for cwd, _ in calls), calls)
        self.assertEqual([args for _, args in calls[:2]],
                         [["--preset", "linux"], ["--preset", "linux"]])
        self.assertTrue(all(args[args.index("--build"):args.index("--build")+3] == ["--build", "--preset", "linux"]
                            for _, args in calls[2:]), calls)

    def child_fixture(self, ignore=False, parent_exits=False):
        fake = self.base / "fake-bin"
        fake.mkdir()
        script = fake / "build-tool"
        script.write_text(f'''#!{sys.executable}
import os, signal, sys, time
# The build call (-f Makefile) and execute_process (no arguments) act;
# any other call is a CMake probe of the make program.
with open(os.environ["CHILD_PIDS"] + ".calls", "a") as calls:
    calls.write(repr(sys.argv[1:]) + "\\n")
if sys.argv[1:] and "-f" not in sys.argv[1:]:
    print("GNU Make 4.3")
    sys.exit(0)
ignore = {ignore!r}
parent_exits = {parent_exits!r}
child = 0
def finish(number, frame):
    open(os.environ["STOP_MARKERS"] + str(os.getpid()), "w").close()
    if child and not parent_exits:
        os.waitpid(child, 0)
    sys.exit(0)
for number in (signal.SIGINT, signal.SIGTERM):
    signal.signal(number, signal.SIG_IGN if ignore else finish)
read_end, write_end = os.pipe()
child = os.fork()
if child == 0:
    os.close(read_end)
    if parent_exits:
        signal.signal(signal.SIGTERM, signal.SIG_IGN)
    os.write(write_end, b"ready")
    os.close(write_end)
    while True: signal.pause()
os.close(write_end)
os.read(read_end, 5)
os.close(read_end)
open(os.environ["CHILD_PIDS"], "w").write(str(os.getpid()) + " " + str(child))
print("READY", flush=True)
open(os.environ["CHILD_READY"], "w").close()
while True: signal.pause()
''', encoding="utf-8")
        script.chmod(0o755)
        build = self.build_dir
        build.mkdir()
        (build / "Makefile").touch()
        # Let the real CMake launch the fixture, including when macOS selects
        # CMake by absolute path instead of searching PATH.
        (build / "CMakeCache.txt").write_text(
            "CMAKE_BUILD_TYPE:STRING=RelWithDebInfo\n"
            "CMAKE_GENERATOR:INTERNAL=Unix Makefiles\n"
            "CMAKE_PROJECT_NAME:STATIC=sample\n"
            f"CMAKE_MAKE_PROGRAM:FILEPATH={script}\n", encoding="utf-8")
        self.pids = self.base / "pids"
        self.ready = self.base / "ready"
        self.env.update(CHILD_PIDS=str(self.pids), CHILD_READY=str(self.ready),
                        STOP_MARKERS=str(self.base / "stopped-"))

    def fixture_calls(self):
        calls = Path(str(self.pids) + ".calls")
        return "build-tool calls:\n" + (calls.read_text(encoding="utf-8") if calls.exists() else "(none)\n")

    def assert_children_exited(self):
        for pid in map(int, self.pids.read_text(encoding="utf-8").split()):
            def ended():
                # One snapshot: both a vanished PID and a zombie have exited.
                result = subprocess.run(["ps", "-o", "stat=", "-p", str(pid)],
                                        capture_output=True, text=True, encoding="utf-8", timeout=5)
                self.assertIn(result.returncode, (0, 1), result.stderr)
                state = result.stdout.strip()
                return not state or state.startswith("Z")
            wait_for(ended)

    def test_request_stop_returns_stopped_result(self):
        self.child_fixture()
        report = self.operate("stop")
        self.assertFalse(report["success"])
        self.assertTrue(report["stopped"])
        self.assertEqual(report["exitCode"], -1)
        self.assert_children_exited()
        for pid in self.pids.read_text(encoding="utf-8").split():
            self.assertTrue((self.base / ("stopped-" + pid)).exists())

    def test_still_running_needs_explicit_force_stop(self):
        self.child_fixture(ignore=True)
        with subprocess.Popen([sys.executable, "-c", "import signal; signal.pause()"],
                              start_new_session=True) as unrelated:
            try:
                report = self.operate("force")
                self.assertIsNone(unrelated.poll())
            finally:
                unrelated.terminate()
                unrelated.wait()
        self.assertTrue(report["stillRunning"])
        self.assertTrue(report["stopped"])
        self.assertEqual(report["exitCode"], -1)
        self.assert_children_exited()

    def test_automatic_update_uses_the_build_cancel_handle(self):
        self.child_fixture()
        framework = self.base / "framework"
        (framework / "core/cmake").mkdir(parents=True)
        (framework / "core/cmake/trussc_app.cmake").write_text(
            'execute_process(COMMAND "' + str(self.base / "fake-bin/build-tool") + '")\n'
            'function(trussc_app)\nendfunction()\n', encoding="utf-8")
        self.env["TRUSSC_DIR"] = str(framework)
        (self.project / "CMakeLists.txt").unlink()
        (self.project / "CMakePresets.json").unlink()
        report = self.operate("stop")
        self.assertTrue(report["stopped"], report)
        self.assertFalse(report["success"])
        self.assertIn("Build files not found", report["output"])
        self.assert_children_exited()

    def test_stop_tracks_survivor_after_parent_exits_without_waiting(self):
        self.child_fixture(parent_exits=True)
        report = self.operate("force-orphan")
        self.assertTrue(report["stillRunning"], report)
        self.assertTrue(report["parentExitedAfterStop"], report)
        self.assertTrue(report["survivorBeforeForce"], report)
        self.assertTrue(report["stopped"])
        self.assertFalse(report["success"])
        self.assert_children_exited()

    def test_cli_terminal_group_sigint_and_sigterm_reach_build_grandchild(self):
        self.child_fixture()
        for number in (signal.SIGINT, signal.SIGTERM):
            with self.subTest(signal=number):
                self.pids.unlink(missing_ok=True)
                self.ready.unlink(missing_ok=True)
                with subprocess.Popen([str(CLI), "build", "-p", str(self.project), "--verbose", "-j1"],
                                      env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                      start_new_session=True, text=True, encoding="utf-8") as process:
                    try:
                        # The file can appear before CMake/trusscli forward READY.
                        # Observe the output before terminating that forwarding path.
                        output = b""
                        def received_ready():
                            nonlocal output
                            if select.select([process.stdout], [], [], 0)[0]:
                                data = os.read(process.stdout.fileno(), 4096)
                                self.assertTrue(data, output)
                                output += data
                            return b"READY\n" in output
                        try:
                            wait_for(received_ready)
                        except AssertionError:
                            self.fail("READY was not forwarded: " + repr(output) + "\n" + self.fixture_calls())
                        os.killpg(process.pid, number)
                        remaining, _ = process.communicate(timeout=20)
                        output = output.decode("utf-8") + remaining
                        self.assertEqual(process.returncode, -number, output)
                        self.assertIn("READY", output)
                        self.assert_children_exited()
                    finally:
                        if process.poll() is None:
                            os.killpg(process.pid, signal.SIGKILL)
                            process.wait()

    def test_cli_build_and_regeneration_can_read_terminal(self):
        import pty
        self.child_fixture()
        script = self.base / "fake-bin/build-tool"
        script.write_text(f'''#!{sys.executable}
import os, sys
from pathlib import Path
# The build call (-f Makefile) and execute_process (no arguments) act;
# any other call is a CMake probe of the make program.
with open(os.environ["CHILD_PIDS"] + ".calls", "a") as calls:
    calls.write(repr(sys.argv[1:]) + "\\n")
if sys.argv[1:] and "-f" not in sys.argv[1:]:
    print("GNU Make 4.3")
    sys.exit(0)
marker = Path(os.environ["CHILD_READY"])
if not marker.exists():
    Path(str(marker) + ".prompt").touch()
    print("READ_READY", flush=True)
    assert sys.stdin.readline() == "terminal input\\n"
    print("READ_DONE", flush=True)
    marker.touch()
''', encoding="utf-8")
        for regenerate in (False, True):
            with self.subTest(regeneration=regenerate):
                self.ready.unlink(missing_ok=True)
                prompt = Path(str(self.ready) + ".prompt")
                prompt.unlink(missing_ok=True)
                if regenerate:
                    framework = self.base / "framework"
                    (framework / "core/cmake").mkdir(parents=True)
                    (framework / "core/cmake/trussc_app.cmake").write_text(
                        'execute_process(COMMAND "' + str(script) + '")\n'
                        'function(trussc_app)\nendfunction()\n', encoding="utf-8")
                    self.env["TRUSSC_DIR"] = str(framework)
                    (self.project / "CMakeLists.txt").unlink()
                    (self.project / "CMakePresets.json").unlink()
                pid, terminal = pty.fork()
                if pid == 0:
                    os.execve(str(CLI), [str(CLI), "build", "-p", str(self.project), "--verbose", "-j1"], self.env)
                output = b""
                sent = False
                status = None
                ended = 0
                terminal_closed = False
                try:
                    deadline = time.monotonic() + 20
                    while time.monotonic() < deadline:
                        if not terminal_closed and select.select([terminal], [], [], 0.05)[0]:
                            try:
                                data = os.read(terminal, 4096)
                                output += data
                                terminal_closed = not data
                            except OSError as error:
                                if error.errno != errno.EIO:
                                    raise
                                terminal_closed = True  # Linux PTY EOF; macOS returns b"".
                        if prompt.exists() and not sent:
                            os.write(terminal, b"terminal input\n")
                            sent = True
                        if not ended:
                            ended, status = os.waitpid(pid, os.WNOHANG)
                        # Child exit can precede reading its final PTY output.
                        if ended and terminal_closed:
                            break
                    else:
                        self.fail("terminal read did not complete: " + repr(output))
                    self.assertEqual(os.waitstatus_to_exitcode(status), 0, output)
                    self.assertIn(b"READ_DONE", output, self.fixture_calls())
                finally:
                    os.close(terminal)
                    try:
                        os.killpg(pid, signal.SIGKILL)
                    except ProcessLookupError:
                        pass
                    if status is None or not ended:
                        os.waitpid(pid, 0)

    def test_retained_log_is_bounded_while_callback_and_file_are_complete(self):
        self.child_fixture()
        script = self.base / "fake-bin/build-tool"
        for lines, width in ((20000, 256), (40000, 8)):
            with self.subTest(lines=lines, width=width):
                script.write_text(f'''#!{sys.executable}
import sys
sys.stdout.write("FIRST_OUTPUT\\n" + ("x" * {width} + "\\n") * {lines} + "LAST_OUTPUT\\n")
''', encoding="utf-8")
                report = self.operate("noisy")
                self.assertTrue(report["success"], report["error"])
                self.assertLessEqual(sum(len(line) for line in report["logs"]), 2 * 1024 * 1024)
                self.assertLessEqual(len(report["logs"]), 32768)
                self.assertEqual(report["logs"][0], "[Earlier build output truncated]\n")
                self.assertNotIn("FIRST_OUTPUT", "".join(report["logs"]))
                self.assertIn("LAST_OUTPUT", "".join(report["logs"]))
                full = "FIRST_OUTPUT\n" + ("x" * width + "\n") * lines + "LAST_OUTPUT\n"
                self.assertIn(full, report["output"])
                self.assertEqual(report["output"], "".join(event["message"] for event in report["events"]))
                self.assertEqual((self.build_dir / "build.log").read_text(encoding="utf-8"), full)

    def run_fixture(self, ignore=False):
        self.child_fixture(ignore=ignore)
        app = self.app
        app.parent.mkdir(parents=True)
        app.write_bytes((self.base / "fake-bin/build-tool").read_bytes())
        app.chmod(0o755)
        (self.base / "fake-bin/build-tool").write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")

    def test_run_streams_app_output_and_returns_exit_status(self):
        for code in (0, 7):
            with self.subTest(code=code):
                (self.project / "src/main.cpp").write_text(
                    '#include <cstdio>\nint main() {\n'
                    'puts("APP_STDOUT"); fflush(stdout);\n'
                    'fputs("APP_STDERR\\n", stderr);\n'
                    f'return {code}; }}\n', encoding="utf-8")
                modified = max(time.time(), self.app.stat().st_mtime if self.app.exists() else 0) + 3
                os.utime(self.project / "src/main.cpp", (modified, modified))
                # Make 3.81 compares whole seconds: an object rebuilt in the same second as the
                # previous link would look no newer than the binary and skip the relink, so the
                # old binary would run. Age the binary so the new object always relinks.
                if self.app.exists():
                    old = time.time() - 10
                    os.utime(self.app, (old, old))
                report = self.operate("run")
                self.assertEqual(report["success"], code == 0, report)
                self.assertEqual(report["exitCode"], code)
                self.assertFalse(report["stopped"])
                self.assertEqual(report["phases"][-2:], [2, 3])
                self.assertIn("Launching sample ...\nAPP_STDOUT\nAPP_STDERR\n", report["output"])
        (self.project / "src/main.cpp").write_text("compile_error\n", encoding="utf-8")
        modified = time.time() + 2
        os.utime(self.project / "src/main.cpp", (modified, modified))
        report = self.operate("run")
        self.assertFalse(report["success"])
        self.assertNotIn("Launching sample", report["output"])
        self.assertNotIn(2, report["phases"])
        self.assertNotIn(3, report["phases"])

    def test_run_retained_output_is_bounded_but_callback_is_complete(self):
        self.run_fixture()
        app = self.app
        app.write_text(f'#!{sys.executable}\n'
                       'print("FIRST_APP_OUTPUT")\n'
                       'print("x" * (3 * 1024 * 1024))\n'
                       'print("LAST_APP_OUTPUT")\n', encoding="utf-8")
        report = self.operate("run-noisy")
        self.assertTrue(report["success"], report["error"])
        self.assertLessEqual(sum(len(line) for line in report["logs"]), 2 * 1024 * 1024)
        self.assertLessEqual(len(report["logs"]), 32768)
        self.assertEqual(report["logs"][0], "[Earlier run output truncated]\n")
        self.assertNotIn("FIRST_APP_OUTPUT", "".join(report["logs"]))
        self.assertIn("LAST_APP_OUTPUT", "".join(report["logs"]))
        self.assertIn("FIRST_APP_OUTPUT", report["output"])
        self.assertEqual(report["output"], "".join(event["message"] for event in report["events"]))

    def test_run_reports_missing_binary(self):
        self.child_fixture()
        (self.base / "fake-bin/build-tool").write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
        report = self.operate("run")
        self.assertFalse(report["success"])
        self.assertEqual(report["exitCode"], 1)
        self.assertIn("built binary not found", report["error"])

    @unittest.skipUnless(sys.platform == "linux", "X11/labwc session launch is Linux-only")
    def test_run_display_session_launcher_and_spawn_failure(self):
        self.run_fixture()
        app = self.app
        app.write_text("#!/bin/sh\nprintf 'SESSION_APP\\n'\n", encoding="utf-8")
        arguments = self.base / "session-arguments"
        self.env["SESSION_ARGS"] = str(arguments)
        (self.base / "fake-bin/cmake").symlink_to(shutil.which("cmake"))
        labwc = self.base / "fake-bin/labwc"
        labwc.write_text(f'''#!{sys.executable}
import json, os, sys
from pathlib import Path
script = Path(sys.argv[2])
Path(os.environ["SESSION_ARGS"]).write_text(json.dumps(
    [sys.argv[1], str(script), script.parent.stat().st_mode & 0o777]))
os.execv(str(script), [str(script)])
''', encoding="utf-8")
        labwc.chmod(0o755)
        self.env["PATH"] = str(self.base / "fake-bin") + os.pathsep + self.env["PATH"]
        report = self.operate("run", "", "labwc")
        self.assertTrue(report["success"], report)
        self.assertIn("Launching via labwc Wayland session ...\nSESSION_APP\n", report["output"])
        self.assert_labwc_temp_files_removed(arguments)
        # No X server or display socket is created by this spawn-failure fixture.
        self.env["PATH"] = str(self.base / "fake-bin")
        report = self.operate("run", "", "x11")
        self.assertFalse(report["success"])
        self.assertEqual(report["exitCode"], -1)
        self.assertIn("failed to spawn xinit", report["error"])

    def assert_session_temp_removed(self, script, mode):
        script = Path(script)
        self.assertEqual(script.parent.parent, Path("/tmp"))
        self.assertRegex(script.parent.name, r"^trusscli-session-[A-Za-z0-9]{6}$")
        self.assertEqual(mode, 0o700)
        self.assertFalse(script.exists())
        self.assertFalse(script.parent.exists())

    def assert_labwc_temp_files_removed(self, arguments):
        option, script, mode = json.loads(arguments.read_text(encoding="utf-8"))
        self.assertEqual(option, "-S")
        self.assert_session_temp_removed(script, mode)

    @unittest.skipUnless(sys.platform == "linux", "labwc session launch is Linux-only")
    def test_run_labwc_prefers_app_status_and_falls_back_without_status(self):
        # Exercise spaces, a single quote, and CR in the app path.
        parent = self.base / "owner's projects\r"
        parent.mkdir()
        self.project = self.project.rename(parent / "sample")
        self.build_dir = self.project / ("build-" + self.preset)
        self.app = self.project / "bin/sample"
        self.run_fixture()
        arguments = self.base / "session-arguments"
        self.env["SESSION_ARGS"] = str(arguments)
        labwc = self.base / "fake-bin/labwc"
        labwc.write_text(f'''#!{sys.executable}
import json, os, resource, signal, subprocess, sys
from pathlib import Path
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
script = Path(sys.argv[2])
Path(os.environ["SESSION_ARGS"]).write_text(json.dumps(
    [sys.argv[1], str(script), script.parent.stat().st_mode & 0o777]))
mode = os.environ["LABWC_MODE"]
if mode == "crash":
    subprocess.run([sys.argv[2]], check=False)
    os.kill(os.getpid(), signal.SIGSEGV)
if mode == "invalid":
    Path(sys.argv[2]).with_suffix(".rc").write_text("invalid\\n")
if mode in ("boundary", "long"):
    script.with_suffix(".rc").write_text("3" + " " * (15 if mode == "boundary" else 16))
sys.exit(7)
''', encoding="utf-8")
        labwc.chmod(0o755)
        self.env["PATH"] = str(labwc.parent) + os.pathsep + self.env["PATH"]
        for mode, app_code in (("crash", 0), ("crash", 3), ("skip", 0), ("invalid", 0),
                               ("boundary", 3), ("long", 0)):
            with self.subTest(mode=mode, app_code=app_code):
                self.env["LABWC_MODE"] = mode
                self.app.write_text("#!/bin/sh\nprintf 'APP_STDOUT\\n'\n"
                                    "printf 'APP_STDERR\\n' >&2\n"
                                    f"exit {app_code}\n", encoding="utf-8")
                report = self.operate("run", "", "labwc")
                expected = app_code if mode in ("crash", "boundary") else 7
                self.assertEqual(report["exitCode"], expected, report)
                self.assertEqual(report["success"], expected == 0, report)
                self.assertFalse(report["stopped"])
                for marker in ("APP_STDOUT", "APP_STDERR"):
                    if mode == "crash":
                        self.assertIn(marker, report["output"])
                    else:
                        self.assertNotIn(marker, report["output"])
                self.assert_labwc_temp_files_removed(arguments)

    @unittest.skipUnless(sys.platform == "linux", "X11 session launch is Linux-only")
    def test_run_x11_busy_display_rejects_socket_or_lock_before_launch(self):
        self.run_fixture()
        marker = self.base / "unexpected-launch"
        self.env["UNEXPECTED_LAUNCH"] = str(marker)
        for binary in (self.app, self.base / "fake-bin/xinit", self.base / "fake-bin/xhost"):
            binary.write_text('#!/bin/sh\nprintf launched >> "$UNEXPECTED_LAUNCH"\n', encoding="utf-8")
            binary.chmod(0o755)
        self.env["PATH"] = str(self.base / "fake-bin") + os.pathsep + self.env["PATH"]
        for entries in (("X0",), (".X0-lock",), ("X0", ".X0-lock")):
            with self.subTest(entries=entries):
                for entry in entries:
                    (self.x11_directory / entry).touch()
                try:
                    report = self.operate("run", "", "x11")
                    self.assertFalse(report["success"], report)
                    self.assertNotEqual(report["exitCode"], 0)
                    self.assertFalse(report["stopped"])
                    self.assertIn("display :0 is already in use (is a desktop running?)", report["error"])
                    self.assertIn("--session x11 is for a machine without a desktop session.", report["error"])
                    self.assertNotIn("Launching via xinit", report["output"])
                    self.assertFalse(marker.exists(), report)
                finally:
                    for entry in entries:
                        (self.x11_directory / entry).unlink()

    @unittest.skipUnless(sys.platform == "linux", "X11 session launch is Linux-only")
    def test_run_xinit_timeout_reaps_cooperative_and_stubborn_children(self):
        self.run_fixture()
        child_info = self.base / "xinit-child.json"
        self.env["XINIT_CHILD_INFO"] = str(child_info)
        xinit = self.base / "fake-bin/xinit"
        self.env["PATH"] = str(xinit.parent) + os.pathsep + self.env["PATH"]
        for ignore_term in (False, True):
            with self.subTest(ignore_term=ignore_term):
                xinit.write_text(f'''#!{sys.executable}
import json, os, signal, sys
from pathlib import Path
def on_term(*_):
    with open(os.environ["XINIT_CHILD_INFO"] + ".term", "w") as marker:
        marker.write("term")
    if not {ignore_term!r}:
        sys.exit(0)
signal.signal(signal.SIGTERM, on_term)
with open(os.environ["XINIT_CHILD_INFO"], "w") as info:
    json.dump([os.getpid(), sys.argv[1], Path(sys.argv[1]).parent.stat().st_mode & 0o777], info)
while True:
    signal.pause()
''', encoding="utf-8")
                xinit.chmod(0o755)
                term_marker = Path(str(child_info) + ".term")
                try:
                    # run returns only after trusscli has reaped xinit, so the
                    # child's PID is never signaled from here.
                    report = self.operate("run", "", "x11")
                    self.assertFalse(report["success"])
                    self.assertIn("X server did not start within 6 seconds", report["error"])
                    _, xinitrc, mode = json.loads(child_info.read_text(encoding="utf-8"))
                    # Both children got SIGTERM first; the stubborn one was then killed.
                    self.assertEqual(term_marker.read_text(encoding="utf-8"), "term")
                    self.assert_session_temp_removed(xinitrc, mode)
                finally:
                    child_info.unlink(missing_ok=True)
                    term_marker.unlink(missing_ok=True)

    def dist_fixture(self, ignore=False, step="cmake"):
        self.child_fixture(ignore=ignore)
        self.env["TRUSSC_DIR"] = str(ROOT)
        self.app.parent.mkdir(parents=True)
        shutil.copy2(sys.executable, self.app)
        # Packaging and build-stop commands use fake tools found through PATH.
        self.env["PATH"] = str(self.base / "fake-bin") + os.pathsep + self.env["PATH"]
        self.env["DIST_STEP"] = step
        for tool in ("cmake", "strip", "dpkg-shlibdeps", "dpkg-deb"):
            script = (self.base / "fake-bin/build-tool").read_text(encoding="utf-8")
            script = script.replace('if sys.argv[1:] and "-f" not in sys.argv[1:]:', 'if False:')
            first, rest = script.split("\n", 1)
            (self.base / "fake-bin" / tool).write_text(first + "\n" +
                'import os, sys\nfrom pathlib import Path\n'
                'if Path(sys.argv[0]).name != os.environ["DIST_STEP"]:\n'
                '    sys.exit(0)\n'
                'if Path(sys.argv[0]).name == "cmake" and sys.argv[1:3] == ["-E", "tar"]:\n'
                '    (Path(sys.argv[3]) / sys.argv[-2]).write_text("partial archive")\n'
                + rest, encoding="utf-8")
            (self.base / "fake-bin" / tool).chmod(0o755)

    @unittest.skipUnless(host_uses_deb() and all(shutil.which(tool) for tool in
                         ("dpkg-deb", "dpkg-shlibdeps", "strip")), "requires Debian packaging tools")
    def test_deb_permissions_and_missing_author(self):
        self.env["TRUSSC_DIR"] = str(ROOT)
        self.app.parent.mkdir(parents=True)
        shutil.copy2('/bin/true', self.app)
        data = self.app.parent / 'data'
        data.mkdir()
        (data / 'readme.txt').write_text('asset', encoding='utf-8')
        (data / 'helper.sh').write_text('#!/bin/sh\nexit 0\n', encoding='utf-8')
        for directory in (self.app.parent, data):
            directory.chmod(0o775)
        self.app.chmod(0o775)
        (data / 'readme.txt').chmod(0o664)
        (data / 'helper.sh').chmod(0o775)
        (data / 'readme-link').symlink_to('readme.txt')
        advice = 'No author in pack.json: the installer has no copyright line. Set "author" to fill it in.'
        for author in (None, '', 'Example Studio'):
            with self.subTest(author=author):
                config = {} if author is None else {'author': author}
                (self.project / 'pack.json').write_text(json.dumps(config), encoding='utf-8')
                result = subprocess.run([str(self.driver), 'pack-installer', str(self.project)],
                                        env=self.env, capture_output=True, text=True, encoding="utf-8", errors="replace", umask=0o002, check=True)
                report = json.loads(result.stdout)
                self.assertTrue(report['success'], report)
                self.assertEqual(report['output'].count(advice), 0 if author else 1)
                package = next((self.project / 'pack').glob('*.deb'))
                listing = subprocess.check_output(['dpkg-deb', '-c', str(package)], text=True, encoding="utf-8", errors="replace")
                modes = {}
                for line in listing.splitlines():
                    fields = line.split()
                    mode, owner, path = fields[0], fields[1], fields[5]
                    self.assertEqual(owner, 'root/root', line)
                    modes[path] = mode
                    if mode.startswith('d'):
                        self.assertEqual(mode, 'drwxr-xr-x', line)
                    elif mode.startswith('-'):
                        expected = '-rwxr-xr-x' if 'x' in mode else '-rw-r--r--'
                        self.assertEqual(mode, expected, line)
                self.assertEqual(modes['./opt/sample/sample'], '-rwxr-xr-x')
                self.assertEqual(modes['./opt/sample/data/helper.sh'], '-rwxr-xr-x')
                self.assertEqual(modes['./opt/sample/data/readme.txt'], '-rw-r--r--')
                self.assertTrue(modes['./opt/sample/data/readme-link'].startswith('l'))
                self.assertTrue(modes['./usr/bin/sample'].startswith('l'))
                self.assertEqual(self.app.stat().st_mode & 0o777, 0o775)
                self.assertEqual((data / 'readme.txt').stat().st_mode & 0o777, 0o664)
        (self.project / 'pack.json').write_text('{}', encoding='utf-8')
        report = self.operate('pack')
        self.assertNotIn(advice, report['output'])

    def windows_symbols(self):
        result = subprocess.run([str(self.driver), 'windows-symbols', str(self.project)],
                                capture_output=True, text=True, encoding="utf-8", errors="replace", check=True)
        report = json.loads(result.stdout)
        self.assertTrue(report['success'], report)
        return report

    def test_windows_symbols_skip_same_stem_without_codeview(self):
        binary = self.project / 'bin'
        binary.mkdir()
        (binary / 'sample.exe').write_bytes(pe_fixture())
        (binary / 'sample.pdb').write_bytes(b'stale symbols')
        report = self.windows_symbols()
        self.assertEqual(report['symbols'], [])
        self.assertIn('Skipped stale PDB sample.pdb', '\n'.join(report['warnings']))
        self.assertEqual(report['symbolsDir'], '')
        self.assertFalse(list((self.project / 'pack').glob('*-symbols')))

    def test_windows_symbols_copy_codeview_matches(self):
        binary = self.project / 'bin'
        (binary / 'plugins').mkdir(parents=True)
        (binary / 'sample.exe').write_bytes(pe_fixture(r'C:\build\renamed.PDB'))
        (binary / 'library.DLL').write_bytes(pe_fixture('library.pdb', pe32=True))
        (binary / 'plugins/helper.dll').write_bytes(pe_fixture(r'D:\obj\HELPER.PDB'))
        (binary / 'excluded.dll').write_bytes(pe_fixture('excluded.pdb'))
        for name in ('renamed.pdb', 'sample.pdb', 'old.pdb', 'library.PDB',
                     'excluded.pdb', 'plugins/helper.pdb'):
            (binary / name).write_bytes(b'fixture')
        report = self.windows_symbols()
        self.assertEqual(set(report['symbols']), {'renamed.pdb', 'library.PDB', 'plugins/helper.pdb'})
        for stale in ('sample.pdb', 'old.pdb', 'excluded.pdb'):
            self.assertIn('Skipped stale PDB ' + stale, '\n'.join(report['warnings']))
        actual = {p.relative_to(report['symbolsDir']).as_posix()
                  for p in Path(report['symbolsDir']).rglob('*') if p.is_file()}
        self.assertEqual(actual, set(report['symbols']))

    def test_nsis_omits_copyright_without_author(self):
        for author in ('', 'Example Studio'):
            script = subprocess.check_output([str(self.driver), 'nsis', str(self.project), author], text=True, encoding="utf-8", errors="replace")
            self.assertEqual('LegalCopyright' in script, bool(author))
            self.assertEqual('CompanyName' in script, bool(author))
            self.assertNotIn('LegalCopyright" ""', script)
            if author:
                self.assertIn(author, script)

    def test_nsis_failed_upgrade_aborts_before_removing_or_copying(self):
        script = subprocess.check_output([str(self.driver), 'nsis', str(self.project)],
                                         text=True, encoding='utf-8')
        guard = ("  ClearErrors\n"
                 "  ExecWait '\"$0\\Uninstall.exe\" /S _?=$0' $1\n"
                 "  IfErrors previousUninstallFailed\n"
                 "  IntCmp $1 0 previousUninstalled\n"
                 "  previousUninstallFailed:\n"
                 '  MessageBox MB_OK|MB_ICONSTOP "The previous version could not be uninstalled. '
                 'Uninstall it manually, then run this installer again." /SD IDOK\n'
                 "  SetErrorLevel 1\n"
                 "  Abort\n"
                 "  previousUninstalled:\n")
        self.assertIn(guard, script)
        end = script.index(guard) + len(guard)
        self.assertLessEqual(end, script.index('  Delete "$0\\Uninstall.exe"'))
        self.assertLess(end, script.index('  File /r '))

    @unittest.skipUnless(host_uses_deb() and os.geteuid() != 0,
                         "Debian staging permission fixtures require a non-root user")
    def test_deb_staging_failures_stop_pack(self):
        self.env['TRUSSC_DIR'] = str(ROOT)
        self.app.parent.mkdir(parents=True)
        shutil.copy2('/bin/true', self.app)
        report = self.operate('pack')
        self.assertTrue(report['success'], report)
        package = next((self.project / 'pack').glob('*/sample')).parent
        work = package.with_name(package.name + '-deb')
        fake_bin = self.base / 'fake-bin'
        fake_bin.mkdir()
        calls = self.base / 'calls'
        self.env.update(PATH=str(fake_bin) + os.pathsep + self.env['PATH'],
                        TEST_STAGE=str(work), TEST_CALLS=str(calls))
        script = f'#!{sys.executable}\n' + r'''import os, sys
from pathlib import Path
name = Path(sys.argv[0]).name
work = Path(os.environ['TEST_STAGE'])
case = os.environ['TEST_STAGE_FAILURE']
with open(os.environ['TEST_CALLS'], 'a', encoding='utf-8') as log:
    log.write(name + '\n')
if name == 'strip':
    if case == 'create-debian':
        (work / 'debian').touch()
    if case == 'create-control':
        (work / 'root/DEBIAN').touch()
    if case == 'write-control':
        (work / 'root/DEBIAN/control').mkdir(parents=True)
elif name == 'dpkg-shlibdeps':
    print('shlibs:Depends=libc6')
    if case == 'remove-debian':
        (work / 'debian').chmod(0o500)
elif name == 'dpkg-deb':
    Path(sys.argv[-1]).write_text('package', encoding='utf-8')
    if case == 'cleanup':
        (work / 'blocked').mkdir()
        (work / 'blocked/file').touch()
        (work / 'blocked').chmod(0o500)
'''
        for tool in ('strip', 'dpkg-shlibdeps', 'dpkg-deb'):
            (fake_bin / tool).write_text(script, encoding='utf-8')
            (fake_bin / tool).chmod(0o755)
        for case, expected, last_tool in (
                ('remove-work', 'cannot remove ' + str(work), None),
                ('create-debian', 'cannot create ' + str(work / 'debian'), 'strip'),
                ('remove-debian', 'cannot remove ' + str(work / 'debian'), 'dpkg-shlibdeps'),
                ('create-control', 'cannot create ' + str(work / 'root/DEBIAN'), 'dpkg-shlibdeps'),
                ('write-control', 'cannot write ' + str(work / 'root/DEBIAN/control'), 'dpkg-shlibdeps'),
                ('cleanup', 'cannot remove ' + str(work), 'dpkg-deb')):
            with self.subTest(case=case):
                self.env['TEST_STAGE_FAILURE'] = case
                calls.write_text('', encoding='utf-8')
                if case == 'remove-work':
                    work.mkdir()
                    (work / 'old-file').touch()
                    work.chmod(0o500)
                try:
                    report = self.operate('pack-installer')
                    self.assertFalse(report['success'], report)
                    self.assertIn(expected, report['output'])
                    invoked = calls.read_text(encoding='utf-8').splitlines()
                    self.assertEqual(invoked[-1] if invoked else None, last_tool)
                    if last_tool != 'dpkg-deb':
                        self.assertNotIn('Building the .deb', report['output'])
                finally:
                    if work.exists():
                        work.chmod(0o700)
                        for path in work.rglob('*'):
                            if path.is_dir():
                                path.chmod(0o700)
                        shutil.rmtree(work)

    @unittest.skipUnless(sys.platform == "linux", "Linux packaging fixtures")
    def test_dist_archive_and_installer_stop_cooperatively(self):
        for step in ("cmake", "strip", "dpkg-shlibdeps", "dpkg-deb"):
            mode = "pack-stop" if step == "cmake" else "pack-installer-stop"
            with self.subTest(step=step):
                if step != "cmake" and not host_uses_deb():
                    self.skipTest("installer cancellation requires Debian packaging")
                # Each subcase gets a new project and child marker set.
                self.dist_fixture(step=step)
                report = self.operate(mode)
                self.assertFalse(report["success"], report)
                self.assertTrue(report["stopped"], report)
                self.assert_children_exited()
                self.assertFalse(list((self.project / "pack").glob("*.tar.gz")))
                shutil.rmtree(self.build_dir)
                shutil.rmtree(self.base / "fake-bin")
                shutil.rmtree(self.app.parent)
                self.pids.unlink()
                self.ready.unlink()

    @unittest.skipUnless(sys.platform == "linux", "Linux packaging fixtures")
    def test_dist_stopped_preserves_previous_package_and_archive(self):
        self.dist_fixture()
        report = self.operate("pack")
        self.assertTrue(report["success"], report)
        package = next((self.project / "pack").glob("*/sample")).parent
        sentinel = package / "previous-package"
        sentinel.write_text("previous complete package", encoding="utf-8")
        archive = package.with_name(package.name + ".tar.gz")
        archive.write_text("previous complete archive", encoding="utf-8")
        before = {str(path.relative_to(self.project / "pack")): path.read_bytes()
                  for path in (self.project / "pack").rglob("*") if path.is_file()}
        for mode in ("pack-pre-stopped", "pack-pre-stopped-archive", "pack-packaging-stop"):
            with self.subTest(mode=mode):
                report = self.operate(mode)
                self.assertTrue(report["stopped"], report)
                self.assertFalse(report["success"], report)
                self.assertEqual(before, {
                    str(path.relative_to(self.project / "pack")): path.read_bytes()
                    for path in (self.project / "pack").rglob("*") if path.is_file()})
        self.assertFalse(self.ready.exists())

    @unittest.skipUnless(sys.platform == "linux", "Linux packaging fixtures")
    def test_dist_still_running_requires_force(self):
        self.dist_fixture(ignore=True)
        report = self.operate("pack-force")
        self.assertTrue(report["stillRunning"], report)
        self.assertTrue(report["appAliveBeforeForce"], report)
        self.assertTrue(report["stopped"], report)
        self.assertFalse(report["success"], report)
        self.assert_children_exited()

    @unittest.skipUnless(sys.platform == "linux", "Linux packaging fixtures")
    def test_dist_no_build_preserves_streaming_addons_and_warnings(self):
        self.dist_fixture()
        # Existing-build packaging keeps the original streaming addon reader.
        (self.project / "addons.make").write_text(
            "#" + "x" * (17 * 1024 * 1024) + "\n", encoding="utf-8")
        (self.project / "pack.json").write_text('{"unknownOption":true}', encoding="utf-8")
        report = self.operate("pack")
        self.assertTrue(report["success"], report)
        self.assertEqual(report["error"], "")
        self.assertTrue(any(event["kind"] == 1 and "unknownOption" in event["message"]
                            for event in report["events"]), report)
        self.assertIn("Packaged sample 0.1.0", report["output"])
        self.assertTrue(list((self.project / "pack").glob("*/sample")))

    @unittest.skipUnless(sys.platform == "linux", "Linux packaging fixtures")
    def test_dist_declined_fetch_stays_offline(self):
        self.env["TRUSSC_DIR"] = str(ROOT)
        self.env["TRUSSC_CACHE_DIR"] = str(self.base / "empty-cache")
        (self.project / ".trussc-version").write_text("vMissing\n", encoding="utf-8")
        report = self.operate("pack-fetch")
        self.assertTrue(report["fetchAsked"], report)
        self.assertFalse(report["success"], report)
        self.assertIn("version is unavailable", report["error"])
        self.assertFalse((self.base / "empty-cache/versions/TrussC-org/TrussC/vMissing").exists())

    @unittest.skipUnless(sys.platform == "linux", "Linux packaging fixtures")
    def test_dist_build_uses_cancel_handle(self):
        self.dist_fixture()
        report = self.operate("pack-build-stop")
        self.assertTrue(report["stopped"], report)
        self.assertFalse(report["success"], report)
        self.assert_children_exited()

    def test_run_request_stop_ends_cooperative_app(self):
        self.run_fixture()
        report = self.operate("run-stop")
        self.assertFalse(report["success"])
        self.assertTrue(report["stopped"])
        self.assertEqual(report["exitCode"], 0)
        self.assert_children_exited()
        for pid in self.pids.read_text(encoding="utf-8").split():
            self.assertTrue((self.base / ("stopped-" + pid)).exists())

    def test_run_still_running_waits_for_explicit_force(self):
        self.run_fixture(ignore=True)
        with subprocess.Popen([sys.executable, "-c", "import signal; signal.pause()"],
                              start_new_session=True) as unrelated:
            try:
                report = self.operate("run-force")
                self.assertIsNone(unrelated.poll())
            finally:
                unrelated.terminate()
                unrelated.wait()
        self.assertTrue(report["stillRunning"], report)
        self.assertTrue(report["appAliveBeforeForce"], report)
        self.assertTrue(report["stopped"])
        self.assertFalse(report["success"])
        self.assertEqual(report["exitCode"], -1)
        self.assert_children_exited()

    def test_run_retains_terminal_group_ctrl_c(self):
        self.child_fixture()
        app = self.app
        app.parent.mkdir(parents=True)
        app.write_bytes((self.base / "fake-bin/build-tool").read_bytes())
        app.chmod(0o755)
        (self.base / "fake-bin/build-tool").write_text("#!/bin/sh\nexit 0\n", encoding="utf-8")
        with subprocess.Popen([str(CLI), "run", "-p", str(self.project), "-j1"],
                              env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              start_new_session=True, text=True, encoding="utf-8") as process:
            try:
                wait_for(self.ready.exists)
                os.killpg(process.pid, signal.SIGINT)
                output, _ = process.communicate(timeout=20)
                self.assertEqual(process.returncode, -signal.SIGINT, output)
                self.assertIn("Launching sample", output)
                self.assert_children_exited()
                # The CLI leaves the app on its own terminal: nothing is captured to a log.
                self.assertFalse((self.build_dir / "run-monitor.log").exists())
            finally:
                if process.poll() is None:
                    os.killpg(process.pid, signal.SIGKILL)
                    process.wait()


if __name__ == "__main__":
    unittest.main()
