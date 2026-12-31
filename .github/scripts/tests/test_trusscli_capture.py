"""Captured git lifetime regressions, with a native fake git and the real CLI.

Run through tcbuild.sh with TRUSSCLI pointing at the CLI under test. The fake
holds stdout open for a minute; communicate's deadline checks both CLI completion
and pipe EOF, rather than asserting a scheduler-dependent elapsed duration.
"""
import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]
EXE = '.exe' if sys.platform == 'win32' else ''
CLI = Path(os.environ.get('TRUSSCLI', ROOT / ('tools/trusscli/bin/trusscli' + EXE))).resolve()
COMPILER = os.environ.get('CXX') or shutil.which('c++') or shutil.which('cl')

FAKE_GIT = r'''
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif
int main(int argc, char** argv) {
    const bool linger = argc == 2 && std::string(argv[1]) == "--linger";
    bool describe = false;
    for (int i = 1; i < argc; ++i) if (std::string(argv[i]) == "describe") describe = true;
    if (!describe && !linger) return 1; // Other metadata probes fail quietly.
    if (!linger) {
        std::ofstream parent(std::getenv("FAKE_GIT_PARENT_PID"));
#ifdef _WIN32
        parent << GetCurrentProcessId();
#else
        parent << getpid();
#endif
    }
    const std::string mode = std::getenv("FAKE_GIT_MODE");
    if (mode == "success") { std::cout << "v1.2.3\r\n"; return 0; }
    if (mode == "failure") { std::cout << "not-a-version\n"; return 1; }
    if ((mode == "descendant" || mode == "tree-sleep") && !linger) {
#ifdef _WIN32
        std::string command = "\"" + std::string(argv[0]) + "\" --linger";
        STARTUPINFOA startup = {};
        startup.cb = sizeof(startup);
        startup.dwFlags = STARTF_USESTDHANDLES;
        startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION process = {};
        if (!CreateProcessA(nullptr, command.data(), nullptr, nullptr, TRUE, 0,
                            nullptr, nullptr, &startup, &process)) return 2;
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
#else
        const auto child = fork();
        if (child < 0) return 2;
        if (child == 0) { execl(argv[0], argv[0], "--linger", nullptr); _exit(2); }
#endif
        // Wait for the descendant to record its PID before the wrapper exits.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(60);
        while (!std::ifstream(std::getenv("FAKE_GIT_PID"))) {
            if (std::chrono::steady_clock::now() >= deadline) return 2;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (mode == "tree-sleep") std::this_thread::sleep_for(std::chrono::seconds(60));
        std::cout << "v1.2.3\n";
        return 0;
    }
    {
        std::ofstream file(std::getenv("FAKE_GIT_PID"));
#ifdef _WIN32
        file << GetCurrentProcessId();
#else
        file << getpid();
#endif
    }
    std::cout << "incomplete-version" << std::flush;
    std::this_thread::sleep_for(std::chrono::seconds(60));
    return 0;
}
'''


def process_alive(pid):
    if sys.platform == 'win32':
        kernel = ctypes.WinDLL('kernel32', use_last_error=True)
        kernel.OpenProcess.argtypes = [ctypes.c_ulong, ctypes.c_int, ctypes.c_ulong]
        kernel.OpenProcess.restype = ctypes.c_void_p
        kernel.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
        kernel.CloseHandle.argtypes = [ctypes.c_void_p]
        handle = kernel.OpenProcess(0x100000, False, pid)  # SYNCHRONIZE
        if not handle:
            if ctypes.get_last_error() != 87:  # ERROR_INVALID_PARAMETER: PID no longer exists.
                raise ctypes.WinError(ctypes.get_last_error())
            return False
        try:
            return kernel.WaitForSingleObject(handle, 0) == 258  # WAIT_TIMEOUT
        finally:
            kernel.CloseHandle(handle)
    # Descendants can briefly remain zombies under a container's init. They
    # have exited and no longer own descriptors; the direct child is reaped.
    status = Path(f'/proc/{pid}/stat')
    if sys.platform == 'linux':
        try:
            if status.read_text(encoding='utf-8').rsplit(')', 1)[1].split()[0] == 'Z':
                return False
        except FileNotFoundError:
            return False
    try:
        os.kill(pid, 0)
        return True
    except ProcessLookupError:
        return False


