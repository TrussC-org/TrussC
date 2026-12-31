"""New/update configure output and missing targets, using a fake cmake."""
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
FAKE = '''#!/bin/sh
echo "$*" >> cmake-calls
[ "${FAKE_NO_DIR:-0}" = 1 ] || mkdir -p build-linux
echo '-- Configuring done'
echo 'CMake Warning: sample warning' >&2
if [ "${FAKE_FAIL:-0}" = 1 ]; then
    echo 'CMake Error at CMakeLists.txt:3 (message):' >&2
    echo '  sample configure failure' >&2
    exit 7
fi
'''


@unittest.skipUnless(sys.platform == 'linux', 'POSIX fake cmake')
class OutputFixture(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory(prefix='new-output-')
        self.addCleanup(self.scratch.cleanup)
        self.base = Path(self.scratch.name).resolve()
        (self.base / 'fake-bin').mkdir()
        fake = self.base / 'fake-bin/cmake'
        fake.write_text(FAKE, encoding='utf-8')
        fake.chmod(0o755)
        self.env = dict(os.environ, TRUSSC_DIR=str(ROOT),
                        PATH=str(fake.parent) + os.pathsep + os.environ['PATH'])

    def cli(self, *args, cwd=None, fail=False):
        return subprocess.run([str(CLI), *map(str, args)], cwd=cwd or self.base,
                              env=dict(self.env, FAKE_FAIL='1' if fail else '0'),
                              capture_output=True, text=True, encoding='utf-8')



class NewOutputTests(OutputFixture):
    def test_new_and_update_short_output_and_full_log(self):
        project = self.base / 'myApp'
        result = self.cli('new', 'myApp')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout, 'CMake Warning: sample warning\n'
                         f'Created myApp ({project})\n'
                         'Configured (linux). Full log: build-linux/build.log\n'
                         'Next: cd myApp && trusscli run\n')
        log = project / 'build-linux/build.log'
        self.assertEqual(log.read_text(encoding='utf-8'), '-- Configuring done\nCMake Warning: sample warning\n')
        result = self.cli('update', cwd=project)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout, 'CMake Warning: sample warning\n'
                         'Updated myApp. Configured (linux). Full log: build-linux/build.log\n')
        self.assertIn('-- Configuring done', log.read_text(encoding='utf-8'))

    def test_verbose_keeps_log_and_configure_output(self):
        result = self.cli('new', 'verboseApp', '--verbose')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('-- Configuring done\n', result.stdout)
        self.assertNotIn('Copying template files', result.stdout)
        self.assertTrue((self.base / 'verboseApp/build-linux/build.log').is_file())
        result = self.cli('update', '--verbose', cwd=self.base / 'verboseApp')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('-- Configuring done\n', result.stdout)
        self.assertIn('Updated verboseApp.', result.stdout)

    def test_failure_keeps_diagnostics_and_log(self):
        result = self.cli('new', 'broken', fail=True)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn('CMake Error at CMakeLists.txt:3 (message):', result.stdout)
        self.assertIn('sample configure failure', result.stdout)
        self.assertIn('Failed: configure stopped. Full log: build-linux/build.log', result.stdout)
        self.assertNotIn('Created ', result.stdout)
        self.assertNotIn('Next:', result.stdout)
        self.assertIn('-- Configuring done', (self.base / 'broken/build-linux/build.log').read_text(encoding='utf-8'))

    def test_verbose_failure_still_names_log(self):
        result = self.cli('new', 'verboseBroken', '--verbose', fail=True)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn('-- Configuring done', result.stdout)
        self.assertIn('sample configure failure', result.stdout)
        self.assertIn('Full log: build-linux/build.log', result.stdout)

    def test_failed_configure_without_build_folder_still_has_log(self):
        self.env['FAKE_NO_DIR'] = '1'
        result = self.cli('new', 'noBuildDir', fail=True)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn('Full log: build-linux/build.log', result.stdout)
        self.assertIn('sample configure failure',
                      (self.base / 'noBuildDir/build-linux/build.log').read_text(encoding='utf-8'))

    def test_target_notes_and_changed_settings_remain_visible(self):
        result = self.cli('new', 'withAndroid', '--android')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('Android NDK', result.stdout)
        self.assertIn('Configured (android). Full log: build-android/build.log', result.stdout)
        result = self.cli('update', '--graphics', 'default', cwd=self.base / 'withAndroid')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('Project settings:', result.stdout)
        self.assertIn('Android NDK', result.stdout)
        self.assertNotIn('Updating project...', result.stdout)

    def test_android_apk_notice_survives_configure_filter(self):
        notice = ('-- [withAndroid] Android SDK build-tools not found — '
                  'APK packaging disabled (build .so only)')
        fake = self.base / 'fake-bin/cmake'
        default_state = '-- [tcxLua] LuaJIT disabled (by default)'
        fake.write_text(FAKE + f"echo '{notice}'\necho '-- Looking for X - not found'\n"
                        f"echo '{default_state}'\n", encoding='utf-8')
        result = self.cli('new', 'withAndroid', '--android')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(notice + '\n', result.stdout)
        self.assertNotIn('-- Looking for X - not found', result.stdout)
        self.assertNotIn(default_state, result.stdout)
        log = (self.base / 'withAndroid/build-linux/build.log').read_text(encoding='utf-8')
        self.assertIn(notice, log)
        self.assertIn('-- Looking for X - not found', log)
        self.assertIn(default_state, log)

    def test_next_preserves_path_and_shell_quoting(self):
        for path, quoted in [('apps/plain', 'apps/plain'), ('apps/with space', "'apps/with space'"),
                             ("apps/it's", "'apps/it'\\''s'"), ('apps/$HOME', "'apps/$HOME'")]:
            with self.subTest(path=path):
                result = self.cli('new', path)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(f'Next: cd {quoted} && trusscli run\n', result.stdout)

    def test_current_directory_and_nonempty_protection(self):
        project = self.base / 'here'
        project.mkdir()
        result = self.cli('new', '.', cwd=project)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f'Created here ({project})\n', result.stdout)
        self.assertTrue((project / 'src/main.cpp').is_file())
        self.assertIn('Next: trusscli run\n', result.stdout)
        result = self.cli('new', '.', cwd=project)
        self.assertEqual(result.returncode, 1)
        self.assertIn('already exists', result.stderr)

    def test_ide_configure_output_uses_the_same_log_callback(self):
        for ide, folder, label in [('xcode', 'xcode', 'Xcode'), ('vs', 'vs', 'Visual Studio')]:
            with self.subTest(ide=ide):
                project = self.base / ide
                result = self.cli('new', ide, '--ide', ide)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn(f'Generated {label} project. Full log: {folder}/build.log', result.stdout)
                self.assertNotIn('-- Configuring done', result.stdout)
                self.assertIn('-- Configuring done',
                              (project / folder / 'build.log').read_text(encoding='utf-8'))

    def test_ide_only_and_help_completions(self):
        result = self.cli('new', 'ideOnly', '--ide', 'cmake')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('Build files generated (cmake).\n', result.stdout)
        self.assertNotIn('Configured (', result.stdout)
        self.assertIn('--verbose', self.cli('new', '--help').stdout)
        for shell in ('bash', 'zsh'):
            script = self.cli('completion', shell).stdout
            new_case = script.split('        new)')[1].split('        cp)')[0]
            self.assertIn('--verbose', new_case)


