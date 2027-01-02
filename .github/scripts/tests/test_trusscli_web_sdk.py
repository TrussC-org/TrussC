"""Web SDK acquisition boundaries, with offline CMake and user-toolchain fixtures."""
import json
import os
import platform
from pathlib import Path
import shutil
import subprocess
import sys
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

    def test_deleted_recorded_toolchain_prompts_then_reconfigures(self):
        stale = self.base / 'removed/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        build = self.project / 'build-web'
        build.mkdir()
        cache = build / 'CMakeCache.txt'
        cache.write_text('CMAKE_TOOLCHAIN_FILE:FILEPATH=' + str(stale) +
                         '\nCMAKE_CXX_COMPILER:FILEPATH=/removed/em++\n', encoding='utf-8')
        (build / 'stale-compiler-marker').touch()
        result = self.cli('build', '--web', cwd=self.project)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn('download was not approved', result.stderr)
        self.assertTrue((build / 'stale-compiler-marker').exists())
        # Supply the result of normal SDK detection without downloading bytes.
        sdk = self.base / 'replacement'
        toolchain = sdk / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        toolchain.parent.mkdir(parents=True)
        toolchain.write_text('file(WRITE "${CMAKE_BINARY_DIR}/selected-sdk" "replacement")\n', encoding='utf-8')
        self.env['EMSDK'] = str(sdk)
        fake = self.base / 'fake-bin/cmake'
        fake.unlink()
        fake.symlink_to(shutil.which('cmake'))
        (self.project / 'CMakeLists.txt').write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(probe NONE)\n# TRUSSC_DIR\n', encoding='utf-8')
        result = self.cli('build', '--web', cwd=self.project)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((build / 'selected-sdk').read_text(encoding='utf-8'), 'replacement')
        self.assertIn(str(toolchain), cache.read_text(encoding='utf-8'))
        self.assertNotIn('/removed/em++', cache.read_text(encoding='utf-8'))
        self.assertFalse((build / 'stale-compiler-marker').exists())

    def test_managed_sdk_python_overrides_stale_cache_and_path_alias(self):
        # Execute real FindPython3 and the real data-packaging custom command.
        # POSIX scripts model both shipped layouts without executing foreign code.
        cmake = shutil.which('cmake')
        make = shutil.which('make')
        for layout in ('python/bin/python3', 'python/python.exe', 'system-python'):
            for path_python in (False, True):
                if layout == 'system-python' and not path_python:
                    continue
                with self.subTest(layout=layout, path_python=path_python):
                    sdk = self.cache / 'emsdk' / ('sdk-' + str(path_python) + layout.replace('/', '-'))
                    toolchain = sdk / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
                    toolchain.parent.mkdir(parents=True)
                    toolchain.touch()
                    python = self.base / 'fake-bin/python3' if layout == 'system-python' else sdk / layout
                    python.parent.mkdir(parents=True, exist_ok=True)
                    record = sdk / 'python-calls'
                    python.unlink(missing_ok=True)
                    python.write_text('#!/bin/sh\nprintf "%s\\n" "$*" >> "' + str(record) +
                                      '"\nexec "' + sys.executable + '" "$@"\n', encoding='utf-8')
                    python.chmod(0o755)
                    trap = self.base / 'WindowsApps/python3.exe'
                    trap.parent.mkdir(exist_ok=True)
                    trap.write_text('#!/bin/sh\necho wrong-python >> "' + str(sdk / 'wrong-python') +
                                    '"\nexit 99\n', encoding='utf-8')
                    trap.chmod(0o755)
                    for alias in ('python3', 'python', 'py'):
                        other = self.base / 'fake-bin' / alias
                        if other == python:
                            continue
                        other.unlink(missing_ok=True)
                        if path_python:
                            other.symlink_to(trap)
                    if layout == 'system-python':
                        # Complete Linux SDK archives select system python3.
                        for relative in ('upstream/emscripten/emcc', 'upstream/emscripten/em++',
                                         'upstream/emscripten/emcmake', 'node/bin/node', '.emscripten',
                                         'upstream/bin/clang', 'upstream/bin/wasm-opt'):
                            path = sdk / relative
                            path.parent.mkdir(parents=True, exist_ok=True)
                            path.touch()
                        pin = (output.ROOT / 'tools/trusscli/src/EmscriptenPin.inc').read_text(encoding='utf-8')
                        version = json.loads(pin.split('R"EMSDKPIN(', 1)[1].split(')EMSDKPIN"', 1)[0])['version']
                        host = 'linux-' + ('arm64' if platform.machine() == 'aarch64' else 'x86_64')
                        (sdk / '.installed.json').write_text(json.dumps({'version': version, 'host': host}), encoding='utf-8')
                    # Use real CMake, a fixed make path, and no other PATH tools.
                    fake_cmake = self.base / 'fake-bin/cmake'
                    fake_cmake.unlink()
                    argv_record = sdk / 'cmake-args'
                    fake_cmake.write_text('#!/bin/sh\nprintf "%s\\n" "$@" >> "' + str(argv_record) +
                                          '"\nexec "' + cmake + '" "$@"\n', encoding='utf-8')
                    fake_cmake.chmod(0o755)
                    self.env.update(PATH=str(fake_cmake.parent))
                    self.env.pop('EMSDK_PYTHON', None)
                    other = self.base / 'currently-detected/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
                    other.parent.mkdir(parents=True, exist_ok=True)
                    other.touch()
                    self.env['EMSDK'] = str(toolchain.parents[5])
                    self.env['EMSDK_PYTHON'] = str(trap)
                    packager = sdk / 'upstream/emscripten/tools/file_packager.py'
                    packager.parent.mkdir()
                    packager.write_text('import pathlib, sys\npathlib.Path(sys.argv[1]).write_text("data")\nprint("// loader")\n', encoding='utf-8')
                    (self.project / 'data').mkdir(exist_ok=True)
                    (self.project / 'data/test.txt').write_text('fixture', encoding='utf-8')
                    (self.project / 'bin').mkdir(exist_ok=True)
                    (self.project / 'CMakeLists.txt').write_text(
                        'cmake_minimum_required(VERSION 3.20)\nproject(probe NONE)\n# TRUSSC_DIR\n'
                        'add_custom_target(probe ALL)\n'
                        # No compiler needed; only isolate the unrelated linker setup.
                        'function(target_link_options)\nendfunction()\n'
                        'include("' + str(output.ROOT / 'core/cmake/tc_web_data.cmake') + '")\n'
                        'set(EMSCRIPTEN_ROOT_PATH "' + str(packager.parent.parent) + '")\n'
                        'tc_web_data(probe "${CMAKE_SOURCE_DIR}/data")\n', encoding='utf-8')
                    presets = json.loads((self.project / 'CMakePresets.json').read_text(encoding='utf-8'))
                    web = next(p for p in presets['configurePresets'] if p['name'] == 'web')
                    web['generator'] = 'Unix Makefiles'
                    web['toolchainFile'] = str(toolchain)
                    web.setdefault('cacheVariables', {})['CMAKE_MAKE_PROGRAM'] = make
                    (self.project / 'CMakePresets.json').write_text(json.dumps(presets), encoding='utf-8')
                    shutil.rmtree(self.project / 'build-web', ignore_errors=True)
                    result = self.cli('build', '--web', '--verbose', cwd=self.project)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    cache = (self.project / 'build-web/CMakeCache.txt').read_text(encoding='utf-8')
                    self.assertIn('Python3_EXECUTABLE:UNINITIALIZED=' + str(python), cache)
                    self.assertIn(str(packager), record.read_text(encoding='utf-8'))
                    self.assertFalse((sdk / 'wrong-python').exists())
                    # Without an environment selection, the configured SDK
                    # still wins over a different saved preset.
                    self.env.pop('EMSDK')
                    web['toolchainFile'] = str(other)
                    (self.project / 'CMakePresets.json').write_text(json.dumps(presets), encoding='utf-8')
                    result = self.cli('build', '--web', cwd=self.project)
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn(str(toolchain), (self.project / 'build-web/CMakeCache.txt').read_text(encoding='utf-8'))
                    self.assertFalse((sdk / 'wrong-python').exists())
                    # The CLI must request configure and explicitly replace
                    # stale aliases and deleted interpreter paths every time.
                    for stale in (trap, self.base / 'deleted-python'):
                        cache_path = self.project / 'build-web/CMakeCache.txt'
                        cache_path.write_text(cache_path.read_text(encoding='utf-8').replace(
                            'Python3_EXECUTABLE:UNINITIALIZED=' + str(python),
                            'Python3_EXECUTABLE:UNINITIALIZED=' + str(stale)), encoding='utf-8')
                        (self.project / 'data/test.txt').write_text(str(stale), encoding='utf-8')
                        count = record.read_text(encoding='utf-8').count(str(packager))
                        argument = '-DPython3_EXECUTABLE=' + str(python)
                        configures = argv_record.read_text(encoding='utf-8').splitlines().count(argument)
                        result = self.cli('build', '--web', '--verbose', cwd=self.project)
                        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                        self.assertGreater(argv_record.read_text(encoding='utf-8').splitlines().count(argument), configures)
                        self.assertIn('Python3_EXECUTABLE:UNINITIALIZED=' + str(python),
                                      cache_path.read_text(encoding='utf-8'))
                        self.assertGreater(record.read_text(encoding='utf-8').count(str(packager)), count)
                        self.assertFalse((sdk / 'wrong-python').exists())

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

    def test_user_sdk_preserves_cmake_python_choices_with_real_packaging(self):
        sdk = self.base / 'user-sdk'
        toolchain = sdk / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        toolchain.parent.mkdir(parents=True)
        toolchain.touch()
        self.env['EMSDK'] = str(sdk)
        self.env['PATH'] = '/usr/bin:/bin'
        # Different working interpreters make a silent replacement observable.
        shell_python = self.base / 'shell-python'
        shell_python.symlink_to(sys.executable)
        cmake_python = self.base / 'cmake-python'
        cmake_python.symlink_to(sys.executable)
        bundled_python = sdk / 'python/python.exe'
        bundled_python.parent.mkdir()
        bundled_python.symlink_to(sys.executable)
        self.env['EMSDK_PYTHON'] = str(shell_python)
        packager = sdk / 'upstream/emscripten/tools/file_packager.py'
        packager.parent.mkdir()
        packager.write_text('import pathlib, sys\npathlib.Path(sys.argv[1]).write_text("data")\nprint("// loader")\n', encoding='utf-8')
        (self.project / 'data').mkdir()
        (self.project / 'data/test.txt').touch()
        (self.project / 'bin').mkdir(exist_ok=True)
        (self.project / 'CMakeLists.txt').write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(probe NONE)\n# TRUSSC_DIR\n'
            'add_custom_target(probe ALL)\nfunction(target_link_options)\nendfunction()\n'
            'include("' + str(output.ROOT / 'core/cmake/tc_web_data.cmake') + '")\n'
            'set(EMSCRIPTEN_ROOT_PATH "' + str(packager.parent.parent) + '")\n'
            'tc_web_data(probe "${CMAKE_SOURCE_DIR}/data")\n', encoding='utf-8')
        presets = json.loads((self.project / 'CMakePresets.json').read_text(encoding='utf-8'))
        web = next(p for p in presets['configurePresets'] if p['name'] == 'web')
        web['toolchainFile'] = str(toolchain)
        for choice in ('unset', 'preset', 'command-and-cache', 'plain-env', 'plain-system', 'plain-missing-env'):
            with self.subTest(choice=choice):
                shutil.rmtree(self.project / 'build-web', ignore_errors=True)
                variables = web.setdefault('cacheVariables', {})
                variables.pop('Python3_EXECUTABLE', None)
                if choice == 'preset':
                    variables['Python3_EXECUTABLE'] = str(cmake_python)
                (self.project / 'CMakePresets.json').write_text(json.dumps(presets), encoding='utf-8')
                expected = shell_python if choice in ('unset', 'plain-env') else cmake_python
                if choice == 'command-and-cache' or choice.startswith('plain-'):
                    direct_env = self.env.copy()
                    args = [shutil.which('cmake'), '--preset', 'web']
                    if choice == 'command-and-cache':
                        args += ['-DPython3_EXECUTABLE=' + str(cmake_python)]
                    else:
                        alias = self.base / 'fake-bin/python3'
                        alias.unlink(missing_ok=True)
                        if choice == 'plain-env':
                            # EMSDK_PYTHON fills a gap even with a PATH alias.
                            alias.write_text('#!/bin/sh\nexit 99\n', encoding='utf-8')
                            alias.chmod(0o755)
                        else:
                            # Plain CMake falls through to FindPython3, without
                            # inspecting the bundled SDK Python.
                            alias.symlink_to(sys.executable)
                            direct_env.pop('EMSDK_PYTHON')
                            if choice == 'plain-missing-env':
                                direct_env['EMSDK_PYTHON'] = str(self.base / 'missing-python')
                            expected = alias
                        direct_env['PATH'] = str(alias.parent)
                        args += ['-DPython3_FIND_STRATEGY=LOCATION',
                                 '-DCMAKE_MAKE_PROGRAM=' + shutil.which('make')]
                    direct = subprocess.run(args, cwd=self.project, env=direct_env, capture_output=True,
                                            text=True, encoding='utf-8')
                    self.assertEqual(direct.returncode, 0, direct.stdout + direct.stderr)
                    direct_build = subprocess.run([shutil.which('cmake'), '--build', 'build-web'],
                                                  cwd=self.project, env=direct_env, capture_output=True,
                                                  text=True, encoding='utf-8')
                    self.assertEqual(direct_build.returncode, 0, direct_build.stdout + direct_build.stderr)
                result = self.cli('build', '--web', cwd=self.project)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                makefile = (self.project / 'build-web/CMakeFiles/probe_web_data.dir/build.make').read_text(encoding='utf-8')
                self.assertIn('-DPYTHON=' + str(expected), makefile)
                self.assertEqual((self.project / 'bin/probe.data').read_text(encoding='utf-8'), 'data')


if __name__ == '__main__':
    unittest.main()
