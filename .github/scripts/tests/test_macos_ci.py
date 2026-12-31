"""Offline checks for the PR/merge-queue macOS split and aggregate gate."""
import ast
import itertools
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import shutil
import sys
import tempfile
import unittest

import yaml

from test_daily_workflow import should_run

ROOT = Path(__file__).resolve().parents[3]


def expression(value, event, macos_full="false", context=None):
    """Evaluate the workflow's small event-expression subset, failing closed."""
    if not isinstance(value, str) or not value.startswith('${{'):
        return value
    source = value.removeprefix('${{').removesuffix('}}').strip()
    decode = source.startswith('fromJSON(') and source.endswith(')')
    if decode:
        source = source[len('fromJSON('):-1]
    for key, item in (context or {}).items():
        source = source.replace(key, repr(item))
    source = source.replace('github.event_name', repr(event))
    source = source.replace('needs.changes.outputs.macos_full', repr(macos_full))
    # Do not rewrite JSON string contents containing &&/||.
    source = source.replace(' && ', ' and ').replace(' || ', ' or ')
    tree = ast.parse(source, mode='eval')
    allowed = (ast.Expression, ast.BoolOp, ast.And, ast.Or, ast.Compare,
               ast.Eq, ast.NotEq, ast.Constant, ast.Call, ast.Name, ast.Load)
    if any(not isinstance(node, allowed) for node in ast.walk(tree)):
        raise ValueError('unsupported event expression')
    for node in ast.walk(tree):
        if isinstance(node, ast.Name) and node.id != 'fromJSON':
            raise ValueError('unsupported expression name')
        if isinstance(node, ast.Call) and not isinstance(node.func, ast.Name):
            raise ValueError('unsupported expression call')
    result = eval(compile(tree, '<event expression>', 'eval'),
                  {'__builtins__': {}, 'fromJSON': json.loads})
    return json.loads(result) if decode else result


