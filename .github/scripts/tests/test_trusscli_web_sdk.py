"""Web SDK acquisition boundaries, with offline CMake and user-toolchain fixtures."""
import json
import os
import platform
import unittest

import test_trusscli_new_output as output


class WebSdkTests(output.OutputFixture):
    def setUp(self):
        super().setUp()
        self.cache = self.base / 'empty-cache'
        self.env['TRUSSC_CACHE_DIR'] = str(self.cache)
        for key in ('EMSDK', 'EM_CONFIG', 'EMSDK_PYTHON', 'EM_NODE_JS', 'EM_LLVM_ROOT', 'EM_BINARYEN_ROOT'):
            self.env.pop(key, None)
        # Exclude any SDK inherited from the developer's shell.
        self.env['PATH'] = str(self.base / 'fake-bin') + os.pathsep + '/usr/bin:/bin'
        self.project = self.base / 'webApp'
        result = self.cli('new', self.project, '--web', '--ide', 'cmake')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_new_without_sdk_defers_web_configure(self):
        project = self.base / 'deferred'
        result = self.cli('new', project, '--web', '--ide', 'cmake')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('Emscripten SDK will be installed at the first trusscli build --web.\n', result.stdout)
        calls = project / 'cmake-calls'
        if calls.exists():
            self.assertNotIn('--preset web', calls.read_text(encoding='utf-8'))
        self.assertTrue((project / 'CMakePresets.json').is_file())
        self.assertFalse((project / 'build-web').exists())
        self.assertFalse(self.cache.exists())

    def files(self):
        return {p.relative_to(self.project): p.read_bytes()
                for p in self.project.rglob('*') if p.is_file()}

    def test_missing_sdk_dry_run_needs_no_runtime_and_writes_nothing(self):
        self.env['PATH'] = str(self.base / 'fake-bin')
        before = self.files()
        result = self.cli('build', '--web', '--dry-run', cwd=self.project)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('[dry-run] would install Emscripten ', result.stdout)
        self.assertIn('-DCMAKE_TOOLCHAIN_FILE=' + str(self.cache / 'emsdk'), result.stdout)
        self.assertIn('--build --preset web', result.stdout)
        self.assertEqual(self.files(), before)
        self.assertFalse(self.cache.exists())

    def test_new_and_update_web_metadata_do_not_acquire(self):
        result = self.cli('update', '--web', '--ide', 'cmake', cwd=self.project)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertNotIn('Not in cache:', result.stdout)
        self.assertFalse(self.cache.exists())
        data = json.loads((self.project / 'CMakePresets.json').read_text(encoding='utf-8'))
        web = next(p for p in data['configurePresets'] if p['name'] == 'web')
        self.assertTrue(web['toolchainFile'].startswith('$env{EMSDK}'))

    def test_missing_sdk_real_build_refuses_without_consent_before_cmake(self):
        before = self.files()
        result = self.cli('build', '--web', cwd=self.project)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn('download was not approved', result.stderr)
        self.assertEqual(self.files(), before)
        self.assertFalse(self.cache.exists())

    def test_bootstrap_writes_web_metadata_before_requesting_sdk(self):
        project = self.base / 'minimal'
        (project / 'src').mkdir(parents=True)
        result = self.cli('build', '--web', cwd=project)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn('download was not approved', result.stderr)
        data = json.loads((project / 'CMakePresets.json').read_text(encoding='utf-8'))
        self.assertIn('web', [p['name'] for p in data['configurePresets']])
        calls = project / 'cmake-calls'
        if calls.exists():
            self.assertNotIn('--preset web', calls.read_text(encoding='utf-8'))
        self.assertFalse(self.cache.exists())

    def test_user_emsdk_and_path_and_saved_toolchains_skip_acquisition(self):
        for method in ('EMSDK', 'PATH', 'saved'):
            with self.subTest(method=method):
                toolchain = self.base / method / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
                toolchain.parent.mkdir(parents=True)
                toolchain.touch()
                if method == 'EMSDK':
                    self.env['EMSDK'] = str(self.base / method)
                elif method == 'PATH':
                    emcc = toolchain.parents[3] / 'emcc'
                    emcc.write_text('#!/bin/sh\nexit 0\n', encoding='utf-8')
                    emcc.chmod(0o755)
                    (self.base / 'fake-bin/emcc').symlink_to(emcc)
                else:
                    presets = self.project / 'CMakePresets.json'
                    data = json.loads(presets.read_text(encoding='utf-8'))
                    next(p for p in data['configurePresets'] if p['name'] == 'web')['toolchainFile'] = str(toolchain)
                    presets.write_text(json.dumps(data), encoding='utf-8')
                result = self.cli('build', '--web', cwd=self.project)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertNotIn('Not in cache:', result.stdout)
                self.assertFalse(self.cache.exists())
                self.assertIn('-DCMAKE_TOOLCHAIN_FILE=' + str(toolchain),
                              (self.project / 'cmake-calls').read_text(encoding='utf-8'))
                self.env.pop('EMSDK', None)
                (self.base / 'fake-bin/emcc').unlink(missing_ok=True)

    def test_cached_sdk_configures_an_environment_fallback_preset_with_real_cmake(self):
        # Metadata may predate SDK installation. Exercise the actual CMake
        # precedence of the detected toolchain override and the preset's EMSDK
        # fallback. This runs no SDK programs or downloads.
        pin = (output.ROOT / 'tools/trusscli/src/EmscriptenPin.inc').read_text(encoding='utf-8')
        version = json.loads(pin.split('R"EMSDKPIN(', 1)[1].split(')EMSDKPIN"', 1)[0])['version']
        sdk = self.cache / 'emsdk' / version
        for relative in ('upstream/emscripten/emcc', 'upstream/emscripten/em++', 'upstream/emscripten/emcmake', 'node/bin/node', '.emscripten',
                         'upstream/bin/clang', 'upstream/bin/wasm-opt'):
            path = sdk / relative
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        host = 'linux-' + ('arm64' if platform.machine() == 'aarch64' else 'x86_64')
        (sdk / '.installed.json').write_text(json.dumps({'version': version, 'host': host}), encoding='utf-8')
        toolchain = sdk / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        toolchain.parent.mkdir(parents=True)
        toolchain.write_text('file(WRITE "${CMAKE_BINARY_DIR}/sdk-toolchain-loaded" "loaded")\n', encoding='utf-8')
        (self.project / 'CMakeLists.txt').write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(sdk_probe NONE)\n# TRUSSC_DIR\n', encoding='utf-8')
        self.env['PATH'] = '/usr/local/bin:/usr/bin:/bin'
        result = self.cli('build', '--web', cwd=self.project)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((self.project / 'build-web/sdk-toolchain-loaded').read_text(encoding='utf-8'), 'loaded')
        self.assertNotIn('EMSDK', self.env)


if __name__ == '__main__':
    unittest.main()
