"""Build-time metadata, unchanged outputs, fallbacks and host/guest sharing."""
import json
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


@unittest.skipUnless(sys.platform.startswith('linux'), 'Linux host/guest fixture')
class BuildInfoTests(unittest.TestCase):
    def test_build_metadata(self):
        production = (ROOT / 'core/cmake/trussc_app.cmake').read_text(encoding='utf-8')
        block = production[production.index('    # Only this small source carries the time.'):
                           production.index('    # Ensure the hot reload check')]
        scratch = ROOT / '.build'
        scratch.mkdir(exist_ok=True)
        for generator in ('Unix Makefiles', 'Ninja', 'Ninja Multi-Config'):
            if generator.startswith('Ninja') and not shutil.which('ninja'):
                continue
            with self.subTest(generator=generator), tempfile.TemporaryDirectory(dir=scratch, prefix='build-info-') as temporary:
                project = Path(temporary)
                (project / 'main.cpp').write_text(r'''
#include "tcBuildInfo.h"
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
int main(int argc, char** argv) {
    using B = trussc::BuildInfo;
    if (argc == 1) {
        return std::strcmp(B::date(), "unknown") || std::strcmp(B::time(), "unknown") ||
            std::strcmp(B::dateTime(), "unknown") || B::timestamp() || B::year() ||
            B::month() || B::day() || B::hour() || B::minute() || B::second();
    }
    void* guest = dlopen(argv[1], RTLD_NOW);
    if (!guest) { std::fprintf(stderr, "%s\n", dlerror()); return 1; }
    auto check = reinterpret_cast<bool (*)(int64_t, const char*)>(dlsym(guest, "check"));
    const bool matches = check && check(B::timestamp(), B::dateTime());
    std::printf("%s|%s|%s|%lld|%d|%d|%d|%d|%d|%d\n", B::date(), B::time(),
        B::dateTime(), static_cast<long long>(B::timestamp()), B::year(), B::month(),
        B::day(), B::hour(), B::minute(), B::second());
    dlclose(guest);
    return matches ? 0 : 1;
}
''', encoding='utf-8')
                (project / 'guest.cpp').write_text(r'''
#include "tcBuildInfo.h"
#include <cstring>
extern "C" bool check(int64_t stamp, const char* dateTime) {
    return stamp == trussc::BuildInfo::timestamp() &&
        std::strcmp(dateTime, trussc::BuildInfo::dateTime()) == 0;
}
''', encoding='utf-8')
                (project / 'CMakeLists.txt').write_text(f'''
cmake_minimum_required(VERSION 3.20)
project(host CXX)
set(TRUSSC_DIR "{ROOT}/core")
include_directories("${{TRUSSC_DIR}}/include")
add_library(core STATIC "${{TRUSSC_DIR}}/include/impl/tcBuildInfo.cpp")
add_executable(fallback main.cpp)
target_link_libraries(fallback PRIVATE core dl)
add_executable(host main.cpp)
target_link_libraries(host PRIVATE core dl)
target_link_options(host PRIVATE -rdynamic)
add_library(guest SHARED guest.cpp)
{block}
''', encoding='utf-8')
                build = project / 'build'
                env = dict(os.environ, TZ='UTC', SOURCE_DATE_EPOCH='1798761600')
                configure = ['cmake', '-S', str(project), '-B', str(build), '-G', generator,
                             '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON']
                def run(command):
                    return run_build(command, env=env, check=True, stdout=subprocess.PIPE,
                                     stderr=subprocess.STDOUT, text=True, encoding='utf-8').stdout
                run(configure)
                run(['cmake', '--build', str(build), '--config', 'Release'])
                binary = build / 'Release' if generator == 'Ninja Multi-Config' else build
                def output():
                    return subprocess.check_output([str(binary / 'host'), str(binary / 'libguest.so')],
                                                   text=True, encoding='utf-8').strip()
                expected = '2027-01-01|00:00:00|2027-01-01 00:00:00|1798761600|2027|1|1|0|0|0'
                self.assertEqual(output(), expected)
                subprocess.run([str(binary / 'fallback')], check=True)
                source = build / 'tc_build_info/Release/tc_build_info.cpp'
                first_mtime = source.stat().st_mtime_ns
                same_second_objects = {p: p.stat().st_mtime_ns for p in build.rglob('*.o')}
                run(['cmake', '--build', str(build), '--config', 'Release'])
                self.assertEqual(source.stat().st_mtime_ns, first_mtime)
                self.assertTrue(all(p.stat().st_mtime_ns == mtime
                                    for p, mtime in same_second_objects.items()))
                self.assertEqual(output(), expected)
                commands = json.loads((build / 'compile_commands.json').read_text(encoding='utf-8'))
                self.assertTrue(all('TRUSSC_BUILD_' not in item['command'] for item in commands))
                objects = {p: p.stat().st_mtime_ns for p in build.rglob('*.o')}
                env['SOURCE_DATE_EPOCH'] = '1798794309'  # 09:05:09; decimal, not octal
                run(['cmake', '--build', str(build), '--config', 'Release'])
                self.assertEqual(output(),
                    '2027-01-01|09:05:09|2027-01-01 09:05:09|1798794309|2027|1|1|9|5|9')
                changed = [str(p) for p, mtime in objects.items() if p.stat().st_mtime_ns != mtime]
                self.assertEqual(len(changed), 1, changed)
                self.assertIn('tc_build_info.cpp.o', changed[0])
                objects = {p: p.stat().st_mtime_ns for p in objects}
                run(configure)
                env['SOURCE_DATE_EPOCH'] = '1798794310'
                run(['cmake', '--build', str(build), '--config', 'Release'])
                changed = [str(p) for p, mtime in objects.items() if p.stat().st_mtime_ns != mtime]
                self.assertEqual(len(changed), 1, changed)
                self.assertIn('tc_build_info.cpp.o', changed[0])
                env['TZ'] = 'JST-9'
                run(['cmake', '--build', str(build), '--config', 'Release'])
                self.assertEqual(output(),
                    '2027-01-01|18:05:10|2027-01-01 18:05:10|1798794310|2027|1|1|18|5|10')
                if generator == 'Ninja Multi-Config':
                    release_source = source.read_bytes()
                    run(['cmake', '--build', str(build), '--config', 'Debug'])
                    self.assertTrue((build / 'tc_build_info/Debug/tc_build_info.cpp').is_file())
                    self.assertEqual(source.read_bytes(), release_source)


if __name__ == '__main__':
    unittest.main()
