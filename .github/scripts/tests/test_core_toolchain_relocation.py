"""Offline shared Web core toolchain relocation and incremental reuse."""
from pathlib import Path
import os
import re
import shutil
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
RUNNER = ROOT / 'core/cmake/tc_build_core.cmake'
sys.path.insert(0, str(ROOT / '.github/scripts'))
from check_build_warnings import run_build


@unittest.skipUnless(shutil.which('cmake') and shutil.which('make'), 'CMake and Make required')
class CoreToolchainRelocationTests(unittest.TestCase):
    system_toolchain_form = 'literal'

    def setUp(self):
        (ROOT / '.build').mkdir(exist_ok=True)
        self.scratch = tempfile.TemporaryDirectory(dir=ROOT / '.build', prefix='toolchain fixture 日本語 ')
        self.addCleanup(self.scratch.cleanup)
        self.base = Path(self.scratch.name)
        self.core = self.base / 'core'
        self.core.mkdir()
        (self.core / 'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 3.20)
include("${CMAKE_BINARY_DIR}/tc_app_settings.cmake")
project(CoreFixture LANGUAGES C)
if(NOT TRUSSC_CORE_DIR)
    message(FATAL_ERROR "Missing core root")
endif()
add_library(TrussC STATIC fixture.c)
file(APPEND "${CMAKE_BINARY_DIR}/configure-calls" "configure\\n")
''', encoding='utf-8')
        (self.core / 'fixture.c').write_text('int fixture(void) { return 42; }\n', encoding='utf-8')
        self.root = self.base / 'build-core/web-wgpu-unix-makefiles'
        self.entry = self.root / 'Release'
        self.settings = self.base / 'settings.cmake'
        self.request = self.base / 'request.cmake'
        self.toolchains = [self.base / f'sdk-{n}.cmake' for n in (1, 2)]
        for toolchain in self.toolchains:
            toolchain.write_text('# Fake SDK: use the host C compiler, no downloads.\n', encoding='utf-8')

    def select(self, toolchain, web=True):
        toolchain_setting = (f'set(CMAKE_TOOLCHAIN_FILE [=[{toolchain.as_posix()}]=] CACHE FILEPATH "" FORCE)\n'
                             if toolchain else '')
        self.settings.write_text(toolchain_setting + '''set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "" FORCE)
