#!/usr/bin/env python3
"""Check composited page pixels with the existing loopback-only Chrome harness.

Requires locally installed Chrome and Pillow; no downloads or build steps.
NETWORK=1 python3 core/tests/transparentWindow/run.py --build-dir .build/transparent-wgpu --output-dir issue-1738-logs/wgpu
Repeat with the GLES3 build directory. Both transparent and opaque defaults run.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
from PIL import PngImagePlugin

args = argparse.ArgumentParser()
args.add_argument('--build-dir', type=Path, required=True)
args.add_argument('--output-dir', type=Path, required=True)
args.add_argument('--chrome', default='/usr/bin/google-chrome',
                  help='Chrome executable passed to the browser harness')
args.add_argument('--adapter', choices=('swiftshader', 'default'), default='swiftshader',
                  help='Use default for later hardware device checks')
options = args.parse_args()
if os.environ.get('NETWORK') != '1':
    raise SystemExit('Set NETWORK=1 to allow the loopback browser test')
options.output_dir.mkdir(parents=True, exist_ok=True)
harness = Path(__file__).resolve().parents[1] / 'webgpuUniformGrowth/run.py'
for opaque in (False, True):
    page = 'index.html?opaque' if opaque else 'index.html'
    screenshot = options.output_dir / ('opaque.png' if opaque else 'transparent.png')
    subprocess.run([sys.executable, str(harness), '--build-dir', str(options.build_dir.resolve()),
                    '--profile-dir', str(options.build_dir.resolve()), '--chrome', options.chrome, '--adapter', options.adapter, '--page', page,
                    '--screenshot', str(screenshot.resolve())], check=True)
    with open(screenshot, 'rb') as png:
        image = PngImagePlugin.PngImageFile(png).convert('RGB')
    pixels = [image.getpixel((x, 16)) for x in (16, 48, 80)]
    expected = [(0, 0, 0), (255, 0, 0), (128, 0, 0)] if opaque else [(20, 80, 160), (255, 0, 0), (138, 40, 80)]
    passed = all(abs(actual - target) <= 2 for pixel, reference in zip(pixels, expected)
                 for actual, target in zip(pixel, reference))
    result = dict(opaque=opaque, pixels=pixels, expected=expected, passed=passed)
    (options.output_dir / ('opaque.json' if opaque else 'transparent.json')).write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print(('PASS' if passed else 'FAIL') + ' composited page ' + json.dumps(result), flush=True)
    if not passed:
        raise SystemExit(1)
