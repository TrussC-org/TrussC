#!/usr/bin/env python3
"""Run two resource soaks; Linux CI owns a private software display."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'examples'))
from build_all import find_test_binary  # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--headless', action='store_true')
    args = parser.parse_args()
    platform = 'windows' if sys.platform == 'win32' else 'macos' if sys.platform == 'darwin' else 'linux'
    binary = find_test_binary(str(ROOT / 'core/tests/allCoreTests'), {'os': platform})
    if not binary:
        parser.error('Build allCoreTests before running the soak')
    command = [binary, 'soakTest', '--rounds', '200']
    env = os.environ.copy()
    server = None
    started = time.monotonic()
    # Keep CPU coverage cheap on the existing macOS/Windows matrix. The bundled
    # HAP movie targets FFmpeg on Linux, not their native video codecs.
    with tempfile.TemporaryFile(mode='w+') as server_log:
        try:
            if platform == 'linux' and not args.headless:
                display = ':197'
                socket = Path('/tmp/.X11-unix/X197')
                if socket.exists() or Path('/tmp/.X197-lock').exists():
                    raise RuntimeError('Private soak display :197 is already occupied')
                env['DISPLAY'] = display
                env['LIBGL_ALWAYS_SOFTWARE'] = '1'
                env['__EGL_VENDOR_LIBRARY_FILENAMES'] = '/usr/share/glvnd/egl_vendor.d/50_mesa.json'
                server = subprocess.Popen(
                    ['Xvfb', display, '-screen', '0', '1280x720x24', '-nolisten', 'tcp'],
                    stdout=server_log, stderr=subprocess.STDOUT, env=env)
                deadline = time.monotonic() + 10
                while not socket.exists():
                    if server.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError('Private soak display did not become ready')
                    time.sleep(0.05)
                command.append('--display')
            print('RUN', ' '.join(command), flush=True)
            # A hang is a failed test, never a timing assertion on an operation.
            result = subprocess.run(command, cwd=ROOT, env=env,
                                    timeout=max(1, 170 - (time.monotonic() - started)))
            print(f'Soak elapsed (informational): {time.monotonic() - started:.3f}s', flush=True)
            return result.returncode
        finally:
            if server is not None:
                if server.poll() is None:
                    server.terminate()
                    try:
                        server.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        server.kill()
                        server.wait()
                server_log.seek(0)
                print(server_log.read(), end='')


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, RuntimeError, subprocess.TimeoutExpired) as error:
        sys.exit(str(error))
