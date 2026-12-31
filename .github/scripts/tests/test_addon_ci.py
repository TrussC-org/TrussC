"""Offline affected-addon selection, runner filtering and required-gate checks."""
import importlib.util
from contextlib import redirect_stdout
import io
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import yaml

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / '.github/scripts'))
import select_addon_tests as selector

spec = importlib.util.spec_from_file_location('addon_build_all', ROOT / 'examples/build_all.py')
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)


class AddonSelectionTests(unittest.TestCase):
    @unittest.skipIf(sys.platform == 'win32', 'requires build-directory symlink fixtures')
    def test_example_cleanup_is_opt_in_and_happens_before_next_project(self):
        for flags, cleaned in (([], ()), (['--clean-after-build'], ('build-linux',)),
                               (['--clean-after-build', '--web'], ('build-linux', 'build-web')),
                               (['--clean-after-build', '--web-only'], ('build-web',))):
            for failure in (None, 'native-build', 'web-conf'):
                with self.subTest(flags=flags, failure=failure), tempfile.TemporaryDirectory(dir=ROOT) as temp:
                    root = Path(temp)
                    projects = [root / 'examples' / name for name in ('first', 'second')]
                    for project in projects:
                        for name in ('build-linux', 'build-web', 'bin'):
                            (project / name / 'nested').mkdir(parents=True)
                            (project / name / 'nested/output').touch()
                        (project / 'src').mkdir()
                        (project / 'src/main.cpp').touch()
                        (project / 'bin' / project.name).touch()
                        for suffix in ('.html', '.js', '.wasm', '.data'):
                            (project / 'bin' / (project.name + suffix)).touch()
                    shared = root / 'core/build-core'
                    shared.mkdir(parents=True)
                    (shared / 'keep').touch()
                    for project in projects:
                        (project / 'build-linux/shared-link').symlink_to(shared, target_is_directory=True)
                    # Exercise the build-cache layout without deleting its link.
                    target = root / 'cached-build'
                    (projects[0] / 'build-linux').rename(target)
                    (projects[0] / 'build-linux').symlink_to(target, target_is_directory=True)

                    def build(project, *unused):
                        if Path(project) == projects[1]:
                            for name in ('build-linux', 'build-web'):
                                self.assertEqual(list((projects[0] / name).iterdir()) == [], name in cleaned)
                        return failure if Path(project) == projects[0] else None

                    with patch.object(runner, 'ROOT_DIR', str(root)), \
                            patch.object(sys, 'argv', ['build_all.py', '--verbose', *flags]), \
                            patch.object(runner, 'get_platform_info', return_value={'os': 'linux', 'build_dir': 'build-linux'}), \
                            patch.object(runner, 'find_project_generator', return_value='pg'), \
                            patch.object(runner, 'find_examples', return_value=[str(p) for p in projects]), \
                            patch.object(runner, 'discover_self_check_examples', return_value=[projects[0]]), \
                            patch.object(runner, 'build_example', side_effect=build) as builds, \
                            redirect_stdout(io.StringIO()), self.assertRaises(SystemExit) as raised:
                        runner.main()
                    self.assertEqual(raised.exception.code, int(failure is not None))
                    self.assertEqual(builds.call_count, 2)
                    self.assertTrue((projects[0] / 'build-linux').is_symlink())
                    for project in projects:
                        self.assertTrue((project / 'bin/nested/output').is_file())
                        self.assertTrue((project / 'src/main.cpp').is_file())
                        self.assertEqual((project / 'bin' / project.name).exists(),
                                         'build-linux' not in cleaned or project == projects[0])
                        for suffix in ('.html', '.js', '.wasm', '.data'):
                            self.assertEqual((project / 'bin' / (project.name + suffix)).exists(),
                                             'build-web' not in cleaned)
                    self.assertTrue((shared / 'keep').is_file())

    def test_native_cleanup_handles_each_daily_platform_and_preserves_data(self):
        for platform, suffix in (('linux', ''), ('macos', '.app'), ('windows', '.exe')):
            with self.subTest(platform=platform), tempfile.TemporaryDirectory(dir=ROOT) as temp:
                project = Path(temp) / 'example'
                (project / 'bin/data').mkdir(parents=True)
                (project / 'bin/data/source.txt').touch()
                output = project / 'bin' / ('example' + suffix)
                if platform == 'macos':
                    output.mkdir()
                    (output / 'bundle-file').touch()
                else:
                    output.touch()
                runner.clean_example_builds(str(project), {'os': platform, 'build_dir': 'build-' + platform},
                                            SimpleNamespace(web=False, web_only=False))
                self.assertFalse(output.exists())
                self.assertTrue((project / 'bin/data/source.txt').is_file())

    def test_example_discovery_accepts_both_prefix_styles(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as temp:
            root = Path(temp)
            addon = root / 'addons/tcxLua'
            for name in ('example-basic', 'exampleBasic', 'example', 'bindcheck', 'tests',
                         'notExample', 'nested/exampleHidden'):
                (addon / name / 'src').mkdir(parents=True)
            (addon / 'exampleNoSource').mkdir()
            (addon / 'exampleSourceFile').mkdir()
            (addon / 'exampleSourceFile/src').touch()
            self.assertEqual(runner.find_examples(str(root)),
                             [str(addon / name) for name in
                              ('example', 'example-basic', 'exampleBasic')])
            self.assertEqual(runner.find_examples(str(root), exclude_addons=['tcxLua']), [])

    def test_one_per_addon_includes_hyphenless_examples(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as temp:
            root = Path(temp)
            for name in ('tcxLua/exampleTypes', 'tcxLua/exampleBasic',
                         'tcxLua/bindcheck', 'tcxOther/example-basic'):
                (root / 'addons' / name / 'src').mkdir(parents=True)
            with patch.object(runner, 'ROOT_DIR', str(root)), \
                    patch.object(sys, 'argv', ['build_all.py', '--one-per-addon', '--verbose']), \
                    patch.object(runner, 'find_project_generator', return_value='pg'), \
                    patch.object(runner, 'build_example', return_value=None) as build, \
                    patch('builtins.print'), self.assertRaises(SystemExit) as raised:
                runner.main()
            self.assertEqual(raised.exception.code, 0)
            self.assertEqual([call.args[0] for call in build.call_args_list],
                             [str(root / 'addons' / name) for name in
                              ('tcxLua/exampleBasic', 'tcxOther/example-basic')])

    def test_path_selection(self):
        for paths, expected in [
            (['core/include/tc/network/tcUdpSocket.h'], sorted(selector.NETWORK_ADDONS)),
            (['addons/tcxOsc/src/tcxOsc.h'], ['tcxOsc']),
            (['docs/README.md', 'core/include/tc/types/tcColor.h'], []),
            (['addons/tcxOsc/README.md', 'addons/tcxOsc/src/new.h'], ['tcxOsc']),
            (['addons/deletedAddon/tests/src/main.cpp'], []),
            ([], []),
        ]:
            with self.subTest(paths=paths):
                self.assertEqual(selector.select_addons(paths), expected)
        available = sorted(p.name for p in (ROOT / 'addons').iterdir() if p.is_dir())
        for path in selector.RUNNERS:
            self.assertEqual(selector.select_addons([path]), available)

    def test_network_mapping_covers_every_direct_user(self):
        users = set()
        for addon in (ROOT / 'addons').iterdir():
            for source in (addon / 'src').glob('*'):
                if source.suffix in ('.h', '.cpp') and '"tc/network/' in source.read_text(encoding='utf-8'):
                    users.add(addon.name)
        self.assertEqual(users, selector.NETWORK_ADDONS)

    def test_events_and_diff_arguments(self):
        event = {'merge_group': {'base_sha': 'base', 'head_sha': 'head'},
                 'pull_request': {'base': {'sha': 'base'}, 'head': {'sha': 'head'}},
                 'before': 'base', 'after': 'head'}
        for name, comparison in [('merge_group', '..'), ('pull_request', '...'), ('push', '..')]:
            with self.subTest(event=name), patch.object(selector.subprocess, 'run') as exists, \
                    patch.object(selector.subprocess, 'check_output', return_value=b'addons/tcxOsc/old.h\0addons/tcxTls/new.h\0') as diff:
                exists.return_value.returncode = 0
                paths = selector.event_paths(event, name)
                self.assertEqual(selector.select_addons(paths), ['tcxOsc', 'tcxTls'])
                self.assertEqual(diff.call_args.args[0],
                                 ['git', 'diff', '--no-renames', '--name-only', '-z', f'base{comparison}head'])
        self.assertEqual(selector.event_paths({}, 'workflow_dispatch'), selector.RUNNERS)
        with patch.object(selector.subprocess, 'run') as exists:
            exists.return_value.returncode = 1
            self.assertEqual(selector.event_paths(event, 'merge_group'), selector.RUNNERS)
        with patch.object(selector.subprocess, 'check_output', side_effect=subprocess.CalledProcessError(1, 'git')):
            with patch.object(selector.subprocess, 'run') as exists:
                exists.return_value.returncode = 0
                with self.assertRaises(subprocess.CalledProcessError):
                    selector.event_paths(event, 'merge_group')

    def test_runner_selection_includes_daily_and_named_harnesses(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as temp:
            root = Path(temp)
            for name in ('tcxOne/tests', 'tcxOne/tests-extra', 'tcxTwo/tests'):
                (root / 'addons' / name / 'src').mkdir(parents=True)
            (root / 'addons/tcxOne/tests-extra/daily-only').touch()
            found = runner.find_addon_tests(str(root), include_daily=True, addons=['tcxOne'])
            self.assertEqual([Path(p).relative_to(root).as_posix() for p in found],
                             ['addons/tcxOne/tests', 'addons/tcxOne/tests-extra'])
            self.assertEqual(runner.find_addon_tests(str(root), addons=[]), [])
            self.assertEqual(len(runner.find_addon_tests(str(root), include_daily=True)), 3)

    def test_exclusion_keeps_v3_examples_and_tests(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as temp:
            root = Path(temp)
            for addon in ('tcxBox2d', 'tcxBox2d3'):
                for project in ('example-basic', 'tests'):
                    (root / 'addons' / addon / project / 'src').mkdir(parents=True)
            excluded = ['tcxBox2d']
            self.assertEqual(runner.find_examples(str(root), exclude_addons=excluded),
                             [str(root / 'addons/tcxBox2d3/example-basic')])
            self.assertEqual(runner.find_addon_tests(str(root), exclude_addons=excluded),
                             [str(root / 'addons/tcxBox2d3/tests')])
            self.assertEqual(len(runner.find_examples(str(root))), 2)
            self.assertEqual(len(runner.find_addon_tests(str(root))), 2)


class AddonWorkflowTests(unittest.TestCase):
    def setUp(self):
        self.workflow = yaml.load((ROOT / '.github/workflows/build.yml').read_text(encoding='utf-8'),
                                  Loader=yaml.BaseLoader)

    def test_always_triggered_and_required(self):
        for event in ('pull_request', 'merge_group'):
            trigger = self.workflow['on'][event] or {}
            self.assertNotIn('paths', trigger)
            self.assertNotIn('paths-ignore', trigger)
        job = self.workflow['jobs']['addon-tests']
        self.assertEqual(job['if'], "github.event_name != 'schedule'")
        self.assertIn("github.event_name == 'pull_request'", job['strategy']['matrix']['os'])
        self.assertIn('needs.changes.outputs.addons', job['strategy']['matrix']['selected'][0])
        steps = job['steps']
        self.assertEqual(steps[0]['if'], "matrix.selected == '[]'")
        for step in steps[1:]:
            self.assertIn("matrix.selected != '[]'", step['if'])
        gate = self.workflow['jobs']['ci-ok']
        self.assertIn('addon-tests', gate['needs'])
        self.assertEqual(gate['steps'][0]['env']['R_ADDONS'], '${{ needs.addon-tests.result }}')
        self.assertIn('check "addon-tests"     "$R_ADDONS"', gate['steps'][0]['run'])

    @unittest.skipIf(sys.platform == 'win32', 'runs Linux workflow steps through bash')
    def test_addon_results_cannot_be_skipped_or_failed(self):
        step = self.workflow['jobs']['ci-ok']['steps'][0]
        results = {key: 'success' for key in step['env'] if key.startswith('R_')}
        with tempfile.TemporaryDirectory() as scratch:
            # Failed jobs trigger the runner-shortage lookup; keep it offline
            # and require the gate to fail closed on an empty job list.
            gh = Path(scratch) / 'gh'
            gh.write_text('#!/bin/sh\nexit 0\n', encoding='utf-8')
            gh.chmod(0o755)
            for event in ('pull_request', 'merge_group'):
                for docs in ('true', 'false'):
                    for result in ('success', 'skipped', 'failure', 'cancelled'):
                        env = dict(os.environ, **dict(results, R_ADDONS=result),
                                   EVENT_NAME=event, DOCS_ONLY=docs,
                                   PATH=scratch + os.pathsep + os.environ['PATH'],
                                   REPO='offline/test', RUN_ID='1', RUN_ATTEMPT='1')
                        proc = subprocess.run(['bash', '-eu', '-c', step['run']], env=env,
                                              capture_output=True, text=True, encoding='utf-8')
                        with self.subTest(event=event, docs=docs, result=result):
                            self.assertEqual(proc.returncode == 0, result == 'success',
                                             proc.stdout + proc.stderr)

    def test_selector_and_existing_daily_entrypoint(self):
        changes = self.workflow['jobs']['changes']
        self.assertIn('addons', changes['outputs'])
        selection = next(s for s in changes['steps'] if s.get('id') == 'addons')
        self.assertIn('.github/scripts/select_addon_tests.py', selection['run'])
        self.assertIn('--event-file "$GITHUB_EVENT_PATH" --event-name "$EVENT_NAME"', selection['run'])
        self.assertEqual(changes['steps'][0]['with']['fetch-depth'], '0')
        checks = self.workflow['jobs']['header-state-check']['steps']
        self.assertTrue(any(s.get('run') == 'python3 .github/scripts/tests/test_addon_ci.py -v'
                            and s.get('if') == 'always()' for s in checks))
        job = self.workflow['jobs']['addon-tests']
        run = next(step['run'] for step in job['steps']
                   if step.get('name') == 'Build and run affected addon tests')
        for argument in ('examples/build_all.py', '--addon-tests-only', '--include-daily', '--addons'):
            self.assertIn(argument, run)
        self.assertIn("json.loads(os.environ['SELECTED_ADDONS'])", run)
        self.assertIn("'--exclude-addons', 'tcxBox2d'", run)
        daily = (ROOT / '.github/workflows/daily.yml').read_text(encoding='utf-8')
        self.assertIn('./examples/build_all.py --addon-tests-only --include-daily --verbose', daily)
        self.assertNotIn('--addons', daily)


if __name__ == '__main__':
    unittest.main()
