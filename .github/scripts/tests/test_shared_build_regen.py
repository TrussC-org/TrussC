"""Offline shared-core ownership, settings restoration and same-build relinking."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]
EXE = ".exe" if sys.platform == "win32" else ""
sys.path.insert(0, str(ROOT / '.github/scripts'))
from check_build_warnings import run_build


@unittest.skipUnless(shutil.which('cmake') and shutil.which('make'), 'CMake and Make required')
class SharedBuildRegenTests(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory(dir=ROOT, prefix='build shared fixture 日本語 ')
        self.addCleanup(self.scratch.cleanup)
        self.root = Path(self.scratch.name)
        self.core = self.root / 'core'
        shutil.copytree(ROOT / 'core/cmake', self.core / 'cmake')
        shutil.copytree(ROOT / 'core/resources', self.core / 'resources')
        (self.core / 'include/impl').mkdir(parents=True)
        for name in ('tcBuildInfo.cpp', 'tcBuildInfoData.h'):
            shutil.copyfile(ROOT / 'core/include/impl' / name, self.core / 'include/impl' / name)
        shutil.copyfile(ROOT / 'core/include/tcBuildInfo.h', self.core / 'include/tcBuildInfo.h')
        (self.core / 'include/TrussC.h').write_text('#pragma once\n', encoding='utf-8')
        (self.core / 'core.cpp').write_text('int fixture() { return FIXTURE_VALUE; }\n', encoding='utf-8')
        (self.core / 'CMakeLists.txt').write_text('''
cmake_minimum_required(VERSION 3.20)
include("${CMAKE_BINARY_DIR}/tc_app_settings.cmake" OPTIONAL)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_BINARY_DIR}/tc_app_settings.cmake")
project(TrussC LANGUAGES C CXX)
add_library(TrussC_shaders INTERFACE)
add_library(TrussC STATIC core.cpp include/impl/tcBuildInfo.cpp)
include("${TRUSSC_CORE_DIR}/core-local.cmake" OPTIONAL)
target_link_libraries(TrussC PUBLIC TrussC_shaders)
target_compile_definitions(TrussC PRIVATE FIXTURE_VALUE=$<IF:$<BOOL:${TRUSSC_MCP_DEV}>,43,42>)
target_include_directories(TrussC PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
export(TARGETS TrussC TrussC_shaders FILE "${CMAKE_BINARY_DIR}/TrussCCoreTargets.cmake")
set(_tc_shader_headers "")
configure_file(cmake/TrussCCoreConfig.cmake.in TrussCCoreConfig.cmake @ONLY)
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/CoreArtifacts-$<CONFIG>.cmake"
    CONTENT "set(archive [==[$<TARGET_FILE:TrussC>]==])\\nset(headers)\\n")
file(APPEND "${CMAKE_BINARY_DIR}/configure-calls" "configure\\n")
''', encoding='utf-8')
        self.apps = [self.root / 'nested/first', self.root / 'second']
        for app in self.apps:
            (app / 'src').mkdir(parents=True)
            (app / 'src/main.cpp').write_text('int fixture();\nint main() { return fixture(); }\n', encoding='utf-8')
            (app / 'src/guest.cpp').write_text('int guest_fixture() { return 42; }\n', encoding='utf-8')
            (app / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project({app.name} LANGUAGES C CXX)
set(TRUSSC_DIR "{self.core.as_posix()}")
include("${{TRUSSC_DIR}}/cmake/trussc_app.cmake")
trussc_app()
file(APPEND "${{CMAKE_BINARY_DIR}}/configure-calls" "configure\\n")
''', encoding='utf-8')

    def command(self, *args):
        result = run_build(list(map(str, args)), capture_output=True, text=True, timeout=60, echo=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def configure(self, app, generator='Unix Makefiles', config='RelWithDebInfo', *settings):
        self.configure_output = self.command('cmake', '-S', app, '-B', app / 'build', '-G', generator,
                                             f'-DCMAKE_BUILD_TYPE={config}', *settings)
        platform = 'macos' if sys.platform == 'darwin' else 'windows' if sys.platform == 'win32' else 'linux'
        backend = 'metal' if platform == 'macos' else 'd3d11' if platform == 'windows' else 'glcore'
        root = self.core / f'build-core/{platform}-{backend}-{generator.lower().replace(" ", "-")}'
        return root if generator == 'Ninja Multi-Config' else root / config

    @staticmethod
    def next_second():
        # make 3.81 (macOS) compares whole-second mtimes: an input changed in the same second
        # as the last build looks up to date, so the build under test would skip it.
        time.sleep(1.1)

    def build(self, app, config='RelWithDebInfo'):
        return self.command('cmake', '--build', app / 'build', '--config', config)

    def objects(self, entry):
        # Build metadata changes each build; user/core sources must stay cached.
        return {p: p.stat().st_mtime_ns for p in entry.rglob('*')
                if p.suffix in ('.o', '.obj') and 'tc_build_info' not in p.parts}

    def count(self, directory):
        return (directory / 'configure-calls').read_text(encoding='utf-8').count('configure\n')

    def check_reuse(self, generator):
        first, second = self.apps
        entry = self.configure(first, generator)
        self.build(first)
        before = self.objects(entry)
        self.assertTrue(before)
        self.configure(second, generator)
        self.build(second)
        self.assertEqual(before, self.objects(entry), 'second app recompiled core')
        core_count = self.count(entry)
        app_objects = {app: self.objects(app / 'build') for app in self.apps}
        for snapshot in app_objects.values():
            self.assertTrue(snapshot)
        settings_time = (entry / 'tc_app_settings.cmake').stat().st_mtime_ns
        for app in (first, second, first):
            count = self.count(app / 'build')
            self.build(app)
            self.assertEqual(self.count(app / 'build'), count)
            self.assertEqual(self.count(entry), core_count)
            self.assertEqual(self.objects(app / 'build'), app_objects[app])
            self.assertEqual(before, self.objects(entry))
            self.assertEqual((entry / 'tc_app_settings.cmake').stat().st_mtime_ns, settings_time)
        # Same invocation must rebuild the archive and relink the executable.
        self.next_second()
        (self.core / 'core.cpp').write_text('int fixture() { return 44; }\n', encoding='utf-8')
        self.build(first)
        exe = first / 'bin/first'
        if sys.platform == 'darwin':
            exe = first / 'bin/first.app/Contents/MacOS/first'
        self.assertEqual(subprocess.run([str(exe)]).returncode, 44)

    def test_make_alternate_apps_and_same_build_relink(self):
        self.check_reuse('Unix Makefiles')

    def test_web_setup_forwards_toolchain_relocation(self):
        first, second = self.apps
        shutil.copytree(ROOT / 'core/platform/web', self.core / 'platform/web')
        toolchains = [self.root / f'sdk-{n}.cmake' for n in (1, 2)]
        for toolchain in toolchains:
            toolchain.write_text('# Offline fake Web SDK\n', encoding='utf-8')
        for app, toolchain in zip((first, second), toolchains):
            self.configure(app, 'Unix Makefiles', 'Release', '-DEMSCRIPTEN=ON',
                           f'-DCMAKE_TOOLCHAIN_FILE={toolchain}')
            entry = Path((app / 'build/tc_core/entry.txt').read_text(encoding='utf-8').strip())
            self.assertIn('web-wgpu-unix-makefiles', str(entry))
            toolchain.unlink()
        self.assertEqual(self.configure_output.count('Emscripten SDK location changed'), 1)
        cache = (entry / 'CMakeCache.txt').read_text(encoding='utf-8')
        self.assertIn(str(toolchains[1]), cache)

    @unittest.skipUnless(sys.platform.startswith('linux'), 'Linux path alias regression')
    def test_path_aliases_keep_first_settings_and_compiler_driver(self):
        first, second = self.apps
        # Make's own recursive invocation cannot quote a make-program path
        # containing spaces; keep tool aliases separate from the app fixture.
        tool_scratch = tempfile.TemporaryDirectory(dir=ROOT, prefix='build-path-alias-')
        self.addCleanup(tool_scratch.cleanup)
        links = Path(tool_scratch.name)
        paths = {name: Path(shutil.which(binary)).resolve() for name, binary in
                 (('CMAKE_MAKE_PROGRAM', 'make'), ('CMAKE_C_COMPILER', 'cc'),
                  ('CMAKE_CXX_COMPILER', 'c++'))}
        toolchain = self.root / 'toolchain.cmake'
        toolchain.write_text('# Path alias fixture\n', encoding='utf-8')
        paths['CMAKE_TOOLCHAIN_FILE'] = toolchain
        aliases = {}
        for name, target in paths.items():
            alias = links / {'CMAKE_C_COMPILER': 'cc', 'CMAKE_CXX_COMPILER': 'c++'}.get(name, target.name)
            alias.symlink_to(target)
            aliases[name] = alias
        entry = self.configure(first, 'Unix Makefiles', 'RelWithDebInfo',
                               *(f'-D{name}={path}' for name, path in aliases.items()))
        self.build(first)
        settings = entry / 'tc_app_settings.cmake'
        original = settings.read_bytes()
        stamp = settings.stat().st_mtime_ns
        objects = self.objects(entry)
        self.configure(second, 'Unix Makefiles', 'RelWithDebInfo',
                       *(f'-D{name}={path}' for name, path in paths.items()))
        self.assertNotIn("This app's core settings differ", self.configure_output)
        core_count = self.count(entry)
        for app in (second, first, second):
            self.assertNotIn("This app's core settings differ", self.build(app))
            self.assertEqual(self.count(entry), core_count, 'path alias reconfigured core')
            self.assertEqual(self.objects(entry), objects)
            self.assertEqual(settings.read_bytes(), original)
            self.assertEqual(settings.stat().st_mtime_ns, stamp)
            cache = (entry / 'CMakeCache.txt').read_text(encoding='utf-8')
            self.assertIn(f'CMAKE_CXX_COMPILER:FILEPATH={aliases["CMAKE_CXX_COMPILER"]}\n', cache)

    @unittest.skipUnless(shutil.which('ninja'), 'Ninja required')
    def test_ninja_alternate_apps_and_same_build_relink(self):
        self.check_reuse('Ninja')

    @unittest.skipUnless(shutil.which('ninja'), 'Ninja required')
    def test_multi_config_uses_one_tree(self):
        app = self.apps[0]
        entry = self.configure(app, 'Ninja Multi-Config')
        for config in ('Debug', 'RelWithDebInfo'):
            self.build(app, config)
            self.assertTrue({p: t for p, t in self.objects(entry).items() if config in p.parts}, config)
        before = self.objects(entry)
        for config in ('Debug', 'RelWithDebInfo'):
            self.build(app, config)
            self.assertEqual(before, self.objects(entry))

    def test_make_config_switch_reuses_both_entries(self):
        app = self.apps[0]
        entries = {}
        for config in ('Debug', 'RelWithDebInfo', 'Debug', 'RelWithDebInfo'):
            entry = self.configure(app, config=config)
            self.build(app, config)
            self.assertTrue(self.objects(entry), config)
            if config in entries:
                self.assertEqual(entries[config], self.objects(entry))
            entries[config] = self.objects(entry)

    def test_settings_restored_on_build_and_default_off(self):
        first, second = self.apps
        entry = self.configure(first, 'Unix Makefiles', 'RelWithDebInfo', '-DTRUSSC_MCP_DEV=ON')
        # Exact output lines protect NOTICE visibility: STATUS adds a leading "-- ".
        self.assertIn('[TrussC core] Building the shared TrussC core for the first time '
                      '(once per machine and configuration)...', self.configure_output.splitlines())
        changed = (f"[TrussC core] This app's core settings differ from the last build "
                   f"(compiler, flags or options); reconfiguring {entry}. Affected core files rebuild. "
                   "To keep a private core per app, see BUILD_SYSTEM.md > Shared core build > "
                   "Different settings per app.")
        self.assertNotIn("This app's core settings differ", self.configure_output)
        self.assertNotIn('for the first time', self.build(first))
        self.configure(second)
        self.assertIn(changed, self.configure_output.splitlines())
        self.build(second)
        for app, expected in ((first, 43), (second, 42), (first, 43)):
            self.next_second()
            self.assertIn(changed, self.build(app).splitlines())
            self.assertNotIn("This app's core settings differ", self.build(app))
            exe = app / 'bin' / app.name
            if sys.platform == 'darwin':
                exe = app / 'bin' / f'{app.name}.app/Contents/MacOS' / app.name
            self.assertEqual(subprocess.run([str(exe)]).returncode, expected)
        self.assertIn('TRUSSC_MCP_DEV:STRING=ON', (entry / 'CMakeCache.txt').read_text(encoding='utf-8'))

    @unittest.skipUnless(shutil.which('clang++') and shutil.which('clang'), 'Clang required')
    def test_compiler_reset_reapplies_app_settings(self):
        first, second = self.apps
        self.configure(first)
        self.build(first)
        entry = self.configure(second, 'Unix Makefiles', 'RelWithDebInfo',
                               f'-DCMAKE_C_COMPILER={shutil.which("clang")}',
                               f'-DCMAKE_CXX_COMPILER={shutil.which("clang++")}',
                               '-DTRUSSC_MCP_DEV=ON')
        self.build(second)
        cache = (entry / 'CMakeCache.txt').read_text(encoding='utf-8')
        self.assertIn('TRUSSC_MCP_DEV:STRING=ON', cache)
        self.assertIn(f'CMAKE_CXX_COMPILER:STRING={shutil.which("clang++")}', cache)
        self.assertIn('CMAKE_BUILD_TYPE:STRING=RelWithDebInfo', cache)

    def test_settings_preserve_lists_brackets_and_literal_variables(self):
        app = self.apps[0]
        entry = self.configure(app, 'Unix Makefiles', 'Custom',
                               '-DCMAKE_CXX_FLAGS_CUSTOM=-DVALUE="a;b]=]c${literal}@TC_ROOT@"')
        settings = (entry / 'tc_app_settings.cmake').read_text(encoding='utf-8')
        self.assertIn('a;b]=]c${literal}@TC_ROOT@', settings)
        self.assertIn('[==[', settings)

    @unittest.skipUnless(sys.platform.startswith('linux'), 'Linux hot reload fixture')
    def test_hot_reload_toggle_keeps_core_objects_and_settings(self):
        app = self.apps[0]
        entry = self.configure(app)
        self.build(app)
        before = self.objects(entry)
        self.assertTrue(before)
        settings = (entry / 'tc_app_settings.cmake').read_bytes()
        for hot in ('ON', 'OFF', 'ON'):
            (app / 'src/guest.cpp').write_text(
                ('#define TC_HOT_RELOAD\n' if hot == 'ON' else '') + 'int guest_fixture() { return 42; }\n', encoding='utf-8')
            self.configure(app)
            self.build(app)
            self.assertEqual(before, self.objects(entry))
            self.assertEqual(settings, (entry / 'tc_app_settings.cmake').read_bytes())

    def test_compile_properties_and_unset_state(self):
        first, second = self.apps
        entry = self.configure(first, 'Unix Makefiles', 'RelWithDebInfo',
                               '-DCMAKE_POSITION_INDEPENDENT_CODE=ON',
                               '-DCMAKE_CXX_EXTENSIONS=OFF', '-DCMAKE_C_EXTENSIONS=OFF',
                               '-DCMAKE_CXX_STANDARD=23', '-DCMAKE_C_STANDARD=11',
                               '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
                               '-DCMAKE_CXX_VISIBILITY_PRESET=hidden',
                               '-DCMAKE_VISIBILITY_INLINES_HIDDEN=ON')
        flags = (entry / 'CMakeFiles/TrussC.dir/flags.make').read_text(encoding='utf-8')
        self.assertRegex(flags, r'-std=c\+\+(23|2b)\b')
        for flag in ('-fPIC', '-fvisibility=hidden', '-fvisibility-inlines-hidden'):
            self.assertIn(flag, flags)
        self.assertTrue((entry / 'compile_commands.json').is_file())
        self.configure(second)
        settings = (entry / 'tc_app_settings.cmake').read_text(encoding='utf-8')
        for name in ('POSITION_INDEPENDENT_CODE', 'CXX_EXTENSIONS', 'C_EXTENSIONS', 'C_STANDARD'):
            self.assertIn(f'unset(CMAKE_{name} CACHE)', settings)
        flags = (entry / 'CMakeFiles/TrussC.dir/flags.make').read_text(encoding='utf-8')
        self.assertNotIn('-fPIC', flags)
        self.assertNotIn('-std=c++23', flags)

    @unittest.skipUnless(sys.platform.startswith('linux'), 'Linux pinned Make probe')
    def test_pinned_make_without_make_on_path(self):
        app = self.apps[0]
        path = self.root / 'path'
        path.mkdir()
        for name in ('sh', 'uname', 'c++', 'cc', 'gcc', 'g++', 'as', 'ld', 'ar', 'ranlib'):
            binary = shutil.which(name)
            if binary:
                (path / name).symlink_to(binary)
        self.command('env', '-u', 'CMAKE_C_COMPILER_LAUNCHER', '-u', 'CMAKE_CXX_COMPILER_LAUNCHER', f'PATH={path}', shutil.which('cmake'), '-S', app,
                     '-B', app / 'build', '-G', 'Unix Makefiles',
                     f'-DCMAKE_MAKE_PROGRAM={shutil.which("make")}',
                     '-DCMAKE_BUILD_TYPE=RelWithDebInfo')
        entries = list((self.core / 'build-core').rglob('tc_app_settings.cmake'))
        self.assertEqual(len(entries), 1)
        self.assertIn(shutil.which('make'), entries[0].read_text(encoding='utf-8'))

    @unittest.skipUnless(Path(os.environ.get('TRUSSCLI', ROOT / ('tools/trusscli/bin/trusscli' + EXE))).is_file(),
                         'build trusscli and set TRUSSCLI')
    def test_private_hook_survives_trusscli_update(self):
        app = self.apps[0]
        hook = 'target_compile_definitions(TrussC PRIVATE PRIVATE_HOOK)\n'
        (app / 'core-local.cmake.in').write_text(hook, encoding='utf-8')
        self.command(os.environ.get('TRUSSCLI', ROOT / ('tools/trusscli/bin/trusscli' + EXE)), 'update', '-p', app,
                     '--tc-root', ROOT, '--ide', 'cmake')
        self.command('cmake', '-S', app, '-B', app / 'build',
                     '-G', 'Unix Makefiles', f'-DTRUSSC_DIR={self.core}',
                     '-DCMAKE_BUILD_TYPE=RelWithDebInfo')
        entry = app / 'build/test-core/RelWithDebInfo'
        self.assertIn('PRIVATE_HOOK', (entry / 'CMakeFiles/TrussC.dir/flags.make').read_text(encoding='utf-8'))
        self.assertEqual((entry.parent / 'core-local.cmake').read_text(encoding='utf-8'), hook)

    @unittest.skipUnless(sys.platform.startswith('linux'), 'POSIX fake Make')
    def test_nested_parallel_budget(self):
        import json
        fake = self.root / 'fake-make'
        output = self.root / 'make.json'
        fake.write_text(f'#!{sys.executable}\nimport json,os,sys\nfrom pathlib import Path\nPath({str(output)!r}).write_text(json.dumps([sys.argv,os.environ.get("MAKEFLAGS")]))\n', encoding='utf-8')
        fake.chmod(0o755)
        entry = self.root / 'entry'
        entry.mkdir()
        (entry / 'CMakeCache.txt').write_text(f'CMAKE_GENERATOR:INTERNAL=Unix Makefiles\nCMAKE_MAKE_PROGRAM:FILEPATH={fake}\nCMAKE_PROJECT_NAME:STATIC=fixture\n', encoding='utf-8')
        settings = self.root / 'settings.cmake'
        settings.write_text('', encoding='utf-8')
        request = self.root / 'request.cmake'
        request.write_text(f'set(root "{self.root}")\nset(entry "{entry}")\nset(settings "{settings}")\n', encoding='utf-8')
        # CMake's host query can differ from Python's affinity-aware CPU count.
        query = self.root / 'cores.cmake'
        query.write_text('cmake_host_system_information(RESULT n QUERY NUMBER_OF_LOGICAL_CORES)\nmessage("${n}")\n', encoding='utf-8')
        cores = self.command('cmake', '-P', query).strip()
        for flags, level, expected in (('-j2 --jobserver-auth=3,4', '8', '-j2'),
                                       ('--jobs=3', '', '-j3'), ('', '2', '-j2'), ('', '', None),
                                       ('-j', '', '-j' + cores), ('-j', '8', '-j8'),
                                       ('--jobs', '', '-j' + cores),
                                       ('--parallel', '', '-j' + cores),
                                       ('j', '', '-j' + cores), ('sj', '', '-j' + cores),
                                       ('s --jobserver-fds=3,4 -j', '', '-j' + cores),
                                       ('sj', '8', '-j8'), ('sj -j2', '8', '-j2'),
                                       ('s', '', None), ('ks', '', None),
                                       ('ks', '2', '-j2'),
                                       ('s j', '', None), ('jobs=3', '', None)):
            self.command('env', f'MAKEFLAGS={flags}', f'CMAKE_BUILD_PARALLEL_LEVEL={level}',
                         'cmake', f'-Drequest={request}', '-Dmode=build', '-Dconfig=Debug',
                         '-P', ROOT / 'core/cmake/tc_build_core.cmake')
            argv, inherited = json.loads(output.read_text(encoding='utf-8'))
            self.assertIsNone(inherited)
            if expected:
                self.assertIn(expected, argv)
            else:
                self.assertFalse(any(arg.startswith('-j') for arg in argv), argv)

    def test_contended_lock_timeout_explains_recovery(self):
        import time
        ready = self.root / 'ready'
        holder = self.root / 'hold.cmake'
        holder.write_text(f'''file(LOCK "{self.root}/core.lock" GUARD PROCESS)
file(WRITE "{ready}" "ready")
execute_process(COMMAND "${{CMAKE_COMMAND}}" -E sleep 4)
''', encoding='utf-8')
        request = self.root / 'request.cmake'
        request.write_text(f'set(root "{self.root}")\nset(entry "{self.root}/entry")\n', encoding='utf-8')
        # Exercise the real failure path without a ten-minute unit-test wait.
        runner = self.root / 'timeout.cmake'
        runner.write_text((ROOT / 'core/cmake/tc_build_core.cmake').read_text(encoding='utf-8').replace('TIMEOUT 600', 'TIMEOUT 1'), encoding='utf-8')
        with subprocess.Popen(['cmake', '-P', str(holder)]) as process:
            try:
                deadline = time.monotonic() + 5
                while not ready.exists() and time.monotonic() < deadline:
                    time.sleep(.01)
                self.assertTrue(ready.exists())
                result = run_build(['cmake', f'-Drequest={request}', '-P', str(runner)], text=True, echo=False)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f'[TrussC core] Waiting for {self.root}/core.lock; '
                              'another build is using the shared TrussC core', result.stdout.splitlines())
                output = ' '.join(result.stdout.split())
                for text in ('[TrussC core] Waiting for', str(self.root / 'core.lock'),
                             '10 minutes', 'Wait for it to finish (or stop it), then build again.'):
                    self.assertIn(text, output)
                self.assertNotIn('file error locking file', output)
                self.assertNotIn('stale lock', output)
            finally:
                process.wait(timeout=10)


if __name__ == '__main__':
    unittest.main()
