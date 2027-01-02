"""Captured git lifetime regressions, with a native fake git and the real CLI.

Run through tcbuild.sh with TRUSSCLI pointing at the CLI under test. The fake
holds stdout open for a minute; communicate's deadline checks both CLI completion
and pipe EOF, rather than asserting a scheduler-dependent elapsed duration.
"""
import ctypes
import errno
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
    if (mode == "tree-sleep" && !linger) {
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
        std::this_thread::sleep_for(std::chrono::seconds(60));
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
            # Leave scheduling headroom around the five-second production bound.
            # Completion also requires EOF on both caller pipes.
            output, errors = process.communicate(timeout=30)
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


CAPTURE_DRIVER = r'''
#include "ProcessCapture.h"
#include <iostream>
#include <string>
#include <vector>
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    projectOps::ProcessOptions options;
    projectOps::CancelHandle cancel;
    const std::string mode = argv[1];
    if (mode == "cancel") options.cancel = &cancel;
    if (mode == "timeout") options.timeout = std::chrono::seconds(60);
    const std::vector<std::string> command(argv + 2, argv + argc);
    const auto result = projectOps::runProcess(command, [](const char* data, size_t size) {
        std::cout.write(data, size);
    }, options);
    return result.stopped || result.timedOut ? 3 : result.exitCode;
}
'''

# Like credential-cache and desktop launchers, this helper closes its stdio
# before the direct child returns. Keep its process group to catch group kills;
# setsid() would hide that regression on POSIX.
BACKGROUND_HELPER = r'''
import os
from pathlib import Path
import sys
import time
pid_file = Path(sys.argv[1])
if os.fork() == 0:
    for descriptor in (0, 1, 2):
        os.close(descriptor)
    pid_file.write_text(str(os.getpid()), encoding='utf-8')
    time.sleep(60)
    os._exit(0)
while not pid_file.exists() or not pid_file.read_text(encoding='utf-8'):
    time.sleep(0.01)
print('helper ready', flush=True)
'''

TTY_READER = r'''
import os
from pathlib import Path
import sys
Path(sys.argv[1]).write_text(str(os.getpid()), encoding='utf-8')
tty = os.open('/dev/tty', os.O_RDWR)
os.write(tty, b'passphrase: ')
value = os.read(tty, 1024)
os.close(tty)
print('accepted=' + value.decode().strip(), flush=True)
'''


@unittest.skipUnless(os.name == 'posix' and COMPILER and shutil.which(COMPILER),
                     'needs POSIX and a C++ compiler')
class CaptureCompatibilityTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.scratch = tempfile.TemporaryDirectory(prefix='capture-')
        cls.addClassCleanup(cls.scratch.cleanup)
        cls.base = Path(cls.scratch.name)
        source = cls.base / 'driver.cpp'
        source.write_text(CAPTURE_DRIVER, encoding='utf-8')
        cls.driver = cls.base / 'driver'
        subprocess.run([COMPILER, '-std=c++17', '-pthread', '-Wall', '-Wextra', '-Werror',
                        '-I', str(ROOT / 'tools/trusscli/src'), str(source),
                        str(ROOT / 'tools/trusscli/src/ProcessCapture.cpp'),
                        '-o', str(cls.driver)], check=True)

    def test_successful_capture_preserves_background_helper(self):
        for mode in ('default', 'cancel', 'timeout'):
            with self.subTest(mode=mode):
                pid_file = self.base / (mode + '.pid')
                try:
                    result = subprocess.run([str(self.driver), mode, sys.executable, '-c',
                                             BACKGROUND_HELPER, str(pid_file)],
                                            capture_output=True, text=True, encoding='utf-8', timeout=30)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn('helper ready', result.stdout)
                    self.assertTrue(pid_file.is_file(), 'helper did not start')
                    pid = int(pid_file.read_text(encoding='utf-8'))
                    # Give an erroneous asynchronous success cleanup time to run.
                    time.sleep(0.1)
                    self.assertTrue(process_alive(pid), 'successful capture killed the helper')
                finally:
                    if pid_file.exists():
                        pid = int(pid_file.read_text(encoding='utf-8'))
                        if process_alive(pid):
                            os.kill(pid, 9)

    @unittest.skipUnless(shutil.which('git'), 'needs git credential-cache')
    def test_successful_capture_preserves_git_credential_cache(self):
        # A private, short socket path avoids touching the user's credential cache.
        command = [shutil.which('git'), 'credential-cache', '--socket=' + str(self.base / 'socket')]
        try:
            stored = subprocess.run([str(self.driver), 'default', *command, 'store'],
                                    input='protocol=https\nhost=example.invalid\nusername=fixture\n'
                                          'password=fixture-only\n\n',
                                    capture_output=True, text=True, encoding='utf-8', timeout=30)
            self.assertEqual(stored.returncode, 0, stored.stdout + stored.stderr)
            found = subprocess.run([*command, 'get'],
                                   input='protocol=https\nhost=example.invalid\n\n',
                                   capture_output=True, text=True, encoding='utf-8', timeout=30)
            self.assertEqual(found.returncode, 0, found.stderr)
            self.assertIn('password=fixture-only', found.stdout)
        finally:
            subprocess.run([*command, 'exit'], capture_output=True, timeout=30, check=False)

    def test_captured_child_can_read_controlling_tty(self):
        import pty
        import select

        pid_file = self.base / 'tty.pid'
        child, master = pty.fork()
        if child == 0:
            os.execv(str(self.driver), [str(self.driver), 'default', sys.executable,
                                      '-c', TTY_READER, str(pid_file)])
        transcript = b''
        status = None
        sent = False
        try:
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                if select.select([master], [], [], 0.05)[0]:
                    try:
                        data = os.read(master, 8192)
                    except OSError as error:
                        if error.errno != errno.EIO:
                            raise
                        break
                    if not data:
                        break
                    transcript += data
                    if b'passphrase: ' in transcript and not sent:
                        os.write(master, b'fixture-passphrase\n')
                        sent = True
                if status is None:
                    waited, value = os.waitpid(child, os.WNOHANG)
                    if waited:
                        status = value
            if status is None:
                waited, value = os.waitpid(child, os.WNOHANG)
                if waited:
                    status = value
            self.assertIn(b'accepted=fixture-passphrase', transcript)
            # The last output can precede the driver's exit by a scheduling tick.
            while status is None and time.monotonic() < deadline:
                waited, value = os.waitpid(child, os.WNOHANG)
                if waited:
                    status = value
                else:
                    time.sleep(0.01)
            self.assertEqual(status, 0, transcript.decode(errors='replace'))
        finally:
            if pid_file.exists():
                pid = int(pid_file.read_text(encoding='utf-8'))
                if process_alive(pid):
                    os.kill(pid, 9)
            if status is None:
                os.kill(child, 9)
                os.waitpid(child, 0)
            os.close(master)


if __name__ == '__main__':
    unittest.main()
