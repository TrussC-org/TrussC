"""Offline checks for prerequisite failure verdicts in the windowTick runner."""

from contextlib import redirect_stdout
import importlib.util
import io
import json
from pathlib import Path
import tempfile
import unittest
import sys
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

spec = importlib.util.spec_from_file_location(
    'windowtick_runner', Path(__file__).resolve().parents[1] / 'run_windowtick_harnesses.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class PrerequisiteVerdicts(unittest.TestCase):
    def test_prerequisites_leave_existing_app_metadata_untouched(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            work = root / 'runner'
            metadata = root / 'core/tests/allCoreTests/build-linux'
            metadata.mkdir(parents=True)
            old = metadata / 'compile_commands.json'
            old.write_text('stale app metadata', encoding='utf-8')
            with patch.object(runner, 'ROOT', root), patch.object(runner, 'WORK', work), \
                    patch.object(runner, 'preflight_shdc'), \
                    patch.object(runner, 'run', return_value=(0, '')):
                self.assertEqual(runner.prerequisites({}), (work / 'build/windowTick', None))
            self.assertEqual(old.read_text(encoding='utf-8'), 'stale app metadata')
            self.assertEqual(list(metadata.iterdir()), [old])

    def test_configure_build_and_timeout_fail(self):
        for stage, diagnostic in [('configure', 'configuration error'),
                                  ('build', 'compiler error'),
                                  ('build', 'TIMEOUT after 900s')]:
            with self.subTest(stage=stage, diagnostic=diagnostic), \
                    tempfile.TemporaryDirectory() as temporary:
                work = Path(temporary)
                report = work / 'results.json'

                def run(command, env, timeout=900):
                    self.assertEqual(env['TC_CORE_TEST_BUILD'], str(work / 'build'))
                    self.assertEqual(env['TC_CORE_TEST_LINK_TARGET'], 'windowTick')
                    failing = command[:2] == ['cmake', '--build'] if stage == 'build' else command[0] == 'cmake'
                    if failing:
                        return 1, '\n'.join(['old chatter'] * 12 + [diagnostic])
                    return 0, ''

                output = io.StringIO()
                with patch.object(runner, 'WORK', work), \
                        patch.object(runner, 'run', side_effect=run), \
                        patch('sys.argv', ['runner', '--json', str(report)]), \
                        redirect_stdout(output):
                    self.assertEqual(runner.main(), 1)
                rows = {row['name']: row for row in json.loads(report.read_text(encoding='utf-8'))}
                for name in runner.LINKED - {'late-window-test.py'}:
                    self.assertEqual(rows[name]['status'], 'FAIL')
                for name in ['windowTick-default', 'windowTick--display',
                             'windowTick--resize-first-frame']:
                    self.assertEqual(rows[name]['status'], 'FAIL')
                self.assertEqual(rows['late-window-test.py']['status'], 'SKIP')
                self.assertEqual(rows['creation-settings-test.py']['status'], 'PASS')
                self.assertIn(diagnostic, output.getvalue())
                self.assertEqual(output.getvalue().count('old chatter'), 9)
                self.assertIn(diagnostic, (work / 'prerequisites.log').read_text(encoding='utf-8'))


if __name__ == '__main__':
    unittest.main()