''', encoding='utf-8')
        self.request.write_text(''.join(
            f'set({key} [=[{value}]=])\n' for key, value in {
                'root': self.root.as_posix(), 'entry': self.entry.as_posix(),
                'core': self.core.as_posix(), 'settings': self.settings.as_posix(),
                'web_toolchain': toolchain.as_posix() if web and toolchain else '',
                'generator_args': '-G;Unix Makefiles',
            }.items()), encoding='utf-8')

    def run_core(self, mode='configure'):
        result = run_build(['cmake', f'-Drequest={self.request}', f'-Dmode={mode}',
                            '-Dconfig=Release', '-P', str(RUNNER)],
                           text=True, encoding='utf-8', timeout=120, echo=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.normalize_system_toolchain_record()
        return result.stdout + result.stderr

    def normalize_system_toolchain_record(self):
        # Exercise both generated formats on every installed CMake version.
        # The variable form is copied from the runner's failing system record.
        for path in (self.entry / 'CMakeFiles').glob('*/CMakeSystem.cmake'):
            text = path.read_text(encoding='utf-8')
            include = re.search(r'^include\("([^"\n]+)"[^\n]*$', text, re.MULTILINE)
            if not include:
                continue
            toolchain = include[1]
            if toolchain == '${_CMAKE_SYSTEM_TOOLCHAIN_FILE}':
                definition = re.search(r'^set\(_CMAKE_SYSTEM_TOOLCHAIN_FILE "([^"\n]+)"\)',
                                       text, re.MULTILINE)
                self.assertIsNotNone(definition, text)
                toolchain = definition[1]
            include = f'include("{toolchain}")'
            if self.system_toolchain_form == 'variable':
                include = 'include("${_CMAKE_SYSTEM_TOOLCHAIN_FILE}")'
                # Preserve metadata emitted by the installed CMake. Add these
                # records only when emulating the runner on an older version.
                if not re.search(r'^set\(_CMAKE_SYSTEM_TOOLCHAIN_FILE ', text, re.MULTILINE):
                    include = f'set(_CMAKE_SYSTEM_TOOLCHAIN_FILE "{toolchain}")\n' + include
                if not re.search(r'^set\(_CMAKE_INPUT_TOOLCHAIN_FILE ', text, re.MULTILINE):
                    include = f'set(_CMAKE_INPUT_TOOLCHAIN_FILE [==[{toolchain}]==])\n' + include
            text, count = re.subn(r'^include\("[^"\n]+"[^\n]*$', lambda _: include,
                                  text, flags=re.MULTILINE)
            self.assertEqual(count, 1, text)
            if text != path.read_text(encoding='utf-8'):
                stamp = path.stat()
                path.write_text(text, encoding='utf-8')
                # Changing representation must not itself request regeneration.
                os.utime(path, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))

    def check_switch(self, remove_old=False, poisoned_cache=False, mode='configure'):
        first, second = self.toolchains
        self.select(first)
        self.run_core()
        self.run_core('build')
        # A state sentinel proves the entire CMakeFiles directory was reset.
        sentinel = self.entry / 'CMakeFiles/old-sdk-state'
        sentinel.touch()
        outside = self.root / 'keep-root'
        outside.touch()
        if remove_old:
            first.unlink()
        self.select(second)
        if poisoned_cache:
            # Reproduce a prior failed configure: cache/settings already name SDK 2,
            # while CMakeSystem.cmake still includes SDK 1.
            cache = self.entry / 'CMakeCache.txt'
            cache.write_text(cache.read_text(encoding='utf-8').replace(first.as_posix(), second.as_posix()),
                             encoding='utf-8')
            shutil.copyfile(self.settings, self.entry / 'tc_app_settings.cmake')
        output = self.run_core(mode)
        self.assertEqual(output.count('Emscripten SDK location changed'), 1, output)
        self.assertFalse(sentinel.exists())
        self.assertTrue(outside.exists())
        self.assertNotIn("This app's core settings differ", output)
        self.run_core('build')
        system = list((self.entry / 'CMakeFiles').glob('*/CMakeSystem.cmake'))
        self.assertTrue(system)
        for path in system:
            text = path.read_text(encoding='utf-8')
            self.assertIn(second.as_posix(), text)
            self.assertNotIn(first.as_posix(), text)
        before = {p: p.stat().st_mtime_ns for p in self.entry.rglob('*')
                  if p.suffix in ('.o', '.obj') or p.name == 'configure-calls'}
        self.assertTrue(any(p.suffix in ('.o', '.obj') for p in before))
        self.assertIn(self.entry / 'configure-calls', before)
        output = self.run_core('build')
        self.assertNotIn('Emscripten SDK location changed', output)
        self.assertEqual(before, {p: p.stat().st_mtime_ns for p in before})
        # Explicit same-toolchain configure must preserve the remaining CMake state.
        sentinel.touch()
        self.assertNotIn('Emscripten SDK location changed', self.run_core())
        self.assertTrue(sentinel.exists())

    def test_both_toolchain_locations_present(self):
        self.check_switch()

    def test_old_toolchain_removed(self):
        self.check_switch(remove_old=True)

    def test_failed_configure_left_new_cache_and_old_system(self):
        self.check_switch(remove_old=True, poisoned_cache=True)

    def test_switch_during_build(self):
        self.check_switch(remove_old=True, mode='build')

    def test_system_toolchain_include_with_optional_argument(self):
        toolchain = self.toolchains[0]
        self.select(toolchain)
        self.run_core()
        self.run_core('build')
        system = list((self.entry / 'CMakeFiles').glob('*/CMakeSystem.cmake'))
        self.assertTrue(system)
        for path in system:
            text = path.read_text(encoding='utf-8')
            text, count = re.subn(r'^(include\("[^"\n]+")[^\n]*$', r'\1 OPTIONAL)',
                                  text, flags=re.MULTILINE)
            self.assertEqual(count, 1, text)
            self.assertIn(' OPTIONAL)', text)
            path.write_text(text, encoding='utf-8')
        sentinel = self.entry / 'CMakeFiles/same-sdk-state'
        sentinel.touch()
        self.assertNotIn('Emscripten SDK location changed', self.run_core('build'))
        self.assertTrue(sentinel.exists())
        # A stale OPTIONAL include must still invalidate an already-updated cache.
        first, second = self.toolchains
        self.select(second)
        cache = self.entry / 'CMakeCache.txt'
        cache.write_text(cache.read_text(encoding='utf-8').replace(first.as_posix(), second.as_posix()),
                         encoding='utf-8')
        first.unlink()
        self.assertEqual(self.run_core('build').count('Emscripten SDK location changed'), 1)
        self.assertFalse(sentinel.exists())

    def test_native_core_preserves_cmake_state(self):
        self.root = self.base / 'build-core/linux-glcore-unix-makefiles'
        self.entry = self.root / 'Release'
        # Native builds have no SDK. Changing CMAKE_TOOLCHAIN_FILE here can
        # make CMake itself reset its state, independently of our Web guard.
        self.select(None, web=False)
        self.run_core()
        sentinel = self.entry / 'CMakeFiles/native-state'
        sentinel.touch()
        self.select(None, web=False)
        self.assertNotIn('Emscripten SDK location changed', self.run_core())
        self.assertTrue(sentinel.exists())


class VariableToolchainRelocationTests(CoreToolchainRelocationTests):
    system_toolchain_form = 'variable'


if __name__ == '__main__':
    unittest.main()
