"""Build mixed C/C++ app and guest targets with the production PCH rules."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
# Detection reads the launcher, so a caller's ccache must not leak into the fixture builds.
ENV = {k: v for k, v in os.environ.items() if not k.endswith('_COMPILER_LAUNCHER')}
sys.path.insert(0, str(ROOT / '.github/scripts'))
from check_build_warnings import run_build


@unittest.skipUnless(shutil.which('cmake'), 'CMake is required')
class AppPchTests(unittest.TestCase):
    def test_mixed_sources_and_local_opt_out(self):
        production = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding='utf-8')
        # Include the real helper and execute the real local.cmake/PCH block.
        # The rest of trussc_app needs platform libraries, irrelevant to this test.
        setup = production[production.index('    # Include project-local CMake config'):
                           production.index('    # Bundle identifier for macOS / iOS.')]
        scratch = ROOT / '.build'
        scratch.mkdir(exist_ok=True)
        icon_setup = ''
        if sys.platform.startswith('linux'):
            core = (ROOT / 'core/cmake/trussc_app_helpers.cmake').read_text(encoding='utf-8')
            start = core.index('function(_trussc_setup_icon_linux ')
            icon_setup = core[start:core.index('endfunction()', start) + len('endfunction()')]
            icon_setup += '\n_trussc_setup_icon_linux(app_pch "${CMAKE_CURRENT_SOURCE_DIR}/icon" "${CMAKE_CURRENT_SOURCE_DIR}")\n'
        for generator in ('Ninja', 'Unix Makefiles'):
            if not shutil.which('ninja' if generator == 'Ninja' else 'make'):
                continue
            with self.subTest(generator=generator), tempfile.TemporaryDirectory(dir=scratch, prefix='app-pch-') as tmp:
                src = Path(tmp)
                (src / 'default.png').write_bytes(b'icon fixture')
                (src / 'TrussC.h').write_text('''#pragma once
#ifndef __cplusplus
#error C must not receive the C++ PCH
#endif
#define APP_PCH_INCLUDED 1
#ifdef TC_HOT_RELOAD_GUEST
#define APP_PCH_GUEST 1
#else
#define APP_PCH_GUEST 0
#endif
''', encoding='utf-8')
                (src / 'main.cpp').write_text('''#if EXPECT_PCH && !defined(APP_PCH_INCLUDED)
#error missing app PCH
#endif
#if EXPECT_PCH
#ifdef TC_HOT_RELOAD_GUEST
static_assert(APP_PCH_GUEST == 1);
#else
static_assert(APP_PCH_GUEST == 0);
#endif
#endif
int main() { return 0; }
''', encoding='utf-8')
                (src / 'probe.c').write_text('''#ifdef APP_PCH_INCLUDED
#error C received app PCH
#endif
int cprobe(void) { return 1; }
''', encoding='utf-8')
                (src / 'custom.cpp').write_text('''#ifdef APP_PCH_INCLUDED
#error source opt-out ignored
#endif
int custom() { return 2; }
''', encoding='utf-8')
                (src / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(app_pch C CXX)
set(CMAKE_CXX_STANDARD 20)
include("{(ROOT / 'core/cmake/trussc_app.cmake').as_posix()}")
add_executable(app_pch main.cpp probe.c custom.cpp)
add_library(guest SHARED main.cpp probe.c custom.cpp)
target_compile_definitions(guest PRIVATE TC_HOT_RELOAD_BUILD TC_HOT_RELOAD_GUEST)
foreach(target app_pch guest)
    target_include_directories(${{target}} PRIVATE "${{CMAKE_CURRENT_SOURCE_DIR}}")
    target_compile_definitions(${{target}} PRIVATE EXPECT_PCH=${{EXPECT_PCH}})
endforeach()
set_source_files_properties(custom.cpp PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
{setup}
{icon_setup}
''', encoding='utf-8')
                build = src / 'build'
                # Reconfigure the same tree too: OFF removes existing PCH flags.
                for setting in (None, 'OFF', 'ON'):
                    (src / 'local.cmake').write_text(
                        '' if setting is None else f'set(TRUSSC_APP_PCH {setting})\n',
                        encoding='utf-8')
                    enabled = setting != 'OFF'
                    run_build(['cmake', '-S', str(src), '-B', str(build), '-G', generator,
                               '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
                               f'-DEXPECT_PCH={int(enabled)}'], check=True, env=ENV)
                    entries = json.loads((build / 'compile_commands.json').read_text(encoding='utf-8'))
                    for target in ('app_pch', 'guest'):
                        commands = [e for e in entries if f'{target}.dir' in e['command']]
                        self.assertEqual(sum('cmake_pch' in e['file'] for e in commands), int(enabled))
                        for entry in commands:
                            if entry['file'].endswith('main.cpp'):
                                self.assertEqual('cmake_pch' in entry['command'], enabled)
                            elif entry['file'].endswith(('probe.c', 'custom.cpp', '_icon.cpp')):
                                self.assertNotIn('cmake_pch', entry['command'])
                    run_build(['cmake', '--build', str(build)], check=True, env=ENV)
                    subprocess.run([str(build / ('app_pch.exe' if sys.platform == 'win32' else 'app_pch'))], check=True)

    @unittest.skipIf(sys.platform == 'win32', 'uses a shell-script launcher')
    def test_compiler_cache_launcher_turns_pch_off(self):
        production = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding='utf-8')
        setup = production[production.index('    # Include project-local CMake config'):
                           production.index('    # Bundle identifier for macOS / iOS.')]
        scratch = ROOT / '.build'
        scratch.mkdir(exist_ok=True)
        generator = 'Ninja' if shutil.which('ninja') else 'Unix Makefiles'
        with tempfile.TemporaryDirectory(dir=scratch, prefix='app-pch-cache-') as tmp:
            src = Path(tmp)
            # A pass-through launcher named like ccache: detection goes by name.
            launcher = src / 'bin' / 'ccache'
            launcher.parent.mkdir()
            launcher.write_text('#!/bin/sh\nexec "$@"\n', encoding='utf-8')
            launcher.chmod(0o755)
            (src / 'TrussC.h').write_text('#pragma once\n', encoding='utf-8')
            (src / 'main.cpp').write_text('int main() { return 0; }\n', encoding='utf-8')
            (src / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(app_pch CXX)
include("{(ROOT / 'core/cmake/trussc_app.cmake').as_posix()}")
add_executable(app_pch main.cpp)
add_library(guest SHARED main.cpp)
foreach(target app_pch guest)
    target_include_directories(${{target}} PRIVATE "${{CMAKE_CURRENT_SOURCE_DIR}}")
endforeach()
{setup}
''', encoding='utf-8')
            build = src / 'build'
            # No setting: the cache launcher turns PCH off. An explicit ON wins.
            for setting, enabled in ((None, False), ('ON', True), (None, False)):
                (src / 'local.cmake').write_text(
                    '' if setting is None else f'set(TRUSSC_APP_PCH {setting})\n', encoding='utf-8')
                run_build(['cmake', '-S', str(src), '-B', str(build), '-G', generator,
                                    '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
                                    f'-DCMAKE_CXX_COMPILER_LAUNCHER={launcher}'], check=True, env=ENV)
                entries = json.loads((build / 'compile_commands.json').read_text(encoding='utf-8'))
                for target in ('app_pch', 'guest'):
                    commands = [e for e in entries if f'{target}.dir' in e['command']]
                    self.assertEqual(sum('cmake_pch' in e['file'] for e in commands), int(enabled))
                run_build(['cmake', '--build', str(build)], check=True, env=ENV)


if __name__ == '__main__':
    unittest.main()
