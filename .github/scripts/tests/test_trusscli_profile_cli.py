"""One-shot command tests with the real command and a socket-free MCP transport."""
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parents[3]
CLI = Path(os.environ.get('TRUSSCLI', ROOT / 'tools/trusscli/bin/trusscli'))


@unittest.skipUnless(os.name == 'posix' and shutil.which(os.environ.get('CXX', 'c++')),
                     'uses a POSIX command driver')
class ProfileCliTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.scratch = tempfile.TemporaryDirectory(prefix='profile-command-')
        cls.addClassCleanup(cls.scratch.cleanup)
        cls.base = Path(cls.scratch.name)
        production = (ROOT / 'tools/trusscli/src/main.cpp').read_text(encoding='utf-8')
        command = production.split('static void printProfileHelp()', 1)[1]
        command = 'static void printProfileHelp()' + command.split('// Subcommand: pack', 1)[0]
        source = cls.base / 'command.cpp'
        source.write_text(r'''
#include "RunMonitor.h"
#include "RunMcpInfo.h"
#include "ProfileReport.h"
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>
using namespace std;
namespace fs = std::filesystem;
bool stdoutIsTty() { return false; }
namespace projectOps {
string detectProjectRoot() { return {}; }
fs::path runMcpInfoPath(const string& project) { return fs::path(project) / "run-mcp.json"; }
RunMonitor::~RunMonitor() = default;
void RunMonitor::finish() {}
void RunMonitor::start(int64_t pid, int, const string&) {
    data_.pid = pid;
    data_.state = MonitorSnapshot::State::Connected;
    data_.fps.push_back({0, 60});
    published_ = make_shared<const MonitorSnapshot>(data_);
}
shared_ptr<const MonitorSnapshot> RunMonitor::snapshot() const { return published_; }
nlohmann::json RunMonitor::callTool(const char* tool, const nlohmann::json& args, bool* error, nlohmann::json* body) {
    using Json = nlohmann::json;
    if (error) *error = false;
    if (string(tool) == "tc_get_health") return {{"pid", getpid()}};
    if (string(tool) == "tc_get_node_tree") return Json::object();
    static bool running = getenv("ALREADY_RUNNING");
    const string action = args.value("action", "read");
    { ofstream log(getenv("ACTION_LOG"), ios::app); log << args.dump() << endl; }
    if (getenv("UNSUPPORTED")) {
        if (error) *error = true;
        if (body) *body = {{"supported", false}, {"message", "Profiler unavailable; use RelWithDebInfo"}};
        return {};
    }
    if (getenv("LEGACY") && args.contains("tree")) {
        if (error) *error = true;
        if (body) *body = {{"message", "unknown tree field"}};
        return {};
    }
    if (getenv("FAIL_START") && action == "start") return {};
    if (action == "start") running = true;
    if (action == "stop") running = false;
    return {{"status", "ok"}, {"supported", true}, {"running", running},
        {"seconds", 1}, {"sampleHz", 1000}, {"samples", 100}, {"marker", "raw-response"},
        {"threads", Json::array({{{"id", "2"}, {"name", "Audio"}, {"entry", ""}, {"samples", 50}, {"main", false}}})}};
}
}
int main(int argc, char** argv) {
    if (argc == 3 && string(argv[1]) == "write-info") {
        const auto started = projectOps::processStartTime(getpid());
        if (started.empty() || !projectOps::processIdentityMatches(getpid(), started) ||
            projectOps::processIdentityMatches(getpid(), started + "different")) return 1;
        projectOps::writeRunMcpInfo(argv[2], {{"startTime", started}, {"token", "fixture"}});
        return 0;
    }
    vector<string> args(argv + 1, argv + argc);
    return cmdProfile(args);
}
'''.replace('int main(int argc', command + '\nint main(int argc'), encoding='utf-8')
        cls.driver = cls.base / 'command'
        sources = ('RunMcpInfo', 'ProfileReport', 'RunProfile', 'AddressSymbolizer',
                   'ProcessCapture', 'ClassGraph', 'IncludeGraph', 'IncludeGraphMonitor', 'GraphLayout')
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++20', '-pthread',
                        '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'tools/trusscli/src'),
                        '-I', str(ROOT / 'core/include'), str(source),
                        *[str(ROOT / f'tools/trusscli/src/{name}.cpp') for name in sources],
                        '-o', str(cls.driver)], check=True)

    def setUp(self):
        self.log = self.base / (self._testMethodName + '.log')
        self.env = dict(os.environ, ACTION_LOG=str(self.log))

    def run_command(self, *args, **env):
        return subprocess.run([str(self.driver), '--port', '1234', '--seconds', '1', *args],
                              env=dict(self.env, **env), capture_output=True, encoding='utf-8', timeout=15)

    def actions(self):
        return [json.loads(line) for line in self.log.read_text(encoding='utf-8').splitlines()]

    def test_json_is_raw_and_sampler_restored(self):
        result = self.run_command('--json')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(json.loads(result.stdout)['marker'], 'raw-response')
        self.assertNotIn('\x1b', result.stdout)
        self.assertEqual([a['action'] for a in self.actions()], ['read', 'start', 'stop'])

    def test_existing_sampler_is_left_running(self):
        result = self.run_command('--json', ALREADY_RUNNING='1')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertTrue(json.loads(result.stdout)['running'])
        self.assertEqual([a['action'] for a in self.actions()], ['read', 'read'])

    def test_thread_json_and_unknown_thread(self):
        result = self.run_command('--json', '--thread', 'aud')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(self.actions()[-1]['thread'], '2')
        self.log.unlink()
        result = self.run_command('--thread', 'missing')
        self.assertEqual(result.returncode, 1)
        self.assertIn('No thread matches', result.stderr)
        self.assertEqual(self.actions()[-1]['action'], 'stop')

    def test_unsupported_and_ambiguous_start_fail(self):
        result = self.run_command('--json', UNSUPPORTED='1')
        self.assertEqual(result.returncode, 2)
        self.assertEqual(result.stdout, '')
        self.assertIn('RelWithDebInfo', result.stderr)
        self.log.unlink()
        result = self.run_command('--json', FAIL_START='1')
        self.assertEqual(result.returncode, 2)
        self.assertEqual(self.actions()[-1]['action'], 'stop')

    def test_old_app_retries_without_tree(self):
        result = self.run_command(LEGACY='1')
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn('newer TrussC', result.stdout)
        self.assertNotIn('\x1b', result.stdout)
        self.assertNotIn('tree', self.actions()[-1])

    def test_interrupt_restores_sampler(self):
        for signum in (signal.SIGTERM, signal.SIGINT):
            with self.subTest(signal=signum):
                self.log.unlink(missing_ok=True)
                process = subprocess.Popen([str(self.driver), '--port', '1234', '--seconds', '30', '--json'],
                                           env=self.env, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                           encoding='utf-8')
                try:
                    deadline = time.monotonic() + 10
                    while not self.log.exists() or 'start' not in self.log.read_text(encoding='utf-8'):
                        self.assertIsNone(process.poll())
                        self.assertLess(time.monotonic(), deadline, 'sampler did not start')
                        time.sleep(0.01)
                    process.send_signal(signum)
                    stdout, stderr = process.communicate(timeout=10)
                    self.assertEqual(process.returncode, 128 + signum, stderr)
                    self.assertEqual(stdout, '')
                    self.assertEqual(self.actions()[-1]['action'], 'stop')
                finally:
                    if process.poll() is None:
                        process.kill()
                    process.communicate()

    def test_private_attachment_and_identity(self):
        path = self.base / 'run-mcp.json'
        path.write_text('old', encoding='utf-8')
        path.chmod(0o666)
        subprocess.run([str(self.driver), 'write-info', str(path)], check=True)
        self.assertEqual(path.stat().st_mode & 0o777, 0o600)
        self.assertEqual(json.loads(path.read_text(encoding='utf-8'))['token'], 'fixture')

    def test_stale_pid_identity_is_rejected_before_connecting(self):
        project = self.base / 'stale-project'
        project.mkdir()
        (project / 'run-mcp.json').write_text(json.dumps({
            'pid': os.getpid(), 'startTime': 'different-creation-time',
            'port': 1234, 'token': 'fixture'}), encoding='utf-8')
        result = subprocess.run([str(self.driver), '-p', str(project)], env=self.env,
                                capture_output=True, encoding='utf-8', timeout=10)
        self.assertEqual(result.returncode, 2)
        self.assertIn('changed identity', result.stderr)
        self.assertFalse(self.log.exists())

    def test_removed_options_and_strict_numbers(self):
        for args in (('--watch',), ('--interval', '2'), ('--seconds', '1junk')):
            result = self.run_command(*args)
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        result = subprocess.run([str(CLI), 'run', '--profile'], capture_output=True,
                                encoding='utf-8', timeout=10)
        self.assertEqual(result.returncode, 1)
        self.assertIn('unknown option', result.stderr)


if __name__ == '__main__':
    unittest.main()
