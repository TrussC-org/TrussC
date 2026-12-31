"""Opt-in Hub integration on an already-running private Xvfb, loopback only.

Set HUB_SDK_DISPLAY=:<high display>, TRUSSCLI to the new binary, and optionally
HUB_SDK_SHOTS to retain screenshots. Run through tcbuild.sh. This reuses the SDK
suite's archive/HTTP fixture and substitutes only at the CMake process boundary.
"""
import importlib.util
import json
import os
import re
from pathlib import Path
import subprocess
import sys
import threading
import time
import unittest

import test_emscripten_sdk as sdk_fixture

CMAKE, ROOT = sdk_fixture.CMAKE, sdk_fixture.ROOT


@unittest.skipUnless(sys.platform == 'linux' and os.environ.get('HUB_SDK_DISPLAY') and os.environ.get('TRUSSCLI')
                     and importlib.util.find_spec('Xlib') and importlib.util.find_spec('PIL'),
                     'requires explicit private display, freshly built CLI, Xlib and Pillow')
class HubSdkDisplayTests(unittest.TestCase):
    def wait_for(self, condition):
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline:
            value = condition()
            if value:
                return value
            if self.process.poll() is not None:
                self.fail(self.transcript())
            time.sleep(.05)
        self.fail('Hub condition not reached:\n' + self.transcript())

    def valid_sdk(self):
        marker = self.fixture.destination / '.installed.json'
        return json.loads(marker.read_text(encoding='utf-8')) == {
            'version': self.fixture.pin['version'], 'host': self.fixture.host}

    def transcript(self):
        return self.log_path.read_text(encoding='utf-8', errors='replace')

    def setUp(self):
        from Xlib import display
        # Reuse the same no-download archive bytes, manifest and HTTP server.
        self.fixture = sdk_fixture.InstallerTests()
        self.fixture.setUp()
        artifacts = self.fixture.pin['platforms'].pop(sdk_fixture.HOST)
        self.fixture.host = 'linux-arm64' if os.uname().machine in ('arm64', 'aarch64') else sdk_fixture.HOST
        self.fixture.pin['platforms'][self.fixture.host] = artifacts
        self.addCleanup(self.fixture.doCleanups)
        self.base = self.fixture.base
        self.home = self.base / 'home'
        self.home.mkdir()
        self.fixture.cache = self.home / ".trussc"
        self.bin = self.base / 'bin'
        self.bin.mkdir()
        self.project = self.base / 'WebFixture'
        (self.project / 'src').mkdir(parents=True)
        (self.project / 'addons.make').write_text('', encoding='utf-8')
        (self.project / 'src/main.cpp').write_text('int main() { return 0; }\n', encoding='utf-8')
        (self.project / 'CMakeLists.txt').write_text(
            'cmake_minimum_required(VERSION 3.20)\nproject(WebFixture NONE)\n# TRUSSC_DIR fixture\n', encoding='utf-8')
        presets = [{'name': name, 'generator': 'Unix Makefiles',
                    'binaryDir': '${sourceDir}/build-' + name,
                    'cacheVariables': {'TRUSSC_DIR': str(ROOT / 'core')}} for name in ('linux', 'web')]
        presets[1]['toolchainFile'] = '$env{EMSDK}/upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake'
        (self.project / 'CMakePresets.json').write_text(json.dumps({
            'version': 6, 'configurePresets': presets,
            'buildPresets': [{'name': n, 'configurePreset': n} for n in ('linux', 'web')]}), encoding='utf-8')
        script = self.fixture.script()
        # Hold a real installer STATUS boundary for an unpack screenshot, without
        # inflating the tiny fake SDK or adding production test hooks.
        self.unpack_release = self.base / 'release-unpack'
        worker = script.read_text(encoding='utf-8')
        script = self.base / 'hub-install.cmake'
        script.write_text(worker.replace(
            '    set(tree "${scratch}/${kind}-unpacked")',
            '    while(kind STREQUAL "node" AND NOT EXISTS "' + str(self.unpack_release) + '")\n'
            '        execute_process(COMMAND "${CMAKE_COMMAND}" -E sleep 0.1)\n'
            '    endwhile()\n    set(tree "${scratch}/${kind}-unpacked")'), encoding='utf-8')
        self.unpack_release.touch()
        manifest = json.dumps(self.fixture.pin)
        shim = self.bin / 'cmake'
        shim.write_text(f'''#!{sys.executable}
import json, os, sys
from pathlib import Path
args = sys.argv[1:]
if any(a.startswith('-Dcommand=') for a in args):
    args = ['-Dmanifest=' + {manifest!r} if a.startswith('-Dmanifest=') else a for a in args]
    args[-1] = {str(script)!r}
    os.execv({CMAKE!r}, [{CMAKE!r}, *args])
with Path({str(self.base / 'build-calls')!r}).open('a', encoding='utf-8') as out:
    out.write(json.dumps(args) + '\\n')
if '--build' in args:
    target = Path({str(self.project / 'bin/WebFixture.html')!r})
    target.parent.mkdir(exist_ok=True)
    target.write_text('<html>fixture</html>', encoding='utf-8')
    print('[100%] Built target WebFixture')
else:
    print('-- Configuring done')
''', encoding='utf-8')
        shim.chmod(0o755)
        (self.bin / 'python3').symlink_to(sys.executable)
        emrun = self.bin / 'emrun'
        emrun.write_text(f'#!{sys.executable}\nimport signal\nprint("fixture-serving", flush=True)\nsignal.pause()\n', encoding='utf-8')
        emrun.chmod(0o755)
        self.env = dict(os.environ, HOME=str(self.home), EMSDK='',
                        TRUSSC_CACHE_DIR=str(self.fixture.cache), TRUSSC_DIR=str(ROOT),
                        DISPLAY=os.environ['HUB_SDK_DISPLAY'], PATH=str(self.bin) + ':/usr/bin:/bin',
                        __EGL_VENDOR_LIBRARY_FILENAMES='/usr/share/glvnd/egl_vendor.d/50_mesa.json',
                        LIBGL_ALWAYS_SOFTWARE='1')
        self.display = display.Display(self.env['DISPLAY'])
        self.addCleanup(self.display.close)
        self.log_path = self.base / 'hub.log'
        self.process = None
        self.launch()
        self.addCleanup(self.shutdown)

    def launch(self):
        self.log_file = self.log_path.open('w', encoding='utf-8')
        self.process = subprocess.Popen([os.environ['TRUSSCLI'], '--hub-open', str(self.project)],
                                        env=self.env, stdout=self.log_file, stderr=subprocess.STDOUT)
        def find_window():
            for window in self.display.screen().root.query_tree().children:
                if window.get_wm_name() == 'TrussC Hub':
                    return window
        self.window = self.wait_for(find_window)
        # A stable opening frame can precede the asynchronous project load.
        # Wait for the fixture's enabled yellow Web action before clicking it.
        def project_ready():
            pixel = self.stable_image().getpixel((30, 246))
            return pixel[0] > 180 and pixel[1] > 140 and pixel[2] < 160
        self.wait_for(project_ready)

    def shutdown(self):
        from Xlib import X
        from Xlib.protocol.event import ClientMessage
        if self.process and self.process.poll() is None:
            self.window.send_event(ClientMessage(window=self.window,
                client_type=self.display.intern_atom('WM_PROTOCOLS'),
                data=(32, [self.display.intern_atom('WM_DELETE_WINDOW'), X.CurrentTime, 0, 0, 0])), event_mask=0)
            self.display.sync()
            try:
                self.process.wait(timeout=30)
            except subprocess.TimeoutExpired:
                self.process.terminate()  # exact process only
                self.process.wait(timeout=10)
                raise
        self.log_file.close()

    def click(self, x, y):
        from Xlib import X
        from Xlib.ext import xtest
        self.window.set_input_focus(X.RevertToParent, X.CurrentTime)
        xtest.fake_input(self.display, X.MotionNotify, x=x, y=y)
        xtest.fake_input(self.display, X.ButtonPress, 1)
        xtest.fake_input(self.display, X.ButtonRelease, 1)
        # Keep pointer hover out of pixel comparisons.
        xtest.fake_input(self.display, X.MotionNotify, x=600, y=800)
        self.display.sync()

    def stable_image(self):
        from PIL import ImageGrab
        last = None
        repeats = 0
        def stable():
            nonlocal last, repeats
            size = self.window.get_geometry()
            image = ImageGrab.grab(xdisplay=self.env['DISPLAY']).crop((0, 0, size.width, size.height))
            repeats = repeats + 1 if last is not None and last.tobytes() == image.tobytes() else 0
            last = image
            return image if repeats >= 3 else None
        return self.wait_for(stable)

    def shot(self, name):
        image = self.stable_image()
        if os.environ.get('HUB_SDK_SHOTS'):
            dest = Path(os.environ['HUB_SDK_SHOTS'])
            dest.mkdir(parents=True, exist_ok=True)
            image.save(dest / (os.environ.get('HUB_SDK_SHOT_PREFIX', '') + name + '.png'))
        return image

    def dialog_click(self, approve):
        image = self.stable_image()
        # Find the modal's bottom along its empty right column, so path wrapping
        # and font metrics do not fix the button row to an absolute Y coordinate.
        x, y = image.width - 20, image.height // 2
        color = image.getpixel((x, y))
        while y < image.height and image.getpixel((x, y)) == color:
            y += 1
        self.assertLess(y, image.height)
        self.click(60 if approve else 145, y - 21)

    def assert_dialog_frame(self, image, name=None):
        # Find two nested, one-pixel horizontal rules, then check every pixel
        # around a corner. This rejects AA fringes, thick lines and joined gaps.
        source = (ROOT / 'tools/trusscli/src/hub/Theme.h').read_text(encoding='utf-8')
        gap = int(re.search(r'dialogFrameGap = (\d+)', source)[1])
        step = gap + 1
        ink, background = (235, 242, 250), (24, 46, 79)
        rows = {}
        for y in range(image.height):
            runs = []
            start = None
            for x in range(image.width + 1):
                if x < image.width and image.getpixel((x, y)) == ink:
                    if start is None:
                        start = x
                elif start is not None:
                    runs.append((start, x - 1))
                    start = None
            if runs:
                a, b = max(runs, key=lambda run: run[1] - run[0])
                if b - a > 100:
                    rows[y] = (a, b)
        pairs = [(y, a, b) for y, (a, b) in rows.items()
                 if rows.get(y + step) == (a + step, b - step)]
        self.assertTrue(pairs, 'missing nested one-pixel dialog outlines')
        y, x, right = pairs[0]
        for dy in range(step + 8):
            for dx in range(step + 8):
                border = dx == 0 or dy == 0 or (dx >= step and dy >= step and (dx == step or dy == step))
                self.assertEqual(image.getpixel((x + dx, y + dy)), ink if border else background,
                                 f'corner pixel {dx}, {dy}')
        # Empty right edge must have the same two outlines and clear gap.
        for dx in range(step + 1):
            self.assertEqual(image.getpixel((right - dx, y + step + 10)),
                             ink if dx in (0, step) else background)
        if name and os.environ.get('HUB_SDK_SHOTS'):
            dest = Path(os.environ['HUB_SDK_SHOTS'])
            image.save(dest / f'v5-{name}-gap{gap}.png')
            if name == 'frame':
                from PIL import Image
                image.crop((x, y, x + 24, y + 24)).resize((72, 72), Image.Resampling.NEAREST).save(
                    dest / f'v5-corner-gap{gap}.png')

    def test_existing_setup_popup_frame(self):
        self.click(362, 209)
        self.assert_dialog_frame(self.shot('setup-popup'), 'other')

    def test_large_text_dialog_frame(self):
        self.click(302, 20)  # Actual AA text-size toggle.
        image = self.stable_image()
        # Locate the second yellow run action after the enlarged text reflows.
        bands = []
        for y in range(50, image.height):
            r, g, b = image.getpixel((60, y))
            if r > 180 and g > 140 and b < 160:
                if not bands or y > bands[-1][-1] + 1:
                    bands.append([])
                bands[-1].append(y)
        self.assertGreaterEqual(len(bands), 2)
        self.click(60, bands[1][len(bands[1]) // 2])
        self.assert_dialog_frame(self.shot('large-text-dialog'))
        # Escape uses the dialog's existing Cancel path, independent of reflow.
        from Xlib import X, XK
        from Xlib.ext import xtest
        key = self.display.keysym_to_keycode(XK.string_to_keysym('Escape'))
        xtest.fake_input(self.display, X.KeyPress, key)
        xtest.fake_input(self.display, X.KeyRelease, key)
        self.display.sync()
        self.wait_for(lambda: 'Download canceled.' in self.transcript())
        self.assertFalse(self.fixture.requests)

    def assert_waiting_bar_width(self, image):
        # The build card sits above the modal. Its empty progress outline must
        # span the card's content width, even while modal dimming is applied.
        # Scan through the 10 px bar below the headline; a spinner's vertical
        # stroke (the previous regression) cannot satisfy this width check.
        left, right = 24, image.width - 24
        background = image.getpixel((left, 84))
        widths = []
        for y in range(88, 106):
            columns = [x for x in range(left, right)
                       if image.getpixel((x, y)) != background]
            widths.append(columns[-1] - columns[0] + 1 if columns else 0)
        self.assertGreaterEqual(max(widths), right - left - 2,
                                'waiting progress bar must span the build card')

    def test_first_build_consent_progress_cancel_and_reuse(self):
        before = self.shot('web-no-sdk')
        self.assertNotIn('Emscripten', self.transcript())
        # Compare the complete UI in one renderer context: font-atlas packing
        # can shift a few antialiasing pixels between separate processes.
        self.fixture.install()
        self.assertTrue(self.valid_sdk())
        installed = self.shot('web-with-sdk')
        self.assertEqual(before.tobytes(), installed.tobytes())
        self.fixture.finish(self.fixture.child('remove'))
        self.fixture.requests.clear()
        # A previously configured SDK has been removed from the cache.
        build = self.project / 'build-web'
        build.mkdir(exist_ok=True)
        (build / 'CMakeCache.txt').write_text('CMAKE_TOOLCHAIN_FILE:FILEPATH=' +
            str(self.fixture.destination / 'upstream/emscripten/cmake/Modules/Platform/Emscripten.cmake') +
            '\nCMAKE_CXX_COMPILER:FILEPATH=/removed/em++\n', encoding='utf-8')
        stale = build / 'stale-compiler-marker'
        stale.touch()
        self.click(95, 246)  # RUN Web
        image = self.shot('download-dialog')
        self.assert_waiting_bar_width(image)
        self.assert_dialog_frame(image, 'frame')
        self.dialog_click(False)
        self.wait_for(lambda: 'Download canceled.' in self.transcript())
        declined = self.shot('after-cancel')
        self.assertEqual(before.tobytes(), declined.tobytes())
        self.assertFalse(self.fixture.requests)
        self.assertFalse(self.fixture.destination.exists())
        self.assertFalse((self.fixture.cache / ".emsdk-archives").exists())

        # Hold the loopback response halfway through its body. This exercises
        # real CMake percent output at a deterministic cancellation boundary.
        owner = self.fixture
        released = threading.Event()
        transfer_started = threading.Event()
        original_handler = owner.server.RequestHandlerClass

        class HeldTransfer(original_handler):
            def do_GET(self):
                if self.path != '/sdk' or released.is_set():
                    return super().do_GET()
                owner.requests.append(self.path)
                payload = owner.payloads[self.path]
                self.send_response(200)
                self.send_header('Content-Length', str(len(payload)))
                self.end_headers()
                split = len(payload) // 2
                try:
                    self.wfile.write(payload[:split])
                    self.wfile.flush()
                    transfer_started.set()
                    if released.wait(20):
                        self.wfile.write(payload[split:])
                except (BrokenPipeError, ConnectionResetError):
                    pass

        owner.server.RequestHandlerClass = HeldTransfer
        self.addCleanup(released.set)
        self.click(95, 246)
        image = self.shot('download-dialog')
        self.assert_waiting_bar_width(image)
        self.assert_dialog_frame(image, 'frame')
        self.dialog_click(True)
        self.wait_for(transfer_started.is_set)
        self.wait_for(lambda: "[download " in self.transcript())
        self.shot('download-progress')
        self.click(60, 145)  # STOP in the build card
        self.wait_for(lambda: self.transcript().count('Download canceled.') == 2)
        cancelled = self.shot('after-stop')
        self.assertEqual(before.tobytes(), cancelled.tobytes())
        self.assertFalse(self.fixture.destination.exists())
        self.assertFalse(list((self.fixture.cache / 'emsdk').glob('.*-*/')))
        self.assertNotIn('Error:', self.transcript())
        self.assertNotIn('Emscripten not found', self.transcript())
        released.set()

        # Retry through the same production acquisition/consent/build path.
        self.unpack_release.unlink()
        self.click(95, 246)
        self.shot('retry-dialog')
        self.dialog_click(True)
        self.wait_for(lambda: 'Unpacking Emscripten SDK (2 of 2)' in self.transcript())
        image = self.shot('unpack-progress')
        # One of two archives is complete; extraction itself has no percent.
        # A filled half bar distinguishes archive-count progress from the old 0%.
        pixels = image.convert('RGB')
        accent = pixels.getpixel((50, 94))
        background = pixels.getpixel((300, 94))
        self.assertNotEqual(accent, background)
        for y in range(92, 97):
            filled = [x for x in range(25, 374) if pixels.getpixel((x, y)) == accent]
            self.assertAlmostEqual(len(filled), 175, delta=2)
            self.assertEqual(filled, list(range(25, 25 + len(filled))))

        self.unpack_release.touch()
        self.wait_for(lambda: 'fixture-serving' in self.transcript())
        self.shot('build-continued')
        self.assertFalse(stale.exists())
        self.click(60, 102)
        self.wait_for(lambda: 'Stopped.' in self.transcript())
        self.assertNotIn('Exit code:', self.transcript())
        self.assertTrue(self.valid_sdk())
        calls = [json.loads(line) for line in (self.base / 'build-calls').read_text(encoding='utf-8').splitlines()]
        self.assertTrue(any('--build' in call for call in calls), calls)
        self.assertTrue(any(any(arg.startswith('-DCMAKE_TOOLCHAIN_FILE=') for arg in call) for call in calls), calls)
        self.shutdown()
        self.launch()
        installed = self.shot('web-with-sdk-after-restart')
        self.assertEqual(before.crop((20, 182, 380, 299)).tobytes(),
                         installed.crop((20, 182, 380, 299)).tobytes())
        previous_requests = list(self.fixture.requests)
        self.click(95, 246)
        self.wait_for(lambda: 'fixture-serving' in self.transcript())
        self.assertEqual(self.fixture.requests, previous_requests)
        self.assertNotIn('download was not approved', self.transcript())

    def test_long_location_dialog(self):
        self.shutdown()
        self.env['TRUSSC_CACHE_DIR'] = str(self.home / '.trussc' /
            ('relocated-sdk-cache-日本語-' * 6))
        self.launch()
        self.click(95, 246)
        image = self.shot('download-dialog-long-location')
        self.assert_waiting_bar_width(image)
        self.assert_dialog_frame(image)
        self.dialog_click(False)
        self.wait_for(lambda: 'Download canceled.' in self.transcript())
        self.assertNotIn('Error:', self.transcript())
        self.assertNotIn('Emscripten not found', self.transcript())
        self.assertFalse(self.fixture.requests)
