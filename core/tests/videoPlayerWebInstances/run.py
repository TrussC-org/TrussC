#!/usr/bin/env python3
"""Run the built allCoreTests Web page on loopback using the shared Chrome harness.

Pass --build-dir, --chrome or --timeout as needed. On Linux, supply a private
high-numbered Xvfb DISPLAY when a display server is required.
"""
import importlib.util
from pathlib import Path
import sys

tests = Path(__file__).resolve().parent.parent
spec = importlib.util.spec_from_file_location('web_harness', tests / 'webgpuUniformGrowth/run.py')
harness = importlib.util.module_from_spec(spec)
spec.loader.exec_module(harness)
sys.argv[1:1] = [
    '--build-dir', str(tests / 'allCoreTests/bin'),
    '--page', 'allCoreTests.html?arg=videoPlayerWebInstances',
    '--ready', 'window.tcCoreTestVerdict',
]
if __name__ == '__main__':
    raise SystemExit(harness.main(allow_device_destruction=True))