def matrix_rows(matrix, event, macos_full="false"):
    axes = {key: expression(value, event, macos_full) for key, value in matrix.items()
            if key not in ('include', 'exclude')}
    rows = [dict(zip(axes, values)) for values in itertools.product(*axes.values())]
    excluded = expression(matrix.get('exclude', []), event, macos_full)
    rows = [row for row in rows if not any(
        all(str(row.get(key)) == str(value) for key, value in entry.items()) for entry in excluded)]
    for entry in expression(matrix.get('include', []), event, macos_full):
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
                ('pull_request', 'merge_group', 'workflow_dispatch'), ('false', 'true')):
            with self.subTest(event=event, macos_full=full):
                reduced = event == 'pull_request' and full != 'true'
                rows = matrix_rows(self.jobs['build']['strategy']['matrix'], event, full)
                for preset in ('linux', 'windows', 'macos'):
                    self.assertEqual([str(r['shard']) for r in rows if r['preset'] == preset],
                                     ['1'] if preset == 'macos' and reduced else (['1', '2', '3'] if preset == 'macos' else ['1', '2', '3', '4', '5']))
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
            self.assertEqual(str(row['shard_count']), '3' if row['preset'] == 'macos' else '5')
            self.assertEqual(row['balance'], '' if row['preset'] == 'macos' else '--balance-core-tests')
        core = next(s for s in build['steps'] if s.get('name') == 'Build & run core tests')
        self.assertIn('--core-tests-only --shard ${{ matrix.shard }}/${{ matrix.shard_count }} ${{ matrix.balance }}', core['run'])
        self.assertEqual(core['if'], "github.event_name != 'schedule'")
        self.assertNotIn('continue-on-error', core)
        features = next(s for s in build['steps'] if 'AllFeaturesExample' in s.get('name', ''))
        self.assertEqual(features['if'], 'matrix.shard == 1')

    def test_reference_runs_for_docs_after_runner_selection(self):
        reference = self.jobs['reference-check']
        self.assertEqual(reference['if'], "github.event_name != 'schedule'")
        self.assertEqual(reference['needs'], 'changes')
        self.assertEqual(reference['runs-on'], '${{ fromJSON(needs.changes.outputs.macos_runner) }}')
        self.assertTrue(any(s.get('run') == 'node docs/scripts/check.js --strict'
                            for s in reference['steps']))
        self.assertFalse(any('reference' in str(s).lower() for s in self.jobs['build']['steps']))

    def test_runner_selection_and_every_macos_consumer(self):
        daily = yaml.load((ROOT / '.github/workflows/daily.yml').read_text(encoding='utf-8'),
                          Loader=yaml.BaseLoader)['jobs']
        labels = ['self-hosted', 'macOS', 'ARM64', 'trussc-air']
        for jobs, producer, consumers in (
                (self.jobs, 'changes', ('build', 'addon-tests', 'build-ios', 'reference-check')),
                (daily, 'check', ('sweep',))):
            selection = jobs[producer]['outputs']['macos_runner']
            for variable, event, fork in itertools.product(
                    ('', 'hosted', 'air'),
                    ('pull_request', 'merge_group', 'push', 'workflow_dispatch', 'schedule'),
                    (False, True)):
                context = {'vars.MACOS_RUNNER': variable,
                           'github.event.pull_request.head.repo.full_name': 'fork/repo' if fork else 'owner/repo',
                           'github.repository': 'owner/repo'}
                result = expression(selection, event, context=context)
                expected = labels if variable == 'air' and not (event == 'pull_request' and fork) else ['macos-latest']
                self.assertEqual(json.loads(result), expected)
                for consumer in consumers:
                    for platform in (('macos-latest', 'ubuntu-latest', 'windows-latest')
                                     if consumer in ('build', 'addon-tests', 'sweep') else ('macos-latest',)):
                        resolved = expression(jobs[consumer]['runs-on'], event, context={
                            'matrix.os': platform, f'needs.{producer}.outputs.macos_runner': result})
                        self.assertEqual(resolved, expected if platform == 'macos-latest' else platform)
            self.assertEqual(jobs[producer]['runs-on'], 'ubuntu-latest')
        # Keep the trust decision identical between the two workflows.
        self.assertEqual(self.jobs['changes']['outputs']['macos_runner'],
                         daily['check']['outputs']['macos_runner'])

    def test_air_skips_remote_caches_and_node_install(self):
        daily = yaml.load((ROOT / '.github/workflows/daily.yml').read_text(encoding='utf-8'),
                          Loader=yaml.BaseLoader)['jobs']
        for job in [self.jobs[key] for key in ('build', 'addon-tests', 'build-ios', 'reference-check')] + [daily['sweep']]:
            steps = job['steps']
            prepare = next(step for step in steps if step.get('uses') == './.github/actions/air-runner')
            self.assertLess(steps.index(prepare), next(i for i, step in enumerate(steps)
                            if step.get('uses', '').startswith(('actions/cache', 'hendrikmuhs/', 'actions/setup-node'))))
            for step in steps:
                if step.get('name') == 'Configure shared FetchContent':
                    self.assertIn("runner.environment != 'self-hosted'", step['if'])
            for environment, selected, event, cache in itertools.product(
                    ('self-hosted', 'github-hosted'), ('[]', '["tcxOsc"]'),
                    ('pull_request', 'merge_group'), ('success', 'skipped')):
                context = {'runner.environment': environment, 'runner.os': 'macOS',
                           'matrix.selected': selected, 'steps.compiler_cache.outcome': cache}
                eligible = selected != '[]' if job is self.jobs['addon-tests'] else True
                self.assertEqual(expression('${{ '+prepare['if']+' }}', event, context=context),
                                 environment == 'self-hosted' and eligible)
                for step in steps:
                    action = step.get('uses', '')
                    if action.startswith(('actions/cache', 'hendrikmuhs/', 'actions/setup-node')):
                        condition = step['if']
                        actual = expression('${{ '+condition+' }}', event, context=context)
                        if environment == 'self-hosted':
                            self.assertFalse(actual, step)
                        else:
                            original = condition.replace(" && runner.environment != 'self-hosted'", '')
                            expected = True if original == "runner.environment != 'self-hosted'" else expression('${{ '+original+' }}', event, context=context)
                            self.assertEqual(actual, expected, step)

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
            for event in ('pull_request', 'merge_group', 'workflow_dispatch', 'schedule'):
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
                                             event in ('workflow_dispatch', 'schedule') else expected)
                            self.assertEqual(values['docs_only'], 'true' if files == 'docs/README.md'
                                             and missing == '0' and event not in ('workflow_dispatch', 'schedule') else 'false')

    @unittest.skipIf(os.name == 'nt', 'executes the Linux aggregate shell step')
    def test_required_gate_for_both_events(self):
        gate = self.jobs['ci-ok']
        self.assertEqual(gate['if'], "always() && github.event_name != 'schedule'")
        self.assertEqual(set(gate['needs']), {'changes', 'build', 'trusscli-tests', 'trusscli-tests-windows', 'addon-tests', 'build-android',
                         'build-web', 'build-ios', 'reference-check', 'header-state-check', 'render-regression'})
        step = gate['steps'][0]
        results = {key: 'success' for key in step['env'] if key.startswith('R_')}
        with tempfile.TemporaryDirectory(dir=ROOT) as scratch:
            # Failure cases never contact GitHub; an empty job list must fail closed.
            gh = Path(scratch) / 'gh'
            gh.write_text('#!/bin/sh\nexit 0\n', encoding='utf-8')
            gh.chmod(0o755)
            for event, docs, full in itertools.product(('pull_request', 'merge_group', 'workflow_dispatch'),
                                                      ('true', 'false'), ('true', 'false')):
                baseline = dict(results)
                if event == 'workflow_dispatch':
                    baseline['R_RENDER'] = 'skipped'
                if docs == 'true':
                    baseline.update({key: 'skipped' for key in ('R_BUILD', 'R_CLI', 'R_CLI_WINDOWS', 'R_ANDROID', 'R_WEB', 'R_IOS', 'R_RENDER')})
                elif event == 'pull_request' and full != 'true':
                    baseline['R_IOS'] = 'skipped'
                cases = [(baseline, True)]
                for key in baseline:
                    for verdict in ('failure', 'cancelled', 'abandoned', 'skipped', ''):
                        changed = dict(baseline, **{key: verdict})
                        cases.append((changed, verdict == baseline[key]))
                    missing = dict(baseline)
                    del missing[key]
                    cases.append((missing, False))
                for values, passed in cases:
                    env = dict({key: value for key, value in os.environ.items() if key not in results},
                               **values, EVENT_NAME=event, DOCS_ONLY=docs, MACOS_FULL=full,
                               PATH=scratch + os.pathsep + os.environ['PATH'],
                               REPO='offline/test', RUN_ID='1', RUN_ATTEMPT='1')
                    # Match the job's default bash -e: missing variables expand
                    # to empty strings and must still fail the gate.
                    result = subprocess.run(['bash', '-e', '-c', step['run']], env=env,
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



class AirToolchainTests(unittest.TestCase):
    @unittest.skipIf(os.name == 'nt', 'requires POSIX executable mocks')
    def test_preinstalled_tools_local_cache_and_failures(self):
        tools = ('cmake', 'node', 'npm', 'python3', 'ccache', 'clang++',
                 'git', 'xcodebuild', 'xcrun')
        with tempfile.TemporaryDirectory(dir=ROOT) as scratch:
            root = Path(scratch)
            binaries = root / 'bin'
            binaries.mkdir()
            mock = ('#!/bin/sh\n'
                    'echo "$0 $*" >> "$CALLS"\n'
                    'case "$0" in *node) echo "${NODE_VERSION:-v26.1.0}";; '
                    '*xcodebuild) exit "${XCODE_STATUS:-0}";; '
                    '*xcrun) exit "${SDK_STATUS:-0}";; esac\n')
            for tool in tools:
                executable = binaries / tool
                if tool == 'python3':
                    executable.write_text(
                        '#!/bin/sh\n'
                        'if [ "$1" = --version ]; then echo "Python ${PYTHON_VERSION:-3.9.6}"; '
                        'elif [ "$1" = -c ]; then '
                        f'exec "{sys.executable}" -c '
                        "'import os,sys; sys.version_info=tuple(map(int, os.environ.get(\"PYTHON_VERSION\", \"3.9.6\").split(\".\"))); exec(sys.argv[1])' "
                        '"$2"; '
                        f'else exec "{sys.executable}" "$@"; fi\n', encoding='utf-8')
                    executable.chmod(0o755)
                else:
                    executable.write_text(mock, encoding='utf-8')
                    executable.chmod(0o755)
            for tool in ('mkdir', 'rm', 'ln'):
                (binaries / tool).symlink_to(shutil.which(tool))
            recipe = root / 'core/cmake/trussc_shaders.cmake'
            recipe.parent.mkdir(parents=True)
            recipe.write_text('fixture dependency declarations', encoding='utf-8')
            (root / 'core/CMakeLists.txt').write_text('fixture', encoding='utf-8')
            env = dict(os.environ, HOME=str(root / 'home'), PATH=str(binaries),
                       GITHUB_ENV=str(root / 'env'), GITHUB_WORKSPACE=str(root), CALLS=str(root / 'calls'))
            script = ROOT / '.github/scripts/setup_air_runner.sh'

            def run(**overrides):
                return subprocess.run([shutil.which('bash'), str(script)], env=dict(env, **overrides),
                                      capture_output=True, text=True, encoding='utf-8')

            workspace_shdc = root / 'core/tools/sokol-shdc'
            workspace_shdc.mkdir(parents=True)
            (workspace_shdc / 'checkout-leftover').write_text('stale', encoding='utf-8')
            success = run()
            self.assertEqual(success.returncode, 0, success.stdout + success.stderr)
            values = dict(line.split('=', 1) for line in (root / 'env').read_text(encoding='utf-8').splitlines())
            self.assertEqual(values['CCACHE_DIR'], str(root / 'home/Library/Caches/TrussC/ccache'))
            self.assertEqual(values['CCACHE_COMPILERCHECK'], 'content')
            for language in ('C', 'CXX', 'OBJC', 'OBJCXX'):
                self.assertEqual(values[f'CMAKE_{language}_COMPILER_LAUNCHER'], 'ccache')
            self.assertIn('--max-size=10G', (root / 'calls').read_text(encoding='utf-8'))
            self.assertIn('Python 3.9.6', success.stdout)
            self.assertNotIn('TRUSSC_SOKOL_SHDC_DIR', values)
            shdc_cache = root / 'home/Library/Caches/TrussC/sokol-shdc'
            self.assertTrue(shdc_cache.is_dir())
            self.assertTrue(workspace_shdc.is_symlink())
            self.assertEqual(workspace_shdc.resolve(), shdc_cache)
            self.assertFalse((workspace_shdc / 'checkout-leftover').exists())
            marker = shdc_cache / 'cached-compiler'
            marker.write_text('persistent', encoding='utf-8')
            # Repeated preflights replace links, files, and dangling links too.
            for leftover in ('link', 'file', 'dangling'):
                if leftover != 'link':
                    workspace_shdc.unlink()
                    if leftover == 'file':
                        workspace_shdc.write_text('stale', encoding='utf-8')
                    else:
                        workspace_shdc.symlink_to(root / 'missing')
                self.assertEqual(run().returncode, 0)
                self.assertEqual(workspace_shdc.resolve(), shdc_cache)
                self.assertEqual(marker.read_text(encoding='utf-8'), 'persistent')
            cache = Path(values['TRUSSC_FETCHCONTENT_DIR'])
            self.assertTrue(cache.is_relative_to(root / 'home/Library/Caches/TrussC/fetchcontent'))
            self.assertTrue(cache.is_dir())
            self.assertEqual(values['TRUSSC_FETCHCONTENT_UPDATES_DISCONNECTED'], 'OFF')
            self.assertEqual(run().returncode, 0)
            self.assertIn('TRUSSC_FETCHCONTENT_UPDATES_DISCONNECTED=ON',
                          (root / 'env').read_text(encoding='utf-8'))
            # A pin change gets a cold dependency tree, with updates enabled.
            recipe.write_text('changed dependency pin', encoding='utf-8')
            (root / 'env').write_text('', encoding='utf-8')
            self.assertEqual(run().returncode, 0)
            changed = dict(line.split('=', 1) for line in (root / 'env').read_text(encoding='utf-8').splitlines())
            self.assertNotEqual(changed['TRUSSC_FETCHCONTENT_DIR'], str(cache))
            self.assertEqual(changed['TRUSSC_FETCHCONTENT_UPDATES_DISCONNECTED'], 'OFF')
            for version in ('3.9.0', '3.10.0', '4.0.0'):
                self.assertEqual(run(PYTHON_VERSION=version).returncode, 0)
            for version in ('v24.0.0', 'v26.1.0', 'v30.0.0'):
                self.assertEqual(run(NODE_VERSION=version).returncode, 0)
            for override, message in (({'NODE_VERSION': 'v23.9.0'}, 'Node >= 24'),
                                      ({'NODE_VERSION': 'invalid'}, 'Node >= 24'),
                                      ({'PYTHON_VERSION': '3.8.0'}, 'Python >= 3.9'),
                                      ({'XCODE_STATUS': '1'}, 'DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer'),
                                      ({'SDK_STATUS': '1'}, 'missing Xcode SDK')):
                result = run(**override)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)
            for tool in tools:
                executable = binaries / tool
                saved = binaries / (tool + '.saved')
                executable.rename(saved)
                result = run()
                saved.rename(executable)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f"missing required tool '{tool}'", result.stderr)

    @unittest.skipIf(os.name == 'nt', 'Air requires POSIX symlinks')
    def test_persistent_shdc_uses_normal_verified_acquisition(self):
        with tempfile.TemporaryDirectory(dir=ROOT) as scratch:
            base = Path(scratch)
            workspace = base / 'workspace'
            cmake = workspace / 'core/cmake'
            cmake.mkdir(parents=True)
            recipe = (ROOT / 'core/cmake/trussc_shaders.cmake').read_text(encoding='utf-8')
            binary = b'#!/bin/sh\nexit 0\n'
            digest = hashlib.sha256(binary).hexdigest()
            source = base / 'download'
            # Supply every platform so this offline fixture also works on macOS.
            for platform in ('osx', 'osx_arm64', 'linux', 'linux_arm64', 'win32'):
                directory = source / platform
                directory.mkdir(parents=True)
                (directory / ('sokol-shdc.exe' if platform == 'win32' else 'sokol-shdc')).write_bytes(binary)
            recipe = re.sub(r'(set\(_TC_SOKOL_SHDC_SHA256_\w+ ")[0-9a-f]{64}',
                            lambda m: m[1] + digest, recipe)
            recipe = re.sub(r'set\(_TC_SOKOL_SHDC_BASE_URL "[^"]+"\)',
                            f'set(_TC_SOKOL_SHDC_BASE_URL "{source.as_uri()}")', recipe)
            (cmake / 'trussc_shaders.cmake').write_text(recipe, encoding='utf-8')
            shutil.copy2(ROOT / 'core/cmake/tc_acquire_shdc.cmake', cmake)
            (workspace / 'fixture.glsl').write_text('// fixture', encoding='utf-8')
            (workspace / 'CMakeLists.txt').write_text(
                'cmake_minimum_required(VERSION 3.20)\nproject(fixture NONE)\n'
                'include(core/cmake/trussc_shaders.cmake)\n'
                'trussc_compile_shaders(fixture "${CMAKE_CURRENT_SOURCE_DIR}")\n', encoding='utf-8')
            cache = base / 'persistent cache'
            cache.mkdir()
            link = workspace / 'core/tools/sokol-shdc'
            link.parent.mkdir()
            link.symlink_to(cache, target_is_directory=True)
            (workspace / '.gitignore').write_text('core/tools/\nfirst/\nsecond/\nthird/\n', encoding='utf-8')
            # A real checkout cleanup must remove only the link and build tree.
            for args in (('init',), ('add', '.')):
                subprocess.run(['git', '-C', str(workspace), *args], check=True,
                               capture_output=True)
            env = dict(os.environ)
            env.pop('TRUSSC_SOKOL_SHDC_DIR', None)

            def configure(name):
                result = subprocess.run(['cmake', '-S', str(workspace), '-B', str(workspace / name)],
                                        env=env, capture_output=True, text=True, encoding='utf-8')
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                return result.stdout

            self.assertIn('SHA-256 verified', configure('first'))
            compiler = next(p for p in cache.glob('sokol-shdc*')
                            if p.name in ('sokol-shdc', 'sokol-shdc.exe'))
            self.assertEqual(compiler.read_bytes(), binary)
            self.assertEqual(link.resolve(), cache)
            subprocess.run(['git', '-C', str(workspace), 'clean', '-ffdx'],
                           check=True, capture_output=True)
            self.assertFalse(link.is_symlink())
            self.assertFalse((workspace / 'first').exists())
            self.assertEqual(compiler.read_bytes(), binary)
            link.parent.mkdir(parents=True, exist_ok=True)
            link.symlink_to(cache, target_is_directory=True)
            # The source is unavailable, so success proves persistent reuse.
            shutil.rmtree(source)
            self.assertNotIn('Downloading', configure('second'))
            compiler.write_bytes(b'corrupt cache')
            result = subprocess.run(['cmake', '-S', str(workspace), '-B', str(workspace / 'third')],
                                    env=env, capture_output=True, text=True, encoding='utf-8')
            self.assertNotEqual(result.returncode, 0)
            self.assertIn('Failed to download sokol-shdc', result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
