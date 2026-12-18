"""Offline cross-target operations with fake APKs, SDKs and adb; no device access."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import unittest

import test_trusscli_projectops_build as build_tests

ROOT = build_tests.ROOT
CLI = build_tests.CLI


@unittest.skipUnless(os.name == 'posix', 'POSIX tool fixtures')
class TargetRunTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        build_tests.BuildOperationTests.setUpClass.__func__(cls)

    setUp = build_tests.BuildOperationTests.setUp
    operate = build_tests.BuildOperationTests.operate

    def fixture(self):
        self.commands = self.base / 'commands'
        self.commands.mkdir()
        self.script('login-shell', "printf '\\0'; printf '%s\\0' '' '' '' '' \"$PATH\"")
        for name in ('EMSDK', 'ANDROID_HOME', 'ANDROID_SDK_ROOT', 'JAVA_HOME', 'ANDROID_SERIAL'):
            self.env.pop(name, None)
        self.env.update(PATH=str(self.commands), SHELL=str(self.commands / 'login-shell'),
                        TRUSSC_DIR=str(ROOT), ADB_CALLS=str(self.base / 'adb-calls'))
        cmake = shutil.which('cmake')
        make = shutil.which('make')
        (self.commands / 'cmake').symlink_to(cmake)
        self.apk = self.project / 'bin/android/sample.apk'
        (self.project / 'CMakeLists.txt').write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(sample LANGUAGES NONE)\n'
            'add_custom_target(apk ALL\n'
            'COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_SOURCE_DIR}/bin/android"\n'
            'COMMAND "${CMAKE_COMMAND}" -E touch "${CMAKE_SOURCE_DIR}/bin/android/sample.apk")\n',
            encoding='utf-8')
        (self.project / 'CMakePresets.json').write_text(json.dumps({
            'version': 3, 'configurePresets': [{
                'name': 'android', 'generator': 'Unix Makefiles',
                'binaryDir': '${sourceDir}/build-android',
                'cacheVariables': {'CMAKE_MAKE_PROGRAM': make}}],
            'buildPresets': [{'name': 'android', 'configurePreset': 'android'}]}), encoding='utf-8')

    def script(self, name, body):
        path = self.commands / name
        path.write_text('#!/bin/sh\n' + body + '\n', encoding='utf-8')
        path.chmod(0o755)
        return path

    def adb(self, devices='serial1\tdevice\n', logcat='echo LOGCAT'):
        # This executable never invokes a real adb or contacts a device.
        return self.script('adb', f'''printf '%s\\n' "$*" >> "$ADB_CALLS"
if [ "$1" = devices ]; then
    printf 'List of devices attached\\n{devices}'
    exit 0
fi
shift 2
case "$1" in
    install) echo INSTALLED ;;
    shell)
        case "$2" in
            pidof) printf '123\\n' ;;
            monkey) echo LAUNCHED ;;
            am) echo STOPPED ;;
        esac ;;
    logcat) {logcat} ;;
esac''')

    def test_devices_parser(self):
        for text, expected in (
            ('List of devices attached\n', []),
            ('List of devices attached\nabc\tdevice\n', ['abc']),
            ('abc\tdevice product:x\ndef\tdevice\n', ['abc', 'def']),
            ('abc\tunauthorized\ndef\toffline\n* daemon started successfully\n', [])):
            result = subprocess.run([str(self.driver), 'android-devices', text],
                                    capture_output=True, text=True, encoding='utf-8', check=True)
            self.assertEqual(json.loads(result.stdout), expected)

    def test_package_fallback_matches_cmake(self):
        for name, expected in [('example-basic', 'example_basic'), ('9.app+name', 'app9_app_name'),
                               ('_Name', '_Name'), ('Normal12', 'Normal12')]:
            result = subprocess.run([str(self.driver), 'android-package', name],
                                    capture_output=True, text=True, encoding='utf-8', check=True)
            self.assertEqual(result.stdout, 'com.trussc.' + expected)

    def test_web_missing_emscripten(self):
        self.fixture()
        report = self.operate('run-web')
        self.assertFalse(report['success'])
        self.assertEqual(report['error'], 'Emscripten not found (EMSDK is not set and emcc is not on PATH)\n')
        self.assertEqual(report['phases'], [])
        self.assertFalse(self.apk.exists())

    def test_android_without_adb_builds_only_shared_and_cli(self):
        self.fixture()
        report = self.operate('run-android')
        self.assertTrue(report['success'], report)
        self.assertTrue(report['builtOnly'])
        self.assertEqual(report['artifact'], str(self.apk))
        self.assertEqual(report['message'], f'adb not found — built {self.apk}')
        self.assertTrue(self.apk.exists())
        result = subprocess.run([str(CLI), 'run', '--android', '-p', str(self.project)],
                                env=self.env, capture_output=True, text=True, encoding='utf-8', timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn(f'adb not found — built {self.apk}', result.stdout)

    def test_android_no_device_and_multiple_devices(self):
        self.fixture()
        self.adb('unauthorized1\tunauthorized\noffline1\toffline\n')
        report = self.operate('run-android')
        self.assertTrue(report['builtOnly'], report)
        self.assertEqual(report['message'], f'No Android device connected — built {self.apk}')
        self.adb('one\tdevice\ntwo\tdevice\n')
        report = self.operate('run-android')
        self.assertFalse(report['success'])
        self.assertIn('Several Android devices connected; set ANDROID_SERIAL to one of: one, two', report['error'])
        self.assertNotIn('install', (self.base / 'adb-calls').read_text(encoding='utf-8'))

    def test_android_sdk_selection_manifest_launch_and_logs(self):
        self.fixture()
        adb = self.adb('one\tdevice\ntwo\tdevice\n')
        sdk = self.base / 'sdk/platform-tools'
        sdk.mkdir(parents=True)
        adb.rename(sdk / 'adb')
        self.env['ANDROID_HOME'] = str(sdk.parent)
        self.env['ANDROID_SERIAL'] = 'two'
        manifest = self.project / 'build-android/AndroidManifest.xml'
        manifest.parent.mkdir()
        manifest.write_text('<manifest package="org.custom.app"/>', encoding='utf-8')
        report = self.operate('run-android')
        self.assertTrue(report['success'], report)
        self.assertFalse(report['builtOnly'])
        self.assertIn('LOGCAT', report['output'])
        calls = (self.base / 'adb-calls').read_text(encoding='utf-8').splitlines()
        self.assertTrue(all(line.startswith('-s two ') for line in calls[1:]), calls)
        self.assertIn('-s two shell monkey -p org.custom.app -c android.intent.category.LAUNCHER 1', calls)
        self.assertIn('-s two logcat --pid=123', calls)
        self.assertEqual(report['phases'][-2:], [2, 3])

    def test_android_stop_forces_app_and_logcat(self):
        self.fixture()
        self.adb(logcat="echo READY; while :; do /bin/sleep 1; done")
        report = self.operate('run-android-stop')
        self.assertTrue(report['stopped'], report)
        self.assertFalse(report['success'])
        self.assertIn('-s serial1 shell am force-stop com.trussc.sample',
                      (self.base / 'adb-calls').read_text(encoding='utf-8'))

    def test_android_app_exit_ends_logcat(self):
        self.fixture()
        self.adb(logcat='echo LOGCAT; while :; do /bin/sleep 1; done')
        script = self.commands / 'adb'
        script.write_text(script.read_text(encoding='utf-8').replace("pidof) printf '123\\n'", '''pidof)
                if [ -f "$ADB_CALLS.pid" ]; then exit 1; fi
                : > "$ADB_CALLS.pid"
                printf '123\\n' '''), encoding='utf-8')
        report = self.operate('run-android')
        self.assertTrue(report['success'], report)
        self.assertFalse(report['stopped'])
        self.assertEqual(report['exitCode'], 0)

    def web_fixture(self):
        self.fixture()
        presets = json.loads((self.project / 'CMakePresets.json').read_text(encoding='utf-8'))
        presets['configurePresets'][0]['name'] = 'web'
        presets['configurePresets'][0]['binaryDir'] = '${sourceDir}/build-web'
        presets['buildPresets'] = [{'name': 'web', 'configurePreset': 'web'}]
        (self.project / 'CMakePresets.json').write_text(json.dumps(presets), encoding='utf-8')
        toolchain = self.base / 'emsdk/upstream/emscripten/cmake/Modules/Platform'
        toolchain.mkdir(parents=True)
        (toolchain / 'Emscripten.cmake').touch()
        self.env['EMSDK'] = str(self.base / 'emsdk')
        html = self.project / 'bin/sample.html'
        html.parent.mkdir()
        html.touch()

    def test_web_emrun_and_stop(self):
        self.web_fixture()
        self.script('emrun', 'echo READY; while :; do /bin/sleep 1; done')
        report = self.operate('run-web-stop')
        self.assertTrue(report['stopped'], report)
        self.assertFalse(report['success'])
        self.assertIn('Launching web server for', report['output'])
        self.assertEqual(report['phases'][-2:], [2, 3])

    def test_web_python_fallback_opens_browser(self):
        self.web_fixture()
        self.env['BROWSER_ARGS'] = str(self.base / 'browser-args')
        self.script('open' if sys.platform == 'darwin' else 'xdg-open',
                    'printf "%s" "$1" > "$BROWSER_ARGS"')
        self.script('python3', 'while [ ! -f "$BROWSER_ARGS" ]; do /bin/sleep 0.05; done')
        report = self.operate('run-web')
        self.assertTrue(report['success'], report)
        self.assertIn('emrun not found, using python3 http.server', report['output'])
        url = (self.base / 'browser-args').read_text(encoding='utf-8')
        self.assertEqual(url, 'http://127.0.0.1:8000/sample.html')
        self.assertIn('Open ' + url + ' in your browser.', report['output'])

    def test_apk_package_metadata_precedes_manifest(self):
        self.fixture()
        self.adb()
        manifest = self.project / 'build-android/AndroidManifest.xml'
        manifest.parent.mkdir()
        manifest.write_text('<manifest package="org.manifest.package"/>', encoding='utf-8')
        tools = self.base / 'sdk/build-tools/35.0.0'
        tools.mkdir(parents=True)
        self.env['ANDROID_SDK_ROOT'] = str(self.base / 'sdk')
        for name, body in [('aapt', "printf \"package: name='org.apk.package' versionCode='1'\\n\""),
                           ('aapt2', 'echo org.apk.package')]:
            tool = self.script(name, body).rename(tools / name)
            report = self.operate('run-android')
            self.assertTrue(report['success'], report)
            self.assertIn('shell monkey -p org.apk.package', (self.base / 'adb-calls').read_text(encoding='utf-8'))
            self.assertNotIn('shell monkey -p org.manifest.package', (self.base / 'adb-calls').read_text(encoding='utf-8'))
            tool.unlink()

    def test_web_host_reaches_emrun(self):
        self.web_fixture()
        self.env['SERVER_ARGS'] = str(self.base / 'server-args')
        self.script('emrun', 'printf "%s\\n" "$@" > "$SERVER_ARGS"')
        for host in ('127.0.0.1', '0.0.0.0', '192.0.2.10', '::1'):
            report = self.operate('run-web', '', '', host)
            self.assertTrue(report['success'], report)
            self.assertEqual((self.base / 'server-args').read_text(encoding='utf-8').splitlines(),
                             ['--hostname', host, str(self.project / 'bin/sample.html')])
            if host == '192.0.2.10':
                self.assertIn('Network: http://192.0.2.10:6931/sample.html', report['output'])
            if host in ('127.0.0.1', '::1'):
                self.assertNotIn('Network:', report['output'])

    @unittest.skipUnless(sys.platform == 'darwin', 'iOS builds require macOS')
    def test_ios_build_reports_app_and_xcode_project(self):
        self.fixture()
        presets = json.loads((self.project / 'CMakePresets.json').read_text(encoding='utf-8'))
        presets['configurePresets'][0]['name'] = 'ios'
        presets['configurePresets'][0]['binaryDir'] = '${sourceDir}/xcode-ios'
        presets['buildPresets'] = [{'name': 'ios', 'configurePreset': 'ios'}]
        (self.project / 'CMakePresets.json').write_text(json.dumps(presets), encoding='utf-8')
        xcode = self.project / 'xcode-ios/sample.xcodeproj'
        app = self.project / 'xcode-ios/Release-iphoneos/sample.app'
        xcode.mkdir(parents=True)
        app.mkdir(parents=True)
        native = self.project / "bin/sample.app"
        native.mkdir(parents=True)
        report = self.operate('ios')
        self.assertTrue(report['success'], report)
        self.assertEqual(report['artifact'], str(app))
        self.assertIn(f'Xcode project: {xcode}', report['message'])
        self.assertIn(f'iOS app: {app}', report['output'])
        self.assertNotIn(str(native), report['message'])

    def test_login_environment_recovery_is_silent(self):
        self.fixture()
        sdk = self.base / 'login-sdk/platform-tools'
        sdk.mkdir(parents=True)
        self.adb(devices='').rename(sdk / 'adb')
        self.script('login-shell', f"printf '\\0'; printf '%s\\0' '' '{sdk.parent}' '' '' \"$PATH\"")
        report = self.operate('run-android')
        self.assertTrue(report['builtOnly'], report)
        self.assertIn('No Android device connected', report['message'])
        self.assertNotIn(str(sdk.parent), report['output'])


if __name__ == '__main__':
    unittest.main()
