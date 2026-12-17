"""Offline checks for the PR/merge-queue macOS split and aggregate gate."""
import ast
import itertools
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import unittest

import yaml

from test_daily_workflow import should_run

ROOT = Path(__file__).resolve().parents[3]


def expression(value, event, macos_full="false"):
    """Evaluate the workflow's small event-expression subset, failing closed."""
    if not isinstance(value, str) or not value.startswith('${{'):
        return value
    source = value.removeprefix('${{').removesuffix('}}').strip()
    decode = source.startswith('fromJSON(') and source.endswith(')')
    if decode:
        source = source[len('fromJSON('):-1]
    source = source.replace('github.event_name', repr(event))
    source = source.replace('needs.changes.outputs.macos_full', repr(macos_full))
    # Do not rewrite JSON string contents containing &&/||.
    source = source.replace(' && ', ' and ').replace(' || ', ' or ')
    tree = ast.parse(source, mode='eval')
    allowed = (ast.Expression, ast.BoolOp, ast.And, ast.Or, ast.Compare,
               ast.Eq, ast.NotEq, ast.Constant)
    if any(not isinstance(node, allowed) for node in ast.walk(tree)):
        raise ValueError('unsupported event expression')
    result = eval(compile(tree, '<event expression>', 'eval'), {'__builtins__': {}})
    return json.loads(result) if decode else result


def matrix_rows(matrix, event, macos_full="false"):
    axes = {key: expression(value, event, macos_full) for key, value in matrix.items()
            if key not in ('include', 'exclude')}
    rows = [dict(zip(axes, values)) for values in itertools.product(*axes.values())]
    excluded = expression(matrix.get('exclude', []), event, macos_full)
    rows = [row for row in rows if not any(
        all(str(row.get(key)) == str(value) for key, value in entry.items()) for entry in excluded)]
    for entry in matrix.get('include', []):
        entry = {key: expression(value, event, macos_full) for key, value in entry.items()}
        matches = [row for row in rows if all(row[key] == value for key, value in entry.items()
                                            if key in axes)]
        if matches:
            for row in matches:
                row.update(entry)
        else:
            rows.append(entry)
    return rows


