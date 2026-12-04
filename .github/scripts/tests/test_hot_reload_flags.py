"""Check core/app debug flags, guest/PCH optimization and app source properties."""
from itertools import product
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from check_build_warnings import run_build

ROOT = Path(__file__).resolve().parents[3]


class HotReloadFlagsTests(unittest.TestCase):
    @unittest.skipUnless(sys.platform.startswith('linux'), 'Linux guest flags')
    def test_guest_gnu_unique_flag(self):
        production = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding='utf-8')
        setup = production[production.index('        # Linux/GCC:'):production.index('        # Guest: resolve TrussC symbols')]
        for compiler, compiler_id in (('g++', 'GNU'), ('clang++', 'Clang')):
            with self.subTest(compiler=compiler):
                if not shutil.which('cmake') or not shutil.which(compiler):
                    self.skipTest(f'CMake and {compiler} are required')
                with tempfile.TemporaryDirectory() as tmp:
                    src = Path(tmp)
                    (src / 'probe.cpp').write_text('int probe() { return 42; }\n', encoding='utf-8')
                    (src / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(unique_probe CXX)
if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "{compiler_id}")
    message(FATAL_ERROR "Unexpected compiler")
endif()
add_library(guest SHARED probe.cpp)
{setup}
''', encoding='utf-8')
                    run_build(['cmake', '-S', str(src), '-B', str(src / 'build'),
                               f'-DCMAKE_CXX_COMPILER={compiler}', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON'],
                              check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
                    commands = json.loads((src / 'build/compile_commands.json').read_text(encoding='utf-8'))
                    self.assertEqual('-fno-gnu-unique' in commands[0]['command'], compiler_id == 'GNU')
                    run_build(['cmake', '--build', str(src / 'build'), '--target', 'guest'],
                              check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

    def test_guest_configuration_flags(self):
        if not shutil.which('cmake'):
            self.skipTest('CMake is required')
        for msvc in (False, True):
            for hot_reload, config in product(
                    (False, True), ('Debug', 'Release', 'RelWithDebInfo', 'MinSizeRel', 'Custom')):
                with self.subTest(msvc=msvc, config=config, hot_reload=hot_reload), tempfile.TemporaryDirectory() as tmp:
                    src = Path(tmp)
                    (src / 'probe.cpp').write_text('int probe() { return 42; }\n', encoding='utf-8')
                    (src / 'probe.c').write_text('int cprobe(void) { return 42; }\n', encoding='utf-8')
                    (src / 'custom.cpp').write_text('''