@unittest.skipUnless(CLI.is_file() and COMPILER and shutil.which(COMPILER),
                     'needs built TRUSSCLI and a C++ compiler')
class CaptureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.scratch = tempfile.TemporaryDirectory(prefix='trusscli-capture-')
        cls.addClassCleanup(cls.scratch.cleanup)
        cls.base = Path(cls.scratch.name)
        source = cls.base / 'fake-git.cpp'
        source.write_text(FAKE_GIT, encoding='utf-8')
        cls.git = cls.base / ('git' + EXE)
        if Path(COMPILER).stem.lower() in ('cl', 'clang-cl'):
            command = [COMPILER, '/nologo', '/std:c++17', '/EHsc', '/W4', '/WX', '/D_CRT_SECURE_NO_WARNINGS', str(source),
                       '/Fe:' + str(cls.git), '/Fo:' + str(cls.base / 'fake-git.obj')]
        else:
            command = [COMPILER, '-std=c++17', '-pthread', '-Wall', '-Wextra', '-Werror',
                       str(source), '-o', str(cls.git)]
        subprocess.run(command, check=True)

    def query(self, mode):
        pid_file = self.base / (mode + '.pid')
        parent_file = self.base / (mode + '-parent.pid')
        env = dict(os.environ, PATH=str(self.base) + os.pathsep + os.environ['PATH'],
                   TRUSSC_DIR=str(ROOT), FAKE_GIT_MODE=mode, FAKE_GIT_PID=str(pid_file),
                   FAKE_GIT_PARENT_PID=str(parent_file))
        process = subprocess.Popen([str(CLI), 'version'], cwd=self.base, env=env,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                   encoding='utf-8')
        try:
            # Five-second production bound, with five seconds for process startup
            # and CI scheduling. This also requires EOF on both caller pipes.
            output, errors = process.communicate(timeout=10)
            self.assertEqual(process.returncode, 0, output + errors)
            if pid_file.exists():
                pid = int(pid_file.read_text(encoding='utf-8'))
                deadline = time.monotonic() + 5
                while process_alive(pid) and time.monotonic() < deadline:
                    time.sleep(0.01)
                self.assertFalse(process_alive(pid), f'captured git {pid} survived the CLI')
            return output, pid_file
        finally:
            if process.poll() is None:
                process.kill()
            # Cleanup also runs when the regression fails against an old CLI.
            for path in (pid_file, parent_file):
                if path.exists():
                    pid = int(path.read_text(encoding='utf-8'))
                    if process_alive(pid):
                        if sys.platform == 'win32':
                            subprocess.run(['taskkill', '/PID', str(pid), '/F'], capture_output=True, check=False)
                        else:
                            os.kill(pid, 9)
            process.communicate(timeout=5)

    def test_sleeping_git_is_killed_and_caller_pipe_reaches_eof(self):
        output, pid_file = self.query('sleep')
        self.assertTrue(pid_file.is_file(), 'fake git was not invoked')
        self.assertIn('TrussC   (version unknown)', output)
        self.assertNotIn('incomplete-version', output)

    def test_timeout_kills_descendants_without_waiting_for_orphan_zombies(self):
        output, pid_file = self.query('tree-sleep')
        self.assertTrue(pid_file.is_file(), 'fake git descendant was not invoked')
        self.assertIn('TrussC   (version unknown)', output)

    def test_successful_git_version_is_trimmed(self):
        output, _ = self.query('success')
        self.assertIn('TrussC   v1.2.3 at ', output)

    def test_failed_git_discards_output(self):
        output, _ = self.query('failure')
        self.assertIn('TrussC   (version unknown)', output)
        self.assertNotIn('not-a-version', output)

    def test_exited_wrapper_does_not_leave_captured_descendant(self):
        _, pid_file = self.query('descendant')
        self.assertTrue(pid_file.is_file(), 'fake git descendant was not invoked')


if __name__ == '__main__':
    unittest.main()
