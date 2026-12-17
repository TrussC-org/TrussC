"""Offline coverage and runner integration checks for cost-balanced core builds."""
import contextlib
import importlib.util
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / '.github/scripts'))
from core_test_shards import assign_shards
spec = importlib.util.spec_from_file_location('build_all', ROOT / 'examples/build_all.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class CoreShardTests(unittest.TestCase):
    def test_large_builds_and_reserved_tooling_are_spread(self):
        costs = {'defaults': {'combined': 1, 'own': 10}, 'tests': {},
                 'shard_1_reserve': {'windows': 10}}
        groups = {'combined': ['a', 'b'], 'own': ['heavyA', 'heavyB']}
        assignments, loads = assign_shards(groups, 3, 'windows', costs)
        self.assertEqual(assignments[1]['own'], ['heavyA'])
        self.assertEqual(assignments[2]['own'], ['heavyB'])
        self.assertEqual(sorted(loads), [10, 11, 11])
        self.assertEqual((assignments, loads), assign_shards(
            {kind: list(reversed(paths)) for kind, paths in groups.items()}, 3, 'windows', costs))

    def test_real_runner_preserves_every_build_and_execution(self):
        projects = runner.find_core_tests(ROOT)
        all_projects = runner.find_core_tests(ROOT, True)
        units = runner.find_core_unit_tests(ROOT)
        compiled = {p for p in all_projects if runner.is_combined_core_test(p)}
        for preset in ('linux', 'windows'):
            seen_compiled, seen_run, seen_own, seen_units = [], [], [], []
            for shard in range(1, 7):
                def combined(tests, pg, platform, args):
                    seen_compiled.extend(args.core_test_select)
                    seen_run.extend(tests)
                    return 0

                def suite(tests, kind, *args, **kwargs):
                    (seen_units if kind == 'core unit' else seen_own).extend(tests)
                    if any(Path(p).name == 'hotReloadLifecycle' for p in tests):
                        self.assertEqual(Path(tests[-1]).name, 'hotReloadLifecycle')
                    return 0

                with patch.object(sys, 'argv', ['build_all.py', '--core-tests-only',
                            '--balance-core-tests', '--shard', f'{shard}/6']), \
                     patch.object(runner, 'get_platform_info', return_value={'os': preset}), \
                     patch.object(runner, 'find_project_generator', return_value='unused'), \
                     patch.object(runner, 'run_combined_core_tests', side_effect=combined), \
                     patch.object(runner, 'run_test_suite', side_effect=suite), \
                     contextlib.redirect_stdout(io.StringIO()), self.assertRaises(SystemExit) as exit:
                    runner.main()
                self.assertEqual(exit.exception.code, 0)
            self.assertCountEqual(seen_compiled, [Path(p).name for p in compiled])
            self.assertCountEqual(seen_run, [p for p in projects if runner.is_combined_core_test(p)])
            self.assertCountEqual(seen_own, [p for p in projects if not runner.is_combined_core_test(p)])
            self.assertCountEqual(seen_units, units)


if __name__ == '__main__':
    unittest.main()
