"""Offline CLI Web warning summary checks; set TRUSSCLI to a built CLI."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = Path(__file__).with_name('fixtures') / 'web_warnings'
EXE = '.exe' if sys.platform == 'win32' else ''
CLI = Path(os.environ.get('TRUSSCLI', ROOT / ('tools/trusscli/bin/trusscli' + EXE))).resolve()


def compiler_transcript(source):
    """Script Clang diagnostics; real spelling is checked by Web compile tests."""
    diagnostics = []
    for file, line, column, api in [
        ('helper.h', 3, 27, 'desktopFunction'),
        ('main.cpp', 3, 5, 'desktopFunction'),
        ('main.cpp', 4, 5, 'wholeToken'),
        ('main.cpp', 6, 5, 'hintedFunction'),
        ('main.cpp', 7, 5, 'NativeType'),
        ('main.cpp', 8, 12, 'member'),
        ('main.cpp', 9, 11, 'baseCall'),
        ('main.cpp', 10, 5, 'backendFunction'),
        ('main.cpp', 14, 5, 'addonFunction'),
    ]:
        diagnostics.append(
            f'{source / file}:{line}:{column}: warning: not available on Web '
            '(works on: macos, windows, linux) use WebSocket [-Wuser-defined-warnings]\n'
            f"{source / 'api.h'}:1:1: note: from 'diagnose_if' attribute on '{api}':\n")
    return ''.join(diagnostics)


@unittest.skipUnless(CLI.is_file() and os.access(CLI, os.X_OK) and os.name == 'posix'
                     and shutil.which('git'),
                     'requires a built CLI (set TRUSSCLI), Git and POSIX fake cmake')
class WebBuildSummaryTests(unittest.TestCase):
    def test_web_summary_keeps_compiler_lines_and_native_has_no_summary(self):
        with tempfile.TemporaryDirectory(prefix='web-summary-') as temp:
            project = Path(temp)
            source = project / 'src'
            source.mkdir()
            for file in FIXTURE.iterdir():
                shutil.copyfile(file, source / file.name)
            transcript = project / 'compiler.txt'
            transcript.write_text(compiler_transcript(source) * 2, encoding='utf-8')
            (project / 'CMakeLists.txt').write_text('# offline fixture\n', encoding='utf-8')
            (project / 'addons.make').write_text('', encoding='utf-8')
            # Fake CMake needs a matching toolchain fixture. Otherwise the CLI
            # tries to acquire an SDK before it can reach the scripted output.
            toolchain = project / 'Emscripten.cmake'
            toolchain.write_text('# offline toolchain for fake CMake\n', encoding='utf-8')
            native = 'macos' if sys.platform == 'darwin' else 'linux'
            configure_presets = [
                {'name': preset, 'generator': 'Unix Makefiles', 'binaryDir': '${sourceDir}/build-' + preset}
                for preset in ('web', native)]
            configure_presets[0]['toolchainFile'] = str(toolchain)
            (project / 'CMakePresets.json').write_text(json.dumps({
                'version': 3, 'configurePresets': configure_presets,
                'buildPresets': [{'name': preset, 'configurePreset': preset} for preset in ('web', native)]
            }), encoding='utf-8')
            fake_bin = project / 'fake-bin'
            fake_bin.mkdir()
            (fake_bin / 'git').symlink_to(shutil.which('git'))
            cmake = fake_bin / 'cmake'
            cmake.write_text(f'#!{sys.executable}\nimport sys\n' +
                'if "--build" in sys.argv:\n' +
                ' sys.stderr.write(open(' + repr(str(transcript)) + ', encoding="utf-8").read())\n' +
                ' sys.exit(int(open(' + repr(str(project / 'exit-code')) + ').read()))\n', encoding='utf-8')
            cmake.chmod(0o755)
            (project / 'exit-code').write_text('0', encoding='utf-8')
            # Hide installed SDKs on PATH/in EMSDK and isolate the shared cache,
            # so this test exercises the same offline fixture on every host.
            cache = project / 'cache'
            env = dict(os.environ, PATH=str(fake_bin), TRUSSC_CACHE_DIR=str(cache))
            env.pop('EMSDK', None)
            command = [str(CLI), 'build', '-p', str(project), '--tc-root', str(ROOT)]
            for target in ('web', native):
                result = subprocess.run(command + (['--web'] if target == 'web' else []),
                                        env=env, stdin=subprocess.DEVNULL,
                                        capture_output=True, text=True, encoding='utf-8')
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                output = result.stdout + result.stderr
                self.assertNotIn('Not in cache:', output)
                self.assertIn('warning: not available on Web', output)
                if target == 'web':
                    self.assertEqual(output.count('Web API warnings (9):'), 1, output)
                    summary = result.stdout.split('Web API warnings (9):', 1)[1]
                    self.assertEqual(len(summary.strip().splitlines()), 9)
                    self.assertIn('src/helper.h:3:27: desktopFunction:', summary)
                else:
                    self.assertNotIn('Web API warnings', output)
            # Warning option labels can be hidden without hiding the summary.
            transcript.write_text(compiler_transcript(source).replace(
                ' [-Wuser-defined-warnings]', ''), encoding='utf-8')
            result = subprocess.run(command + ['--web'], env=env, stdin=subprocess.DEVNULL,
                                    capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('Web API warnings (9):', result.stdout)
            # Malformed compiler output must never replace the child exit code.
            for diagnostic in (
                str(source / ('x' * 300)) + ':1:1',
                str(source / 'main.cpp') + ':999999999999999999999999:1',
            ):
                for code in (0, 7):
                    with self.subTest(diagnostic=diagnostic, code=code):
                        (project / 'exit-code').write_text(str(code), encoding='utf-8')
                        transcript.write_text('x' * 100000 + '\n' + diagnostic +
                            ': warning: not available on Web (works on: linux) [-Wuser-defined-warnings]\n',
                            encoding='utf-8')
                        result = subprocess.run(command + ['--web'], env=env,
                            stdin=subprocess.DEVNULL, capture_output=True, text=True, encoding='utf-8')
                        self.assertEqual(result.returncode, code, result.stdout + result.stderr)
                        self.assertNotIn('Web API warnings', result.stdout)
            (project / 'exit-code').write_text('0', encoding='utf-8')
            transcript.write_text('', encoding='utf-8')
            result = subprocess.run(command + ['--web'], env=env,
                                    stdin=subprocess.DEVNULL,
                                    capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotIn('Web API warnings', result.stdout + result.stderr)
            self.assertFalse(cache.exists(), 'summary fixture must not acquire an SDK')


if __name__ == '__main__':
    unittest.main()
