"""SDK config root spelling on the host platform; no SDK binaries or network.

Run through tcbuild.sh on Linux, or from an MSVC developer shell on Windows.
"""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_emscripten_sdk import CMAKE, PIN, ROOT, SOURCE, WORKER


class SdkEnvironmentTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temporary = tempfile.TemporaryDirectory(prefix='sdk-environment-driver-')
        cls.addClassCleanup(cls.temporary.cleanup)
        scratch = Path(cls.temporary.name)
        cls.driver = scratch / ('environment.exe' if sys.platform == 'win32' else 'environment')
        source = Path(__file__).with_name('emscripten_environment_driver.cpp')
        if sys.platform == 'win32':
            command = ['cl', '/nologo', '/std:c++20', '/EHsc', '/utf-8', '/W4',
                       '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', '/I' + str(SOURCE),
                       '/I' + str(ROOT / 'core/include'), str(source), '/Fe:' + str(cls.driver),
                       '/link', '/MANIFEST:EMBED',
                       '/MANIFESTINPUT:' + str(ROOT / 'core/resources/windows/app.manifest')]
        else:
            command = [os.environ.get('CXX', 'c++'), '-std=c++20', '-pthread',
                       '-Wall', '-Wextra', '-Werror', '-I', str(SOURCE),
                       '-I', str(ROOT / 'core/include'), str(source), '-o', str(cls.driver)]
        subprocess.run(command, cwd=scratch, check=True, timeout=120)

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix='sdk-environment-')
        self.addCleanup(self.temporary.cleanup)
        self.base = Path(self.temporary.name).resolve()
        self.cache = self.base / 'cache with spaces 日本語'
        self.env = dict(os.environ, TRUSSC_CACHE_DIR=str(self.cache))
        for key in ('EM_CONFIG', 'EMSDK_PYTHON', 'EM_LLVM_ROOT', 'EM_BINARYEN_ROOT', 'EM_NODE_JS'):
            self.env.pop(key, None)

    def sdk(self, root=None):
        sdk = root or self.cache / 'emsdk' / PIN['version']
        self.toolchain = sdk / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        for path in (self.toolchain, sdk / 'python/python.exe', sdk / 'node/bin/node.exe',
                     sdk / 'upstream/bin/clang.exe'):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.touch()
        # Run the exact .emscripten writer from the embedded production installer.
        writer = next(line for line in WORKER.splitlines()
                      if line.startswith('file(WRITE "${staging}/.emscripten"'))
        script = self.base / 'config.cmake'
        script.write_text('cmake_minimum_required(VERSION 3.20)\n' + writer + '\n', encoding='utf-8')
        subprocess.run([CMAKE, '-Dstaging=' + str(sdk), '-Dnode_path=bin/node.exe', '-P', str(script)],
                       check=True, capture_output=True, timeout=30)
        return sdk

    def environment(self):
        result = subprocess.run([str(self.driver), str(self.toolchain)], env=self.env,
                                capture_output=True, text=True, encoding='utf-8', timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return json.loads(result.stdout)

    def test_toolchain_identity_uses_resolved_paths(self):
        self.sdk()
        equivalent = [str(self.toolchain.parent / '..' / 'Platform' / self.toolchain.name)]
        if sys.platform != 'win32':
            alias = self.base / 'cache-alias'
            alias.symlink_to(self.cache, target_is_directory=True)
            equivalent.append(str(alias / self.toolchain.relative_to(self.cache)))
        if sys.platform == 'win32':
            equivalent.extend([self.toolchain.as_posix().upper(), str(self.toolchain).lower()])
        for value in equivalent:
            with self.subTest(path=value):
                result = subprocess.run([str(self.driver), 'same-toolchain', str(self.toolchain), value],
                                        capture_output=True, text=True, encoding='utf-8', timeout=30)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(result.stdout, 'same')
        result = subprocess.run([str(self.driver), 'same-toolchain', str(self.toolchain),
                                 str(self.base / 'another-sdk/Emscripten.cmake')],
                                capture_output=True, text=True, encoding='utf-8', timeout=30)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, 'different')

    def config_roots(self, env):
        # Evaluate the selected config with/without the child overrides, using
        # the same EM_<KEY> precedence as Emscripten tools/config.py.
        script = (
            'import json, os\nfrom pathlib import Path\n'
            'config = {"__file__": os.environ["EM_CONFIG"]}\n'
            'exec(Path(config["__file__"]).read_text(encoding="utf-8"), config)\n'
            'print(json.dumps({key: os.environ.get("EM_" + key, config[key]) '
            'for key in ("LLVM_ROOT", "BINARYEN_ROOT")}))\n')
        result = subprocess.run([sys.executable, '-c', script], env=env, check=True,
                                capture_output=True, text=True, encoding='utf-8', timeout=30)
        return json.loads(result.stdout)

    def assert_sdk_config_roots(self, sdk):
        child = self.environment()
        direct = dict(self.env, EM_CONFIG=str(sdk / '.emscripten'))
        actual = self.config_roots(dict(self.env, **child))
        expected = self.config_roots(direct)
        self.assertEqual(actual, expected)  # Exact strings, not filesystem equivalence.
        self.assertEqual(Path(child['EM_CONFIG']), sdk / '.emscripten')
        if sys.platform == 'win32':
            self.assertNotIn('EM_LLVM_ROOT', child)
            self.assertNotIn('EM_BINARYEN_ROOT', child)
        else:
            self.assertEqual(child['EM_LLVM_ROOT'], (sdk / 'upstream/bin').as_posix())
            self.assertEqual(child['EM_BINARYEN_ROOT'], (sdk / 'upstream').as_posix())
        return expected

    def test_managed_config_matches_native_windows_roots(self):
        sdk = self.sdk()
        roots = self.assert_sdk_config_roots(sdk)
        self.assertEqual(roots['LLVM_ROOT'], os.path.join(str(sdk), 'upstream', 'bin'))
        self.assertEqual(roots['BINARYEN_ROOT'], os.path.join(str(sdk), 'upstream'))
        if sys.platform == 'win32':
            self.assertIn('\\', roots['LLVM_ROOT'])
            self.assertNotIn('/', roots['LLVM_ROOT'])

    def test_official_config_keeps_forward_slashes(self):
        sdk = self.sdk(self.base / 'official SDK')
        (sdk / '.emscripten').write_text(
            "import os\n"
            "emsdk_path = os.path.dirname(os.getenv('EM_CONFIG')).replace('\\\\', '/')\n"
            "LLVM_ROOT = emsdk_path + '/upstream/bin'\n"
            "BINARYEN_ROOT = emsdk_path + '/upstream'\n", encoding='utf-8')
        roots = self.assert_sdk_config_roots(sdk)
        self.assertEqual(roots['LLVM_ROOT'], sdk.as_posix() + '/upstream/bin')
        self.assertEqual(roots['BINARYEN_ROOT'], sdk.as_posix() + '/upstream')
        # An activated external SDK supplies EM_CONFIG with native separators.
        self.env['EM_CONFIG'] = str(sdk / '.emscripten')
        self.assertEqual(self.assert_sdk_config_roots(sdk), roots)

    def test_sdk_outside_current_cache_still_supplies_its_config_and_runtime(self):
        sdk = self.sdk(self.base / 'previous cache/emsdk' / PIN['version'])
        self.env.update(EM_CONFIG=str(self.base / 'missing-config'),
                        EMSDK_PYTHON=str(self.base / 'missing-python'))
        self.assert_sdk_config_roots(sdk)
        self.assertEqual(Path(self.environment()['EMSDK_PYTHON']), sdk / 'python/python.exe')

    def test_missing_config_keeps_detected_sdk_root_overrides(self):
        sdk = self.sdk()
        (sdk / '.emscripten').unlink()
        child = self.environment()
        self.assertNotIn('EM_CONFIG', child)
        self.assertEqual(child['EM_LLVM_ROOT'], (sdk / 'upstream/bin').as_posix())
        self.assertEqual(child['EM_BINARYEN_ROOT'], (sdk / 'upstream').as_posix())

    def test_explicit_external_config_keeps_detected_sdk_root_overrides(self):
        sdk = self.sdk(self.base / 'external SDK')
        custom = self.base / 'custom.emscripten'
        custom.touch()
        self.env['EM_CONFIG'] = str(custom)
        child = self.environment()
        self.assertEqual(child['EM_CONFIG'], str(custom))
        self.assertEqual(child['EM_LLVM_ROOT'], (sdk / 'upstream/bin').as_posix())
        self.assertEqual(child['EM_BINARYEN_ROOT'], (sdk / 'upstream').as_posix())


if __name__ == '__main__':
    unittest.main()