class MissingTargetTests(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory(prefix='missing-target-')
        self.addCleanup(self.scratch.cleanup)
        self.base = Path(self.scratch.name).resolve()
        self.env = dict(os.environ, TRUSSC_DIR=str(ROOT))

    def cli(self, *args, cwd=None):
        return subprocess.run([str(CLI), *map(str, args)], cwd=cwd or self.base,
                              env=self.env, capture_output=True, text=True, encoding='utf-8')

    def test_missing_target_before_configure_or_config_line(self):
        project = self.base / 'nativeOnly'
        result = self.cli('new', project, '--ide', 'cmake')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for command, target in [('build', 'web'), ('build', 'android'), ('build', 'ios'), ('run', 'web')]:
            with self.subTest(command=command, target=target):
                result = self.cli(command, '--' + target, cwd=project)
                self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
                if target == 'ios' and sys.platform != 'darwin':
                    # The host check comes before the project's target list.
                    self.assertEqual(result.stderr, "Error: iOS builds require macOS.\n")
                elif command == 'run' and target == 'web' and result.stderr.startswith('Emscripten not found'):
                    # run --web checks the toolchain first; hosts without emsdk stop there.
                    self.assertEqual(result.stderr, "Emscripten not found (EMSDK is not set and emcc is not on PATH)\n")
                else:
                    self.assertEqual(result.stderr, f"Error: this project has no {target} target. "
                                     f"Run 'trusscli update --{target}' first.\n")
                self.assertNotIn('Hint:', result.stderr)
                self.assertNotIn('Config:', result.stdout)
                self.assertNotIn('No such preset', result.stdout + result.stderr)
                self.assertFalse((project / 'cmake-calls').exists())
        # pack uses only native builds and accepts no cross-target flag.
        result = self.cli('pack', '--web', cwd=project)
        self.assertEqual(result.returncode, 1)
        self.assertIn("pack packages the native build only; --web is not supported yet.", result.stderr)

    def test_missing_target_with_tc_root_leaves_project_untouched(self):
        project = self.base / 'nativeOnly'
        result = self.cli('new', project, '--ide', 'cmake')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        preset = 'macos' if sys.platform == 'darwin' else 'windows' if os.name == 'nt' else 'linux'
        build = project / ('build-' + preset)
        build.mkdir()
        (build / 'sentinel').write_text('keep native build', encoding='utf-8')
        before = {p.relative_to(project): p.read_bytes() for p in project.rglob('*') if p.is_file()}
        result = self.cli('build', '--web', '--tc-root', ROOT, cwd=project)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertEqual(result.stderr, "Error: this project has no web target. "
                         "Run 'trusscli update --web' first.\n")
        self.assertNotIn('Hint:', result.stderr)
        self.assertNotIn('Config:', result.stdout)
        self.assertFalse((project / 'cmake-calls').exists())
        self.assertEqual(before, {p.relative_to(project): p.read_bytes()
                                  for p in project.rglob('*') if p.is_file()})

    def test_dry_run_validation_has_no_update_advice(self):
        project = self.base / 'dryRun'
        result = self.cli('new', project, '--ide', 'cmake')
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        for missing in (False, True):
            with self.subTest(missing=missing):
                if missing:
                    (project / 'CMakePresets.json').unlink()
                result = self.cli('build', '--dry-run', '--tc-root', ROOT, cwd=project)
                self.assertEqual(result.returncode, 1 if missing else 0, result.stdout + result.stderr)
                if missing:
                    self.assertIn('--dry-run needs', result.stderr)
                else:
                    self.assertIn('-DTRUSSC_DIR=' + str(ROOT / 'core'), result.stdout)
                self.assertNotIn('Hint:', result.stderr)


class TargetBuildTests(OutputFixture):
    def setUp(self):
        super().setUp()
        # These tests exercise configure/build with a fake CMake. Supply the
        # matching user SDK so real Web-build acquisition is never needed.
        sdk = self.base / 'emsdk'
        toolchain = sdk / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        toolchain.parent.mkdir(parents=True)
        toolchain.touch()
        self.env['EMSDK'] = str(sdk)

    def test_missing_build_files_bootstrap_the_requested_cross_target(self):
        for missing in ('both', 'CMakePresets.json', 'CMakeLists.txt'):
            with self.subTest(missing=missing):
                project = self.base / missing
                if missing == 'both':
                    (project / 'src').mkdir(parents=True)
                else:
                    result = self.cli('new', project, '--ide', 'cmake')
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    (project / missing).unlink()
                result = self.cli('build', '--web', cwd=project)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                self.assertIn("Build files not found, running 'trusscli update' first", result.stdout)
                self.assertNotIn('this project has no web target', result.stderr)
                data = json.loads((project / 'CMakePresets.json').read_text(encoding='utf-8'))
                self.assertIn('web', [preset['name'] for preset in data['configurePresets']])
                calls = (project / 'cmake-calls').read_text(encoding='utf-8')
                self.assertIn('--preset web', calls)
                self.assertIn('--build --preset web', calls)

    def test_existing_target_still_reaches_configure(self):
        project = self.base / 'withWeb'
        self.cli('new', project, '--ide', 'cmake')
        presets = project / 'CMakePresets.json'
        data = json.loads(presets.read_text(encoding='utf-8'))
        data['configurePresets'].append({'name': 'web', 'binaryDir': '${sourceDir}/build-web'})
        data['buildPresets'].append({'name': 'web', 'configurePreset': 'web'})
        presets.write_text(json.dumps(data), encoding='utf-8')
        result = self.cli('build', '--web', cwd=project)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn('Config:', result.stdout)
        self.assertTrue((project / 'cmake-calls').exists())


if __name__ == '__main__':
    unittest.main()
