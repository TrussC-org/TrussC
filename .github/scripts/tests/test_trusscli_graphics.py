"""Graphics preferences through the real CLI with offline fake cmake."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
EXE = ".exe" if sys.platform == "win32" else ""
CLI = Path(os.environ.get('TRUSSCLI', ROOT / ('tools/trusscli/bin/trusscli' + EXE))).resolve()
FAKE = '''#!/usr/bin/env python3
import json, os, pathlib, sys
args = sys.argv[1:]
p = pathlib.Path('.')
with (p / 'calls.jsonl').open('a') as f: f.write(json.dumps(args) + '\\n')
if '-G' in args: sys.exit(0)
if '--build' in args: sys.exit(int(os.environ.get('FAKE_BUILD_RC', '0')))
name = args[args.index('--preset') + 1]
data = json.loads((p / 'CMakePresets.json').read_text())
preset = next(x for x in data['configurePresets'] if x['name'] == name)
values = dict(preset.get('cacheVariables', {}))
for arg in args:
    if arg.startswith('-D'):
        key, value = arg[2:].split('=', 1)
        values[key] = value
folder = p / ('build-' + name)
folder.mkdir(exist_ok=True)
(folder / 'CMakeCache.txt').write_text(''.join(k + ':STRING=' + str(v) + '\\n' for k,v in values.items()))
(folder / 'Makefile').touch()
sys.exit(int(os.environ.get('FAKE_CONFIGURE_RC', '0')))
'''

@unittest.skipUnless(sys.platform == 'linux', 'POSIX fake cmake')
class GraphicsTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory(prefix='graphics-driver-')
        cls.addClassCleanup(cls.build.cleanup)
        scratch = Path(cls.build.name)
        (scratch / 'TrussC.h').write_text(
            '#pragma once\n#include <nlohmann/json.hpp>\n'
            'namespace tc { using Json = nlohmann::json; }\n', encoding='utf-8')
        source = scratch / 'main.cpp'
        source.write_text(r'''#include "ProjectGenerator.h"
#include "ProjectOps.h"
#include "GeneratedFile.h"
#include <fstream>
#include <iostream>
void writeGeneratedFile(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}
void removeBuildDirectory(const fs::path& path) { fs::remove_all(path); }
int main(int argc, char** argv) {
    if (argc < 4 || argc > 5) return 2;
    ProjectSettings settings;
    settings.tcRoot = argv[1];
    settings.ideType = std::string(argv[3]) == "vs" ? IdeType::VisualStudio : IdeType::CMakeOnly;
    if (argc == 5) settings.graphics = argv[4];
    projectOps::UpdateInput input;
    input.projectPath = argv[2];
    input.settings = settings;
    input.requirePlainProject = true;
    auto result = projectOps::update(input);
    std::cout << result.failureReason;
    return result.success ? 0 : 1;
}
''', encoding='utf-8')
        cls.driver = scratch / 'driver'
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17',
            '-I', str(scratch), '-I', str(ROOT / 'tools/trusscli/src'), '-I', str(ROOT / 'core/include'),
            str(source), *[str(ROOT / 'tools/trusscli/src' / (name + '.cpp')) for name in
                ('ProjectGenerator', 'ProjectOps', 'ProjectState', 'IdeHelper', 'VsDetector',
                 'AddonVersions', 'TrussCVersion', 'ProcessCapture')],
            '-o', str(cls.driver)], check=True, capture_output=True)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix='graphics-')
        self.addCleanup(self.tmp.cleanup)
        self.base = Path(self.tmp.name)
        self.app = self.base / 'app'
        (self.app / 'src').mkdir(parents=True)
        (self.app / 'src/main.cpp').write_text('int main() {}\n', encoding='utf-8')
        (self.app / 'addons.make').write_text('', encoding='utf-8')
        (self.app / 'CMakeLists.txt').write_text('# TRUSSC_DIR\n', encoding='utf-8')
        self.file = self.app / 'CMakePresets.json'
        self.file.write_text(json.dumps({'version': 6, 'vendor': {'trussc': {'ide': 'vscode'}, 'other': {'keep': 1}}}), encoding='utf-8')
        bindir = self.base / 'bin'
        bindir.mkdir()
        (bindir / 'cmake').write_text(FAKE, encoding='utf-8')
        (bindir / 'cmake').chmod(0o755)
        self.env = dict(os.environ, PATH=str(bindir) + os.pathsep + os.environ['PATH'], TRUSSC_DIR=str(ROOT))

    def cli(self, *args, rc=0, **env):
        result = subprocess.run([str(CLI), *args, '-p', str(self.app)], cwd=self.app,
                                env=dict(self.env, **env), capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, rc, result.stdout + result.stderr)
        return result.stdout + result.stderr

    def data(self):
        return json.loads(self.file.read_text(encoding='utf-8'))

    def native(self):
        return next(p for p in self.data()['configurePresets'] if p['name'] == 'linux')['cacheVariables']

    def test_list_and_invalid_are_read_only(self):
        before = self.file.read_bytes()
        text = self.cli('update', '--graphics')
        self.assertIn('Graphics backends on Linux:\n  opengl   default\n  vulkan   experimental\nThis project: default (opengl)', text)
        self.assertNotIn('needs Vulkan SDK', text)
        for choice in ('metal', 'd3d11', 'bogus'):
            text = self.cli('update', '--graphics', choice, rc=1)
            self.assertIn('Graphics backends on Linux:', text)
            self.assertEqual(self.file.read_bytes(), before)
        self.assertFalse((self.app / 'calls.jsonl').exists())

    def test_select_preserve_switch_and_pinned_default(self):
        self.cli('update', '--graphics', 'vulkan')
        self.assertEqual(self.native()['TC_GFX_BACKEND'], 'vulkan')
        self.assertEqual(self.data()['vendor']['trussc']['graphics'], 'vulkan')
        self.assertEqual(self.data()['vendor']['other'], {'keep': 1})
        self.cli('update')
        self.assertEqual(self.data()['vendor']['trussc']['graphics'], 'vulkan')
        self.assertEqual(self.native()['TC_GFX_BACKEND'], 'vulkan')
        self.assertIn('Config: RelWithDebInfo, vulkan (experimental)', self.cli('build'))
        self.cli('update', '--graphics', 'default')
        self.assertEqual(self.native()['TC_GFX_BACKEND'], '')
        self.assertIn('Config: RelWithDebInfo, opengl', self.cli('build'))
        # A restored project can have a stale backend cache with valid build files.
        cache = self.app / 'build-linux/CMakeCache.txt'
        cache.write_text(cache.read_text(encoding='utf-8').replace('TC_GFX_BACKEND:STRING=\n', 'TC_GFX_BACKEND:STRING=vulkan\n'), encoding='utf-8')
        self.cli('build', '--clean', '--mcp')
        calls = [json.loads(x) for x in (self.app / 'calls.jsonl').read_text(encoding='utf-8').splitlines()]
        self.assertIn('-DTC_GFX_BACKEND=', calls[-2])
        self.assertIn('-DTRUSSC_MCP_DEV=ON', calls[-2])
        self.assertIn('--clean-first', calls[-1])
        self.cli('update', '--graphics', 'opengl')
        self.assertEqual(self.native()['TC_GFX_BACKEND'], 'opengl')
        self.assertIn('Config: Debug, opengl', self.cli('build', '--debug'))

    def test_gui_settings_preserve_and_vs_generation_backend(self):
        self.cli('update', '--graphics', 'vulkan')
        for mode, choice, expected in [('gui', None, 'vulkan'), ('vs', None, 'vulkan'),
                                       ('vs', 'default', '')]:
            with self.subTest(mode=mode, choice=choice):
                args = [str(self.driver), str(ROOT), str(self.app), mode]
                if choice is not None:
                    args.append(choice)
                result = subprocess.run(args, env=self.env, capture_output=True, text=True,
                                        encoding='utf-8')
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertEqual(self.data()['vendor']['trussc']['graphics'], choice or 'vulkan')
                self.assertEqual(self.native()['TC_GFX_BACKEND'], expected)
                if mode == 'vs':
                    calls = [json.loads(x) for x in (self.app / 'vs/calls.jsonl').read_text(
                        encoding='utf-8').splitlines()]
                    self.assertEqual(calls[-1][:3], ['-G', 'Visual Studio 17 2022',
                                                   '-DTC_GFX_BACKEND=' + expected])

    def test_targets_dist_and_configure_failure(self):
        self.cli('update', '--graphics', 'vulkan', '--web', '--android')
        for preset in self.data()['configurePresets']:
            if preset['name'] in ('web', 'android'):
                self.assertNotIn('TC_GFX_BACKEND', preset['cacheVariables'])
        self.assertIn('Config: MinSizeRel, web (webgpu)', self.cli('build', '--web', '--dry-run'))
        self.assertIn('Config: Release, android (gles)', self.cli('build', '--android', '--dry-run'))
        (self.app / 'bin').mkdir(exist_ok=True)
        (self.app / 'bin/app').write_text('fixture', encoding='utf-8')
        self.assertIn('Config: RelWithDebInfo, vulkan (experimental)', self.cli('pack'))
        self.cli('update', '--graphics', 'default', rc=1, FAKE_CONFIGURE_RC='2')

    def test_help_and_completions(self):
        self.assertIn('--graphics [name]', self.cli('update', '--help'))
        for shell in ('bash', 'zsh'):
            result = subprocess.run([str(CLI), 'completion', shell], capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertIn('--graphics', result.stdout)
            self.assertIn('default d3d11 opengl gles metal vulkan', result.stdout)

    def test_shared_choices_and_windows_sdk_check(self):
        # Compile the shared functions with a simulated host; no platform SDK is needed.
        production = (ROOT / 'tools/trusscli/src/ProjectState.cpp').read_text(encoding='utf-8')
        shared = production[production.index('vector<string> graphicsChoices('):]
        source = self.base / 'shared.cpp'
        source.write_text(r'''#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
using namespace std;
namespace fs = std::filesystem;
string testPlatform = "Windows";
string graphicsPlatform() { return testPlatform; }
''' + shared + r'''
int main() {
    assert(graphicsChoices("Windows") == vector<string>({"d3d11", "vulkan"}));
    assert(graphicsChoices("macOS") == vector<string>({"metal"}));
    assert(graphicsChoices("Raspberry Pi") == vector<string>({"gles", "vulkan"}));
    assert(!hasVulkanSdk());
    assert(describeGraphics("default").find("vulkan   experimental (needs Vulkan SDK)") != string::npos);
    fs::create_directories(fs::path(getenv("VULKAN_SDK")) / "Include/vulkan");
    { FILE* header = fopen((fs::path(getenv("VULKAN_SDK")) / "Include/vulkan/vulkan.h").c_str(), "w"); assert(header); fclose(header); }
    assert(hasVulkanSdk());
    assert(describeGraphics("default").find("needs Vulkan SDK") == string::npos);
    testPlatform = "macOS";
    assert(!validateGraphics("vulkan").empty());
    assert(effectiveGraphics("vulkan") == "metal");
    testPlatform = "Raspberry Pi";
    assert(effectiveGraphics("default") == "gles");
    assert(validateGraphics("gles").empty());
    assert(!validateGraphics("opengl").empty());
}
''', encoding='utf-8')
        binary = self.base / 'shared'
        subprocess.run(['c++', '-std=c++20', str(source), '-o', str(binary)], check=True, capture_output=True)
        subprocess.run([str(binary)], check=True, env=dict(self.env, VULKAN_SDK=str(self.base / 'sdk')))

    def test_cmake_platform_validation(self):
        script = self.base / 'platform.cmake'
        for platform, flags, valid, invalid in [
            ('Linux', ['-DUNIX=TRUE'], ['', 'default', 'opengl', 'vulkan'], ['metal', 'gles', 'd3d11']),
            ('Windows', ['-DWIN32=TRUE'], ['', 'default', 'd3d11', 'vulkan'], ['metal', 'opengl']),
            ('Darwin', ['-DAPPLE=TRUE'], ['', 'default', 'metal'], ['vulkan', 'opengl']),
        ]:
            script.write_text('cmake_minimum_required(VERSION 3.20)\ninclude("' + str(ROOT / 'core/cmake/tc_platform.cmake') + '")\n', encoding='utf-8')
            for name in valid + invalid:
                result = subprocess.run(['/usr/bin/cmake', '-DCMAKE_SYSTEM_NAME=' + platform,
                    *flags, '-DTC_GFX_BACKEND=' + name, '-P', str(script)], capture_output=True, text=True, encoding='utf-8')
                self.assertEqual(result.returncode == 0, name in valid, result.stdout + result.stderr)
                if name in invalid:
                    self.assertIn('valid graphics backends:', result.stderr)

if __name__ == '__main__':
    unittest.main()