class MacosWorkflowTests(unittest.TestCase):
    def setUp(self):
        self.jobs = yaml.load((ROOT / '.github/workflows/build.yml').read_text(encoding='utf-8'),
                              Loader=yaml.BaseLoader)['jobs']

    def test_event_runner_counts_and_shards(self):
        for event, full in itertools.product(
                ('pull_request', 'merge_group', 'push', 'workflow_dispatch'), ('false', 'true')):
            with self.subTest(event=event, macos_full=full):
                reduced = event == 'pull_request' and full != 'true'
                rows = matrix_rows(self.jobs['build']['strategy']['matrix'], event, full)
                for preset in ('linux', 'windows', 'macos'):
                    self.assertEqual([r['shard'] for r in rows if r['preset'] == preset],
                                     ['1'] if preset == 'macos' and reduced else (['1', '2', '3'] if preset == 'macos' else ['1', '2', '3', '4', '5', '6']))
                addons = matrix_rows(self.jobs['addon-tests']['strategy']['matrix'], event, full)
                self.assertEqual([r['os'] for r in addons], ['ubuntu-latest'] if reduced
                                 else ['ubuntu-latest', 'macos-latest'])
                for docs in ('true', 'false'):
                    condition = self.jobs['build-ios']['if'].replace(
                        'needs.changes.outputs.docs_only', repr(docs)).replace(
                        'needs.changes.outputs.macos_full', repr(full)).replace(
                        'github.event_name', repr(event))
                    self.assertEqual(should_run({'if': condition}, {}), docs != 'true' and not reduced)
        build = self.jobs['build']
        for row in rows:
            self.assertEqual(row['shard_count'], '3' if row['preset'] == 'macos' else '6')
            self.assertEqual(row['balance'], '' if row['preset'] == 'macos' else '--balance-core-tests')
        core = next(s for s in build['steps'] if s.get('name') == 'Build & run core tests')
        self.assertIn('--core-tests-only --shard ${{ matrix.shard }}/${{ matrix.shard_count }} ${{ matrix.balance }}', core['run'])
        self.assertNotIn('if', core)
        self.assertNotIn('continue-on-error', core)
        features = next(s for s in build['steps'] if 'AllFeaturesExample' in s.get('name', ''))
        self.assertEqual(features['if'], 'matrix.shard == 1')

    def test_reference_runs_independently(self):
        reference = self.jobs['reference-check']
        self.assertNotIn('if', reference)
        self.assertNotIn('needs', reference)
        self.assertEqual(reference['runs-on'], 'macos-latest')
        self.assertTrue(any(s.get('run') == 'node docs/scripts/check.js --strict'
                            for s in reference['steps']))
        self.assertFalse(any('reference' in str(s).lower() for s in self.jobs['build']['steps']))

    def test_change_detection(self):
        changes = self.jobs['changes']
        self.assertEqual(changes['outputs']['macos_full'], '${{ steps.detect.outputs.macos_full }}')
        detect = next(s['run'] for s in changes['steps'] if s.get('id') == 'detect')
        paths = {
            'core/platform/mac/window.cpp': 'true',
            'core/platform/ios/window.cpp': 'true',
            'addons/example/renderer.mm': 'true',
            'core/include/tc/app/backend/tc_app_macos.h': 'true',
            'core/include/tc/app/backend/tc_app.h': 'true',
            'core/cmake/tc_platform.cmake': 'true',
            'core/CMakeLists.txt': 'true',
            'tools/build_mac.command': 'true',
            'examples/build_all.py': 'true',
            '.github/workflows/build.yml': 'true',
            '.github/actions/mac-build/action.yml': 'true',
            'core/include/tc/types/tcColor.h': 'false',
            'docs/README.md': 'false',
            # Scan every path even after the docs-only detector finds code.
            'core/other.cpp\ncore/platform/mac/window.cpp': 'true',
            '': 'true',
        }
        with tempfile.TemporaryDirectory() as scratch:
            git = Path(scratch) / 'git'
            git.write_text('#!/bin/sh\nif [ "$1" = cat-file ]; then exit "${BASE_STATUS:-0}"; fi\nprintf "%s\\n" "$FILES"\n', encoding='utf-8')
            git.chmod(0o755)
            for event in ('pull_request', 'merge_group', 'push', 'workflow_dispatch'):
                script = detect.replace('${{ github.event_name }}', event)
                script = re.sub(r'\$\{\{[^}]+\}\}', 'fixture', script)
                for files, expected in paths.items():
                    for missing in ('0', '1'):
                        output = Path(scratch) / 'output'
                        output.write_text('', encoding='utf-8')
                        env = dict(os.environ, PATH=scratch + os.pathsep + os.environ['PATH'],
                                   GITHUB_OUTPUT=str(output), FILES=files, BASE_STATUS=missing)
                        subprocess.run(['bash', '-euo', 'pipefail', '-c', script], env=env,
                                       check=True, capture_output=True, text=True, encoding='utf-8')
                        values = dict(line.split('=', 1) for line in output.read_text(encoding='utf-8').splitlines())
                        with self.subTest(event=event, files=files, missing=missing):
                            self.assertEqual(values['macos_full'], 'true' if missing == '1' or
                                             event == 'workflow_dispatch' else expected)
                            self.assertEqual(values['docs_only'], 'true' if files == 'docs/README.md'
                                             and missing == '0' and event != 'workflow_dispatch' else 'false')

    @unittest.skipIf(os.name == 'nt', 'executes the Linux aggregate shell step')
    def test_required_gate_for_both_events(self):
        gate = self.jobs['ci-ok']
        self.assertEqual(gate['if'], 'always()')
        self.assertEqual(set(gate['needs']), {'changes', 'build', 'trusscli-tests', 'addon-tests', 'build-android',
                         'build-web', 'build-ios', 'reference-check', 'header-state-check', 'render-regression'})
        step = gate['steps'][0]
        results = {key: 'success' for key in step['env'] if key.startswith('R_')}
        with tempfile.TemporaryDirectory(dir=ROOT) as scratch:
            # Failure cases never contact GitHub; an empty job list must fail closed.
            gh = Path(scratch) / 'gh'
            gh.write_text('#!/bin/sh\nexit 0\n', encoding='utf-8')
            gh.chmod(0o755)
            for event, docs, full in itertools.product(('pull_request', 'merge_group'),
                                                      ('true', 'false'), ('true', 'false')):
                baseline = dict(results)
                if docs == 'true':
                    baseline.update({key: 'skipped' for key in ('R_BUILD', 'R_CLI', 'R_ANDROID', 'R_WEB', 'R_IOS', 'R_RENDER')})
                elif event == 'pull_request' and full != 'true':
                    baseline['R_IOS'] = 'skipped'
                cases = [(baseline, True)]
                for key in baseline:
                    for verdict in ('failure', 'cancelled', 'abandoned', 'skipped'):
                        changed = dict(baseline, **{key: verdict})
                        cases.append((changed, verdict == baseline[key]))
                for values, passed in cases:
                    env = dict(os.environ, **values, EVENT_NAME=event, DOCS_ONLY=docs, MACOS_FULL=full,
                               PATH=scratch + os.pathsep + os.environ['PATH'],
                               REPO='offline/test', RUN_ID='1', RUN_ATTEMPT='1')
                    result = subprocess.run(['bash', '-eu', '-c', step['run']], env=env,
                                            capture_output=True, text=True, encoding='utf-8')
                    with self.subTest(event=event, docs=docs, macos_full=full, values=values):
                        self.assertEqual(result.returncode == 0, passed, result.stdout + result.stderr)

    @unittest.skipIf(os.name == 'nt', 'executes the Linux aggregate shell step')
    def test_runner_shortage_exception_never_waives_linux_cli_failure(self):
        step = self.jobs['ci-ok']['steps'][0]
        results = {key: 'success' for key in step['env'] if key.startswith('R_')}
        with tempfile.TemporaryDirectory(dir=ROOT) as scratch:
            gh = Path(scratch) / 'gh'
            gh.write_text('#!/bin/sh\ncase "$*" in *annotations*) '
                          'echo "not acquired by Runner";; *) printf "%s\\n" "$JOBS";; esac\n',
                          encoding='utf-8')
            gh.chmod(0o755)
            for cli in ('success', 'failure', 'cancelled'):
                rows = '1\tcancelled\t1\tbuild (macos, shard 1/3)'
                if cli != 'success':
                    rows += f'\n2\t{cli}\t0\ttrusscli-tests (linux)'
                env = dict(os.environ, **dict(results, R_BUILD='cancelled', R_CLI=cli),
                           EVENT_NAME='merge_group', DOCS_ONLY='false', MACOS_FULL='true',
                           PATH=scratch + os.pathsep + os.environ['PATH'], JOBS=rows,
                           REPO='offline/test', RUN_ID='1', RUN_ATTEMPT='1')
                proc = subprocess.run(['bash', '-eu', '-c', step['run']], env=env,
                                      capture_output=True, text=True, encoding='utf-8')
                self.assertEqual(proc.returncode == 0, cli == 'success', proc.stdout + proc.stderr)

    def test_regression_is_in_ci(self):
        self.assertTrue(any(s.get('run') == 'python3 .github/scripts/tests/test_macos_ci.py -v'
                            and s.get('if') == 'always()'
                            for s in self.jobs['header-state-check']['steps']))


if __name__ == '__main__':
    unittest.main()
