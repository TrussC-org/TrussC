"""Offline --check-web integration checks, using fake CMake and em++."""
import json
import os
from pathlib import Path
import shlex
import shutil
import subprocess
import sys
import tempfile
import unittest

import test_trusscli_web_warnings as warnings


@unittest.skipUnless(warnings.CLI.is_file() and os.access(warnings.CLI, os.X_OK)
                     and os.name == 'posix' and shutil.which('git'),
                     'requires a built CLI (set TRUSSCLI), Git and POSIX fake tools')
class CheckWebTests(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory(prefix='check-web-')
        self.addCleanup(self.scratch.cleanup)
        self.base = Path(self.scratch.name).resolve()
        self.project = self.base / 'app with spaces'
        self.source = self.project / 'src'
        self.source.mkdir(parents=True)
        (self.source / 'main.cpp').write_text('int main() {}\n', encoding='utf-8')
        (self.source / 'helper.h').touch()
        (self.project / 'extra files').mkdir()
        (self.project / 'extra files/extra.cpp').touch()
        (self.project / 'addons.make').write_text('', encoding='utf-8')
        (self.project / 'CMakeLists.txt').write_text('# fake configure\n', encoding='utf-8')
        toolchain = self.base / 'sdk/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        toolchain.parent.mkdir(parents=True)
        toolchain.touch()
        (self.project / 'CMakePresets.json').write_text(json.dumps({
            'version': 3, 'configurePresets': [{
                'name': 'web', 'generator': 'Unix Makefiles',
                'binaryDir': '${sourceDir}/build-web', 'toolchainFile': str(toolchain)}],
            'buildPresets': [{'name': 'web', 'configurePreset': 'web'}]}), encoding='utf-8')
        self.fake_bin = self.base / 'fake bin'
        self.fake_bin.mkdir()
        (self.fake_bin / 'git').symlink_to(shutil.which('git'))
        compiler = self.fake_bin / 'em++'
        compiler.write_text(f'#!{sys.executable}\n' + '''import json, os, pathlib, sys
project = pathlib.Path(os.environ['TEST_PROJECT'])
with (project / 'compiler-calls').open('a', encoding='utf-8') as log:
    log.write(json.dumps({'argv': sys.argv[1:], 'cwd': os.getcwd()}) + '\\n')
sys.stderr.buffer.write((project / 'transcript').read_bytes())
sys.exit(int(os.environ.get('TEST_COMPILE_EXIT', '0')))
''', encoding='utf-8')
        compiler.chmod(0o755)
        cmake = self.fake_bin / 'cmake'
        cmake.write_text(f'#!{sys.executable}\n' + '''import json, os, pathlib, sys
project = pathlib.Path(os.environ['TEST_PROJECT'])
with (project / 'cmake-calls').open('a', encoding='utf-8') as log:
    log.write(json.dumps(sys.argv[1:]) + '\\n')
if '--build' in sys.argv:
    sys.stderr.write('unexpected build or link step\\n')
    sys.exit(91)
if '-P' in sys.argv:
    sys.exit(int(os.environ.get('TEST_HEADERS_EXIT', '0')))
code = int(os.environ.get('TEST_CONFIGURE_EXIT', '0'))
if code:
    sys.stderr.write('CMake Error: scripted configure error\\n')
    sys.exit(code)
build = project / 'build-web'
build.mkdir(exist_ok=True)
(build / '_tc_web_check_headers.cmake').write_text('# shader headers only\\n', encoding='utf-8')
(build / 'compile_commands.json').write_text(
    (project / 'commands.json').read_text(encoding='utf-8'), encoding='utf-8')
''', encoding='utf-8')
        cmake.chmod(0o755)
        self.expected_flags = ['-std=c++20', '-D__EMSCRIPTEN__', '-DSOKOL_WGPU',
                               '-DADDON_SETTING=1', '-DQUOTED="a b"',
                               '-I', str(self.project / 'include dir'),
                               '-isystem', str(self.base / 'addon include')]
        entries = []
        for name in ('src/main.cpp', 'extra files/extra.cpp', 'addons/local.cpp',
                     'build-web/generated.cpp', str(warnings.ROOT / 'core/src/library.cpp')):
            arguments = [str(compiler), *self.expected_flags, '-o', 'ignored.o',
                         '-c', name, '-MD', '-MFignored.d', '-MT', 'ignored.o',
                         '-MQignored.o', '-MJ', 'ignored.json',
                         '-Xclang', '-include-pch', '-Xclang', 'ignored.pch',
                         '-Xclang', '-include', '-Xclang', 'textual-pch.hxx']
            entry = {'directory': str(self.project), 'file': name}
            # CMake normally writes command; also accept the standard argv form.
            if name == 'extra files/extra.cpp':
                entry['arguments'] = arguments
            else:
                entry['command'] = shlex.join(arguments)
            entries.append(entry)
        self.database = self.project / 'commands.json'
        self.database.write_text(json.dumps(entries), encoding='utf-8')
        (self.project / 'transcript').write_text('', encoding='utf-8')
        self.cache = self.base / 'empty cache'
        self.env = dict(os.environ, PATH=str(self.fake_bin),
                        TRUSSC_CACHE_DIR=str(self.cache), TEST_PROJECT=str(self.project))
        self.env.pop('EMSDK', None)

    def cli(self, *options):
        return subprocess.run([str(warnings.CLI), 'build', '-p', str(self.project),
                               '--tc-root', str(warnings.ROOT), *options],
                              env=self.env, stdin=subprocess.DEVNULL,
                              capture_output=True, text=True, encoding='utf-8')

    def calls(self, file):
        path = self.project / file
        return [json.loads(line) for line in path.read_text(encoding='utf-8').splitlines()]

    def test_findings_use_existing_deduplicated_summary_and_web_flags(self):
        (self.project / 'transcript').write_text(
            warnings.compiler_transcript(self.source) * 2, encoding='utf-8')
        result = self.cli('--check-web')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout.count('Web API warnings (9):'), 1, result.stdout)
        self.assertIn('src/helper.h:3:27: desktopFunction:', result.stdout)
        self.assertIn('warning: not available on Web', result.stdout)
        calls = self.calls('compiler-calls')
        self.assertEqual(len(calls), 2, calls)
        for call, source in zip(calls, ('src/main.cpp', 'extra files/extra.cpp')):
            self.assertEqual(call['cwd'], str(self.project))
            self.assertEqual(call['argv'], [*self.expected_flags, source,
                             '-Xclang', '-include', '-Xclang', 'textual-pch.hxx',
                             '-fsyntax-only', '-Wno-error=user-defined-warnings'])
        configure, headers = self.calls('cmake-calls')
        self.assertEqual(configure[:2], ['--preset', 'web'])
        self.assertIn('-DCMAKE_EXPORT_COMPILE_COMMANDS=ON', configure)
        self.assertEqual(headers, ['-P', str(self.project / 'build-web/_tc_web_check_headers.cmake')])
        self.assertFalse(self.cache.exists(), 'must reuse the saved SDK without acquisition')
        self.assertFalse((self.project / 'build-linux').exists())
        self.assertFalse((self.project / 'bin').exists())

    def test_no_findings_and_each_run_refreshes_source_list(self):
        for attempt in range(2):
            result = self.cli('--check-web')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(result.stdout.count('No Web-unavailable API is used.'), 1)
            self.assertNotIn('Web API warnings', result.stdout)
            self.assertEqual(len(self.calls('cmake-calls')), (attempt + 1) * 2)

    def test_crlf_diagnostics_normalize_stdout_and_preserve_raw_log(self):
        transcript = (warnings.compiler_transcript(self.source) +
                      'last diagnostic without newline').replace('\n', '\r\n').encode('utf-8')
        (self.project / 'transcript').write_bytes(transcript)
        # Capture bytes: text=True would hide the doubled-CR regression.
        for options in ([], ['--verbose']):
            with self.subTest(options=options):
                result = subprocess.run(
                    [str(warnings.CLI), 'build', '-p', str(self.project),
                     '--tc-root', str(warnings.ROOT), '--check-web', *options],
                    env=self.env, stdin=subprocess.DEVNULL, capture_output=True)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertNotIn(b'\r\r\n', result.stdout)
                # On Linux the old direct write still has CRLF, so this also
                # proves that the shared filter handles the compiler output.
                if os.name == 'posix':
                    self.assertNotIn(b'\r', result.stdout)
                self.assertIn(b'warning: not available on Web', result.stdout)
                self.assertIn(b'Web API warnings (9):', result.stdout)
                self.assertEqual(result.stdout.count(b'last diagnostic without newline'), 2)
                self.assertEqual((self.project / 'build-web/build.log').read_bytes(),
                                 transcript * 2)

    def test_compile_error_preserves_exit_code_and_shows_errors_and_findings(self):
        self.env['TEST_COMPILE_EXIT'] = '7'
        (self.project / 'transcript').write_text(warnings.compiler_transcript(self.source) +
            str(self.source / 'main.cpp') + ':20:1: error: scripted compile error\n', encoding='utf-8')
        result = self.cli('--check-web')
        self.assertEqual(result.returncode, 7, result.stdout + result.stderr)
        self.assertIn('error: scripted compile error', result.stdout + result.stderr)
        self.assertIn('Web API warnings (9):', result.stdout)
        self.assertNotIn('No Web-unavailable API', result.stdout)
        self.assertEqual(len(self.calls('compiler-calls')), 1)

    def test_target_conflicts_in_either_order(self):
        for target in ('--web', '--android', '--ios'):
            for options in (('--check-web', target), (target, '--check-web')):
                with self.subTest(options=options):
                    result = self.cli(*options)
                    self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                    self.assertIn('--check-web cannot be combined with', result.stderr)
        self.assertFalse((self.project / 'cmake-calls').exists())
        self.assertFalse(self.cache.exists())

    def test_configure_error_does_not_run_compiler(self):
        self.env['TEST_CONFIGURE_EXIT'] = '8'
        result = self.cli('--check-web')
        self.assertEqual(result.returncode, 8, result.stdout + result.stderr)
        self.assertIn('scripted configure error', result.stdout + result.stderr)
        self.assertFalse((self.project / 'compiler-calls').exists())

    def test_header_generation_error_does_not_run_compiler(self):
        self.env['TEST_HEADERS_EXIT'] = '9'
        result = self.cli('--check-web')
        self.assertEqual(result.returncode, 9, result.stdout + result.stderr)
        self.assertFalse((self.project / 'compiler-calls').exists())

    def test_dry_run_and_missing_database_do_not_claim_zero_findings(self):
        result = self.cli('--check-web', '--dry-run')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('-fsyntax-only', result.stdout)
        self.assertNotIn('--build', result.stdout)
        self.assertNotIn('No Web-unavailable API', result.stdout)
        self.assertFalse((self.project / 'cmake-calls').exists())
        self.database.write_text('[]', encoding='utf-8')
        result = self.cli('--check-web')
        self.assertNotEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('no app sources found', result.stderr)


if __name__ == '__main__':
    unittest.main()
