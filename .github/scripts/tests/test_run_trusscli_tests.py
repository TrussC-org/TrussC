"""Headless regression checks for bounded per-module unittest discovery."""
import contextlib
import importlib.util
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / '.github/scripts/run_trusscli_tests.py'
spec = importlib.util.spec_from_file_location('run_trusscli_tests', SCRIPT)
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class RunnerTests(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory(prefix='test-cli-runner-')
        self.addCleanup(self.scratch.cleanup)
        self.base = Path(self.scratch.name)
        self.tests = self.base / 'tests with spaces'
        self.tests.mkdir()
        self.logs = self.base / 'logs'

    def module(self, name, body):
        (self.tests / name).write_text(body, encoding='utf-8')

    def run_cli(self, *args):
        return subprocess.run([sys.executable, str(SCRIPT), '--test-dir', str(self.tests),
                               '--log-dir', str(self.logs), *args],
                              capture_output=True, text=True, encoding='utf-8', timeout=30)

    def test_discovery_preserves_imported_tests_and_all_modules(self):
        self.module('test_trusscli_a.py', 'import unittest\nclass A(unittest.TestCase):\n'
                    '    def test_a(self): pass\n')
        self.module('test_trusscli_b.py', 'from test_trusscli_a import A\n')
        self.module('test_other.py', 'raise RuntimeError("must not run")\n')
        result = self.run_cli('--jobs', '2')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        serial = subprocess.run([sys.executable, '-m', 'unittest', 'discover',
                                 '-s', str(self.tests), '-p', 'test_trusscli_*.py', '-v'],
                                capture_output=True, text=True, encoding='utf-8', timeout=30)
        self.assertEqual(serial.returncode, 0, serial.stderr)
        # Imported TestCases are intentionally discovered in both modules.
        self.assertEqual(result.stdout.count('test_a (test_trusscli_a.A.test_a)'), 2)
        self.assertEqual(serial.stderr.count('test_a (test_trusscli_a.A.test_a)'), 2)
        self.assertEqual({p.name for p in self.logs.iterdir()},
                         {'test_trusscli_a.log', 'test_trusscli_b.log'})
        self.assertIn('Module wall times (slowest first):', result.stdout)
        # CI uses the defaults: two workers and automatically cleaned temporary logs.
        defaults = subprocess.run([sys.executable, str(SCRIPT), '--test-dir', str(self.tests)],
                                  capture_output=True, text=True, encoding='utf-8', timeout=30)
        self.assertEqual(defaults.returncode, 0, defaults.stdout + defaults.stderr)
        self.assertIn('Running 2 modules with 2 workers', defaults.stdout)

    def test_failure_and_import_error_do_not_skip_later_modules(self):
        self.module('test_trusscli_a.py', 'import unittest\nclass A(unittest.TestCase):\n'
                    '    def test_fail(self): self.fail("failure evidence")\n')
        self.module('test_trusscli_b.py', 'raise RuntimeError("import evidence")\n')
        self.module('test_trusscli_c.py', 'import unittest\nclass C(unittest.TestCase):\n'
                    '    def test_pass(self): pass\n')
        result = self.run_cli('--jobs', '1')
        self.assertEqual(result.returncode, 1)
        for evidence in ('failure evidence', 'import evidence', 'test_pass'):
            self.assertIn(evidence, result.stdout)
        self.assertEqual(len(list(self.logs.glob('*.log'))), 3)

    def test_empty_inventory_and_invalid_worker_count_fail(self):
        self.assertEqual(self.run_cli().returncode, 1)
        for count in ('0', '-1', 'invalid'):
            self.assertEqual(self.run_cli('--jobs', count).returncode, 2)

    def test_workers_overlap_and_stay_within_limit(self):
        for number in range(5):
            self.module(f'test_trusscli_{number}.py', '')
        gate = threading.Barrier(2, timeout=10)
        lock = threading.Lock()
        active = 0
        peak = 0
        calls = []

        def process(command, stdout, stderr):
            nonlocal active, peak
            with lock:
                active += 1
                peak = max(peak, active)
                calls.append(command)
                index = len(calls)
            # The first four calls rendezvous in pairs; no elapsed-time verdict.
            if index <= 4:
                gate.wait()
            stdout.write('worker output\n')
            with lock:
                active -= 1
            return subprocess.CompletedProcess(command, 0)

        with mock.patch.object(runner.subprocess, 'run', side_effect=process), \
                contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(runner.run_tests(self.tests, self.logs, 2), 0)
        self.assertEqual(peak, 2)
        self.assertEqual(len(calls), 5)
        self.assertEqual({command[-2] for command in calls},
                         {p.name for p in self.tests.glob('test_trusscli_*.py')})

    def test_launch_failure_is_reported_and_fails(self):
        self.module('test_trusscli_a.py', '')
        with mock.patch.object(runner.subprocess, 'run', side_effect=OSError('launch evidence')), \
                contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(runner.run_tests(self.tests, self.logs, 2), 1)
        self.assertIn('launch evidence', output.getvalue())

    def test_build_workflow_runs_runner_and_its_regressions(self):
        import yaml
        workflow = yaml.load((ROOT / '.github/workflows/build.yml').read_text(encoding='utf-8'),
                             Loader=yaml.BaseLoader)
        steps = workflow['jobs']['trusscli-tests']['steps']
        cli = next(step for step in steps if step.get('name') == 'trusscli regression tests')
        self.assertEqual(cli['run'], 'python3 .github/scripts/run_trusscli_tests.py --jobs 2')
        self.assertNotIn('if', cli)
        job = workflow['jobs']['trusscli-tests']
        self.assertEqual(job['needs'], 'changes')
        self.assertEqual(job['runs-on'], 'ubuntu-latest')
        self.assertEqual(job['if'], "github.event_name != 'schedule' && needs.changes.outputs.docs_only != 'true'")
        self.assertIn('trusscli-tests', workflow['jobs']['ci-ok']['needs'])
        windows = workflow['jobs']['trusscli-tests-windows']
        self.assertEqual(windows['name'], 'trusscli-tests (windows)')
        self.assertEqual(windows['runs-on'], 'windows-latest')
        self.assertEqual(windows['if'], job['if'])
        windows_commands = [step.get('run') for step in windows['steps']]
        self.assertIn('python3 .github/scripts/tests/test_trusscli_process_environment.py -v', windows_commands)
        self.assertIn('python3 .github/scripts/tests/test_trusscli_emscripten_environment.py -v', windows_commands)
        self.assertIn('trusscli-tests-windows', workflow['jobs']['ci-ok']['needs'])
        self.assertFalse(any(s.get('name') == 'trusscli regression tests'
                             for s in workflow['jobs']['build']['steps']))
        self.assertTrue(any('tests/test_run_trusscli_tests.py' in step.get('run', '')
                            for job in workflow['jobs'].values() for step in job.get('steps', [])))


if __name__ == '__main__':
    unittest.main()