#if !defined(LOCAL_DEFINITION) || !defined(LOCAL_OPTION)
#error missing app directory source properties
#endif
int customized() { return 1; }
''', encoding='utf-8')
                    (src / 'pch.h').write_text('#pragma once\n', encoding='utf-8')
                    (src / 'core').mkdir()
                    (src / 'core/CMakeLists.txt').write_text(
                        f'include("{ROOT}/core/cmake/tc_msvc_debug_info.cmake")\n'
                        'add_library(core OBJECT ../probe.c ../probe.cpp)\n', encoding='utf-8')
                    base = '/O1 /Ox /O2' if msvc else '-O1 -Ofast -O3'
                    debug_flag = {'Debug': ' /Zi', 'RelWithDebInfo': ' /ZI'}.get(config, '')
                    configured = '/O2' + debug_flag if msvc else '-Os -O2 -g'
                    if msvc and config == 'RelWithDebInfo':
                        configured += ' /Ob1'
                    production = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding='utf-8')
                    inlining = production[production.index('    # MSVC RelWithDebInfo'):production.index('    # Set flags in the app scope')]
                    setup = production[production.index('        # Windows: all targets embed debug info'):production.index('        # Guest: precompile TrussC.h.')] if hot_reload else ''
                    (src / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(flag_probe C CXX)
set(MSVC {'TRUE' if msvc else 'FALSE'})
foreach(lang C CXX)
    set(CMAKE_${{lang}}_FLAGS "{base} -DKEEP_O2=1")
    set(CMAKE_${{lang}}_FLAGS_{config.upper()} "{configured} -DNDEBUG")
endforeach()
# Same app scope and ordering as trussc_app(), including hot reload off.
{inlining}
include("{ROOT}/core/cmake/tc_msvc_debug_info.cmake")
add_subdirectory(core)
add_library(host OBJECT probe.cpp probe.c)
set_target_properties(host PROPERTIES COMPILE_FLAGS "{'/Os' if msvc else '-Os'}")
cmake_language(DEFER CALL add_library late OBJECT probe.cpp)
if({"TRUE" if hot_reload else "FALSE"})
    add_library(guest SHARED probe.cpp probe.c custom.cpp)
    # Extract the production setup so this fixture exercises its actual choices.
{setup}
    target_precompile_headers(guest PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:${{CMAKE_CURRENT_SOURCE_DIR}}/pch.h>")
endif()
# Same timing and directory scope as an app's local.cmake.
set_source_files_properties(custom.cpp PROPERTIES
    COMPILE_DEFINITIONS LOCAL_DEFINITION=1
    COMPILE_OPTIONS -DLOCAL_OPTION=1
    SKIP_PRECOMPILE_HEADERS ON)
''', encoding='utf-8')
                    output = run_build(['cmake', '-S', str(src), '-B', str(src / 'build'),
                                        f'-DCMAKE_BUILD_TYPE={config}', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON'],
                                       check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                       text=True).stdout
                    self.assertNotIn('Warning', output)
                    commands = json.loads((src / 'build/compile_commands.json').read_text(encoding='utf-8'))
                    guest = [c for c in commands if 'guest.dir' in c['command']]
                    others = [c for c in commands if c not in guest]
                    self.assertEqual(len(guest), 4 if hot_reload else 0)  # C, two C++, and C++ PCH
                    self.assertEqual(len(others), 5)
                    if msvc:
                        for entry in commands:
                            if config == 'RelWithDebInfo':
                                self.assertIn('/Ob2', entry['command'])
                                self.assertNotIn('/Ob1', entry['command'])
                            self.assertNotRegex(entry['command'], r'/Z[iI]')
                            if config in ('Debug', 'RelWithDebInfo'):
                                self.assertIn('/Z7', entry['command'])
                    optimization = r'(?<!\S)(?:[-/]O[12xds]|-O(?:[0-9]+|g|s|z|fast)?)(?!\S)'
                    for entry in guest:
                        flags = re.findall(optimization, entry['command'])
                        self.assertEqual(flags, re.findall(optimization, base + ' ' + configured)
                                         + ([] if msvc else ['-O0']), entry)
                        self.assertIn('-DKEEP_O2=1', entry['command'])
                        self.assertIn('-DNDEBUG', entry['command'])
                        if msvc:
                            self.assertNotIn('/Od', entry['command'])
                            self.assertIn('/Z7', entry['command'])
                    for entry in others:
                        self.assertEqual(re.findall(optimization, entry['command']),
                                         re.findall(optimization, base + ' ' + configured)
                                         + (['/Os' if msvc else '-Os'] if 'host.dir' in entry['command'] else []), entry)
                        self.assertIn('-DKEEP_O2=1', entry['command'])
                        self.assertIn('-DNDEBUG', entry['command'])
                    if not hot_reload:
                        continue
                    custom = next(c for c in guest if c['file'].endswith('custom.cpp'))
                    self.assertIn('-DLOCAL_DEFINITION=1', custom['command'])
                    self.assertIn('-DLOCAL_OPTION=1', custom['command'])
                    self.assertNotIn('cmake_pch', custom['command'])
                    ordinary = next(c for c in guest if c['file'].endswith('probe.cpp'))
                    self.assertIn('cmake_pch', ordinary['command'])
                    if not msvc:
                        run_build(['cmake', '--build', str(src / 'build'), '--target', 'guest', '-j2'],
                                  check=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


if __name__ == '__main__':
    unittest.main()
