"""Offline shared Web core toolchain relocation and incremental reuse."""
from pathlib import Path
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
    def setUp(self):
        (ROOT / '.build').mkdir(exist_ok=True)
        self.scratch = tempfile.TemporaryDirectory(dir=ROOT / '.build', prefix='toolchain-')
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
        self.settings.write_text(f'''set(CMAKE_TOOLCHAIN_FILE [=[{toolchain.as_posix()}]=] CACHE FILEPATH "" FORCE)
set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
set(CMAKE_VERBOSE_MAKEFILE ON CACHE BOOL "" FORCE)
''', encoding='utf-8')
        self.request.write_text(''.join(
            f'set({key} [=[{value}]=])\n' for key, value in {
                'root': self.root.as_posix(), 'entry': self.entry.as_posix(),
                'core': self.core.as_posix(), 'settings': self.settings.as_posix(),
                'web_toolchain': toolchain.as_posix() if web else '',
                'generator_args': '-G;Unix Makefiles',
            }.items()), encoding='utf-8')

    def run_core(self, mode='configure'):
        result = run_build(['cmake', f'-Drequest={self.request}', f'-Dmode={mode}',
                            '-Dconfig=Release', '-P', str(RUNNER)],
                           text=True, encoding='utf-8', timeout=120, echo=False)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout + result.stderr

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
        self.assertTrue(before)
        output = self.run_core('build')
        self.assertIn('Nothing to be done for', output)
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

    def test_native_core_preserves_cmake_state(self):
        self.root = self.base / 'build-core/linux-glcore-unix-makefiles'
        self.entry = self.root / 'Release'
        first, second = self.toolchains
        self.select(first, web=False)
        self.run_core()
        sentinel = self.entry / 'CMakeFiles/native-state'
        sentinel.touch()
        self.select(second, web=False)
        self.assertNotIn('Emscripten SDK location changed', self.run_core())
        self.assertTrue(sentinel.exists())


if __name__ == '__main__':
    unittest.main()
