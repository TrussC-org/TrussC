"""Offline regression for the production version recipe and linked accessor."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / '.github/scripts'))
from check_build_warnings import run_build


@unittest.skipUnless(sys.platform.startswith('linux'), 'Linux Makefiles/Ninja fixture')
class VersionRebuildTests(unittest.TestCase):
    def test_makefiles(self):
        self.check_generator('Unix Makefiles')

    @unittest.skipUnless(shutil.which('ninja'), 'Ninja is not installed')
    def test_ninja(self):
        self.check_generator('Ninja')

    def check_generator(self, generator):
        production = (ROOT / 'core/CMakeLists.txt').read_text(encoding='utf-8')
        detection = production[production.index('execute_process(\n    COMMAND git describe'):
                               production.index('# Platform detection')]
        recipe = production[production.index('# Only tcMCP.cpp includes'):
                            production.index('# CI gate: promote uses of [[deprecated]]',
                                             production.index('# Only tcMCP.cpp includes'))]
        scratch = ROOT / '.build'
        scratch.mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=scratch, prefix='version-rebuild-') as temporary:
            project = Path(temporary)
            shutil.copytree(ROOT / 'core/cmake', project / 'cmake')
            source = project / 'include/tc/utils'
            source.mkdir(parents=True)
            for name in ('tcVersion.cpp', 'tcVersion.h'):
                shutil.copyfile(ROOT / 'core/include/tc/utils' / name, source / name)
            # Override only git discovery, leaving the production detection/fallbacks intact.
            tools = project / 'tools'
            tools.mkdir()
            git = tools / 'git'
            git.write_text('#!/bin/sh\nprintf "%s\\n" "$FIXTURE_VERSION"\n', encoding='utf-8')
            git.chmod(0o755)
            (project / 'unrelated.cpp').write_text('int unrelated() { return 42; }\n', encoding='utf-8')
            (project / 'unrelated.c').write_text('int unrelated_c(void) { return 43; }\n', encoding='utf-8')
            (project / 'main.cpp').write_text('''#include "tcVersion.h"
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
int main(int argc, char** argv) {
    if (argc == 1) return std::strcmp(trussc::getVersion(), "unknown");
    void* library = dlopen(argv[1], RTLD_NOW);
    if (!library) return 1;
    auto version = reinterpret_cast<const char* (*)()>(dlsym(library, "guestVersion"));
    const bool matches = version && std::strcmp(version(), trussc::getVersion()) == 0;
    std::puts(trussc::getVersion());
    dlclose(library);
    return matches ? 0 : 1;
}
''', encoding='utf-8')
            (project / 'guest.cpp').write_text('''#include "tcVersion.h"
extern "C" const char* guestVersion() { return trussc::getVersion(); }
''', encoding='utf-8')
            (project / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(version_fixture C CXX)
set(TC_ROOT "${{CMAKE_CURRENT_SOURCE_DIR}}")
{detection}
add_library(TrussC STATIC include/tc/utils/tcVersion.cpp unrelated.cpp unrelated.c)
{recipe}
include_directories(include/tc/utils)
add_executable(host main.cpp)
target_link_libraries(host PRIVATE TrussC dl)
target_link_options(host PRIVATE -rdynamic)
add_library(guest SHARED guest.cpp)
target_compile_definitions(guest PRIVATE TC_VERSION_LINKED)
add_executable(fallback main.cpp)
target_link_libraries(fallback PRIVATE dl)
''', encoding='utf-8')
            build = project / 'build'
            env = dict(os.environ, PATH=str(tools) + os.pathsep + os.environ['PATH'])

            def run(command):
                return run_build(list(map(str, command)), env=env, check=True,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                 text=True, encoding='utf-8').stdout

            def objects():
                return {p: p.stat().st_mtime_ns for p in
                        (build / 'CMakeFiles/TrussC.dir').rglob('*.o')}

            configure = ['cmake', '-S', project, '-B', build, '-G', generator]
            for version, expected in (('v1.2.3', 'v1.2.3'),
                                      ('v1.2.3-dirty', 'v1.2.3-dirty'),
                                      ('v1.2.3', 'v1.2.3'),
                                      ('', 'unknown'),
                                      ('', 'v1.0.0-archive')):
                if expected.endswith('-archive'):
                    (project / '.git_archival.txt').write_text(
                        'describe: v1.0.0-archive\n', encoding='utf-8')
                env['FIXTURE_VERSION'] = version
                before = objects()
                run(configure)
                run(['cmake', '--build', build])
                after = objects()
                self.assertEqual(len(after), 3)
                if before:
                    changed = [p.name for p in before if before[p] != after[p]]
                    self.assertEqual(changed, ['tcVersion.cpp.o'])
                self.assertEqual(run([build / 'host', build / 'libguest.so']).strip(), expected)
                run([build / 'fallback'])
                run(configure)
                run(['cmake', '--build', build])
                self.assertEqual(after, objects(), 'unchanged version rebuilt core objects')


if __name__ == '__main__':
    unittest.main()
