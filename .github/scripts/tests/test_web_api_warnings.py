"""Compile-only Web availability diagnostics. Run through tcbuild.sh.

No link, SDK installation, browser or dependency download is needed.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import unittest
import tempfile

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

    def test_pthread_annotation_without_sdk(self):
        compiler = shutil.which('clang++')
        if not compiler:
            self.skipTest('Clang unavailable')
        for defines, count in [([], 0), (['-D__EMSCRIPTEN__'], 2),
                               (['-D__EMSCRIPTEN__', '-D__EMSCRIPTEN_PTHREADS__'], 0)]:
            with self.subTest(defines=defines):
                result = subprocess.run([compiler, '-std=c++20', '-fsyntax-only',
                    '-I', str(ROOT / 'core/include'), '-Wpedantic', '-Werror',
                    '-Wno-error=user-defined-warnings', *defines, str(FIXTURE / 'pthreads.cpp')],
                    capture_output=True, text=True, encoding='utf-8')
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stderr.count('warning: not available on Web without pthreads '
                    '(works on: macos, windows, linux)'), count, result.stderr)
                if not count:
                    self.assertEqual(result.stderr, '')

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
        for backend in ('SOKOL_WGPU', 'SOKOL_GLES3'):
            for pthreads in (False, True):
                with self.subTest(backend=backend, pthreads=pthreads):
                    result = subprocess.run([emxx(), '-std=c++20', '-fsyntax-only', '-D' + backend,
                        '-I', str(webgpu), '-I', str(ROOT / 'core/include'), '-I', str(generated),
                        '-I', str(ROOT / 'addons/tcxOsc/src'),
                        *(['-pthread'] if pthreads else []),
                        '-Werror', '-Wno-error=user-defined-warnings',
                        '-fno-color-diagnostics', str(FIXTURE / 'real_header.cpp')],
                        capture_output=True, text=True, encoding='utf-8')
                    self.assertEqual(result.returncode, 0, result.stderr)
                    warnings = re.findall(r'^(.+?):\d+:\d+: warning: (.*)$', result.stderr, re.M)
                    self.assertTrue(all(Path(file).name == 'real_header.cpp' for file, _ in warnings))
                    expected = ['getSystemVolume', 'saveDialogAsync', 'saveDialogAsync']
                    if backend == 'SOKOL_WGPU':
                        expected += ['readPixels', 'copyTo', 'save']
                    if not pthreads:
                        expected += ['Thread', 'Thread', 'callAfterAsync', 'callEveryAsync', 'cancelAsyncTimer']
                        self.assertIn('not available on Web without pthreads', result.stderr)
                    apis = re.findall(r"from 'diagnose_if' attribute on '([^']+)'", result.stderr)
                    self.assertCountEqual(apis, expected, result.stderr)




if __name__ == '__main__':
    unittest.main()
