"""Compile-only Web availability diagnostics. Run through tcbuild.sh.

No link, SDK installation, browser or dependency download is needed.
"""
import os
import json
from pathlib import Path
import re
import shutil
import subprocess
import unittest
import tempfile
import sys

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = Path(__file__).with_name('fixtures') / 'web_warnings'


def emxx():
    selected = os.environ.get('EMXX') or shutil.which('em++')
    if selected:
        return str(selected)
    sdk = os.environ.get('EMSDK')
    if sdk:
        candidate = Path(sdk) / 'upstream/emscripten' / ('em++.bat' if os.name == 'nt' else 'em++')
        if candidate.is_file():
            return str(candidate)
    return None


class WebApiWarningsTests(unittest.TestCase):
    def compile(self, compiler, *flags):
        result = subprocess.run([compiler, '-std=c++20', '-fsyntax-only',
                                 '-I', str(ROOT / 'core/include'),
                                 *flags, str(FIXTURE / 'main.cpp')],
                                capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stderr

    def test_structured_collection_streaming_and_source_ownership(self):
        compiler = os.environ.get('CXX') or shutil.which('c++')
        if not compiler:
            self.skipTest('native C++ compiler unavailable')
        if Path(compiler).name.lower() in ('cl', 'cl.exe', 'clang-cl', 'clang-cl.exe'):
            self.skipTest('this fixture uses the GCC/Clang driver flags')
        with tempfile.TemporaryDirectory(prefix='web-collector-') as temp:
            binary = Path(temp) / ('collector.exe' if os.name == 'nt' else 'collector')
            subprocess.run([compiler, '-std=c++17', '-Wall', '-Wextra', '-Werror',
                '-I', str(ROOT / 'tools/trusscli/src'), str(FIXTURE / 'collector.cpp'),
                '-o', str(binary)], check=True, capture_output=True)
            result = subprocess.run([str(binary), temp], capture_output=True,
                                    text=True, encoding='utf-8')
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual(result.stdout, 'collector PASS\n')

    @unittest.skipUnless(emxx(), 'Emscripten unavailable (set EMSDK or EMXX)')
    def test_web_call_sites_and_backend(self):
        for backend, expected in [('SOKOL_WGPU', 'backendFunction'), ('SOKOL_GLES3', 'gpuFunction')]:
            with self.subTest(backend=backend):
                output = self.compile(emxx(), '-D' + backend, '-Wpedantic', '-Werror', '-Wno-error=user-defined-warnings', '-fno-color-diagnostics')
                warnings = re.findall(r'^(.+?):\d+:\d+: warning: (.*)$', output, re.M)
                self.assertEqual(len(warnings), 9, output)
                self.assertEqual(sum(Path(file).name == 'helper.h' for file, _ in warnings), 1)
                self.assertTrue(all(Path(file).name in ('main.cpp', 'helper.h') for file, _ in warnings))
                self.assertIn('not available on Web (works on: macos, windows, linux)', output)
                self.assertIn('not available on Web (works on: linux) use WebSocket', output)
                apis = re.findall(r"from 'diagnose_if' attribute on '([^']+)'", output)
                self.assertCountEqual(apis, ['desktopFunction', 'desktopFunction', 'wholeToken',
                                            'hintedFunction', 'NativeType', 'member', 'baseCall',
                                            expected, 'addonFunction'])
                if backend == 'SOKOL_WGPU':
                    self.assertIn('not available with the WebGPU backend (works with: webgl2, opengl) use asynchronous readback', output)
                # Exactly the same calls inside core/addon implementation TUs stay quiet.
                self.assertEqual(self.compile(emxx(), '-D' + backend, '-Wno-user-defined-warnings'), '')

    def test_native_and_non_clang_diagnostics_unchanged(self):
        compilers = [shutil.which('g++'), shutil.which('clang++')]
        if os.environ.get('EMSDK'):
            compilers.append(str(Path(os.environ['EMSDK']) / 'upstream/bin/clang++'))
        tested = False
        for compiler in dict.fromkeys(compilers):
            if compiler and Path(compiler).is_file():
                with self.subTest(compiler=compiler):
                    self.assertEqual(self.compile(compiler, '-Wall', '-Wextra', '-Werror'), '')
                    if Path(compiler).name.startswith('g++'):
                        self.assertEqual(self.compile(compiler, '-D__EMSCRIPTEN__', '-Wall', '-Wextra', '-Werror'), '')
                    tested = True
        if not tested:
            self.skipTest('native C++ compiler unavailable')

    @unittest.skipUnless(emxx(), 'Emscripten unavailable (set EMSDK or EMXX)')
    def test_real_headers_restore_app_diagnostics(self):
        generated = Path(os.environ.get('TC_GENERATED_INCLUDE',
            ROOT / 'docs/scripts/build-regenerate/generated/include'))
        if not os.environ.get('TC_GENERATED_INCLUDE') and not generated.is_dir():
            candidates = sorted((ROOT / 'core/build-core').glob('web-*/MinSizeRel/generated/include'))
            if candidates:
                generated = candidates[0]
        if not (generated / 'tc/gpu/shaders/fboStencil.glsl.h').is_file():
            self.skipTest('generate core shader headers first (or set TC_GENERATED_INCLUDE)')
        suffix = Path('ports/emdawnwebgpu/emdawnwebgpu_pkg/webgpu/include')
        caches = [Path(emxx()).resolve().parent / 'cache']
        if os.environ.get('EM_CACHE'):
            caches.insert(0, Path(os.environ['EM_CACHE']))
        if os.environ.get('EMSDK'):
            caches.append(Path(os.environ['EMSDK']) / 'upstream/emscripten/cache')
        webgpu = next((cache / suffix for cache in caches
                       if (cache / suffix / 'webgpu/webgpu.h').is_file()), None)
        if webgpu is None:
            self.skipTest('cached emdawn WebGPU headers unavailable; no downloads')
        result = subprocess.run([emxx(), '-std=c++20', '-fsyntax-only', '-DSOKOL_WGPU',
            '-I', str(webgpu), '-I', str(ROOT / 'core/include'), '-I', str(generated),
            '-I', str(ROOT / 'addons/tcxOsc/src'),
            '-fno-color-diagnostics', str(FIXTURE / 'real_header.cpp')],
            capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, 0, result.stderr)
        warnings = re.findall(r'^(.+?):\d+:\d+: warning: (.*)$', result.stderr, re.M)
        self.assertEqual(len(warnings), 2, result.stderr)
        self.assertTrue(all(Path(file).name == 'real_header.cpp' for file, _ in warnings))
        self.assertIn("attribute on 'getSystemVolume'", result.stderr)
        self.assertIn("attribute on 'readPixels'", result.stderr)


@unittest.skipUnless(os.environ.get('TRUSSCLI') and emxx() and os.name == 'posix',
                     'set TRUSSCLI and EMSDK for the offline CLI build fixture')
class WebBuildSummaryTests(unittest.TestCase):
    def test_web_summary_keeps_compiler_lines_and_native_has_no_summary(self):
        with tempfile.TemporaryDirectory(prefix='web-summary-') as temp:
            project = Path(temp)
            source = project / 'src'
            source.mkdir()
            for file in FIXTURE.iterdir():
                shutil.copyfile(file, source / file.name)
            compiled = subprocess.run([emxx(), '-std=c++20', '-fsyntax-only', '-DSOKOL_WGPU',
                '-fno-color-diagnostics', '-I', str(ROOT / 'core/include'), str(source / 'main.cpp')],
                capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(compiled.returncode, 0, compiled.stderr)
            transcript = project / 'compiler.txt'
            transcript.write_text(compiled.stderr * 2, encoding='utf-8')
            (project / 'CMakeLists.txt').write_text('# offline fixture\n', encoding='utf-8')
            (project / 'addons.make').write_text('', encoding='utf-8')
            native = 'macos' if sys.platform == 'darwin' else 'linux'
            (project / 'CMakePresets.json').write_text(json.dumps({
                'version': 3, 'configurePresets': [
                    {'name': preset, 'generator': 'Unix Makefiles', 'binaryDir': '${sourceDir}/build-' + preset}
                    for preset in ('web', native)],
                'buildPresets': [{'name': preset, 'configurePreset': preset} for preset in ('web', native)]
            }), encoding='utf-8')
            fake_bin = project / 'fake-bin'
            fake_bin.mkdir()
            cmake = fake_bin / 'cmake'
            cmake.write_text(f'#!{sys.executable}\nimport sys\n' +
                'if "--build" in sys.argv:\n' +
                ' sys.stderr.write(open(' + repr(str(transcript)) + ', encoding="utf-8").read())\n', encoding='utf-8')
            cmake.chmod(0o755)
            env = dict(os.environ, PATH=str(fake_bin) + os.pathsep + os.environ['PATH'])
            command = [os.environ['TRUSSCLI'], 'build', '-p', str(project), '--tc-root', str(ROOT)]
            for target in ('web', native):
                result = subprocess.run(command + (['--web'] if target == 'web' else []),
                                        env=env, capture_output=True, text=True, encoding='utf-8')
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                output = result.stdout + result.stderr
                self.assertIn('warning: not available on Web', output)
                if target == 'web':
                    self.assertEqual(output.count('Web API warnings (9):'), 1, output)
                    summary = result.stdout.split('Web API warnings (9):', 1)[1]
                    self.assertEqual(len(summary.strip().splitlines()), 9)
                    self.assertIn('src/helper.h:3:27: desktopFunction:', summary)
                else:
                    self.assertNotIn('Web API warnings', output)
            transcript.write_text('', encoding='utf-8')
            result = subprocess.run(command + ['--web'], env=env,
                                    capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotIn('Web API warnings', result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
