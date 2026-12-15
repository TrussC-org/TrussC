"""Compile the job selector natively and with a mocked Windows memory API.

Run through tcbuild.sh. The mock checks arithmetic and output; it does not
replace a Windows build or PowerShell/batch verification.
"""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


@unittest.skipUnless(sys.platform == 'linux' and shutil.which(os.environ.get('CXX', 'c++')),
                     'requires a Linux GCC/Clang-style compiler')
class BuildPreferencesTests(unittest.TestCase):
    def test_native_and_windows_memory_jobs(self):
        with tempfile.TemporaryDirectory(prefix='build-preferences-') as temporary:
            scratch = Path(temporary)
            (scratch / 'windows.h').write_text(r'''
#pragma once
struct MEMORYSTATUSEX {
    unsigned long dwLength;
    unsigned long long ullAvailPhys;
};
inline unsigned long long availableBytes = 0;
inline bool querySucceeds = true;
inline int queryCalls = 0;
inline int GlobalMemoryStatusEx(MEMORYSTATUSEX* status) {
    ++queryCalls;
    if (status->dwLength != sizeof(MEMORYSTATUSEX)) return 0;
    status->ullAvailPhys = availableBytes;
    return querySucceeds;
}
''', encoding='utf-8')
            # Load host library headers before selecting the Windows branch:
            # this mocks the OS API, not libstdc++'s platform configuration.
            source = scratch / 'main.cpp'
            source.write_text(r'''
#include "GeneratedFile.h"
#include <filesystem>
#include <stdexcept>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <nlohmann/json.hpp>
#include <cassert>
#ifdef TEST_WINDOWS
#undef __linux__
#define _WIN32
// Exercise the header even when windows.h was previously included with macros.
#define max(a, b) windows_max_macro(a, b)
#endif
#include "BuildPreferences.h"
int main() {
    using trusscliBuild::parallelBuildJobs;
    std::ostringstream output;
    assert(parallelBuildJobs(7, false, output) == 7);
    assert(output.str() == "  * Parallel jobs: 7 (-j)\n");
#ifdef TEST_WINDOWS
    const int cpuLimit = (std::max)(1u, std::thread::hardware_concurrency()) + 2;
    assert(queryCalls == 0); // -j wins without a memory query.
    const unsigned long long gib = 1024ull * 1024 * 1024;
    for (const auto bytes : {0ull, gib / 2, gib * 3 / 2 - 1, gib * 3 / 2,
                             gib * 3, gib * 54 / 10, gib * 4096}) {
        availableBytes = bytes;
        output.str("");
        const int expected = (std::min)(cpuLimit,
            (std::max)(1, static_cast<int>(bytes / (gib * 3 / 2))));
        assert(parallelBuildJobs(0, false, output) == expected);
        if (expected < cpuLimit) {
            assert(output.str().find("Parallel jobs limited to " + std::to_string(expected))
                   != std::string::npos);
        }
        output.str("");
        assert(parallelBuildJobs(0, true, output) == expected);
        assert(output.str().empty());
    }
    querySucceeds = false;
    assert(parallelBuildJobs() == cpuLimit);
#else
    const int jobs = parallelBuildJobs();
    assert(jobs >= 1 && jobs <= sysconf(_SC_NPROCESSORS_ONLN) + 2);
#endif
    assert(trusscliBuild::parallelBuildArg(2, output) == "--parallel=2");
}
''', encoding='utf-8')
            for mocked in (False, True):
                with self.subTest(windows_mock=mocked):
                    executable = scratch / ('mocked' if mocked else 'native')
                    command = [os.environ.get('CXX', 'c++'), '-std=c++20', '-Wall',
                               '-Wextra', '-Werror', '-pthread', '-I', str(scratch),
                               '-I', str(ROOT / 'tools/trusscli/src'),
                               '-I', str(ROOT / 'core/include'), str(source),
                               '-o', str(executable)]
                    if mocked:
                        command.append('-DTEST_WINDOWS')
                    subprocess.run(command, check=True)
                    subprocess.run([str(executable)], check=True)


if __name__ == '__main__':
    unittest.main()
