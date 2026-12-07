"""Fail before an isolated Linux core configure can acquire shader tools online."""
import hashlib
from pathlib import Path
import re


def preflight_shdc(root):
    root = Path(root)
    shdc = root / 'core/tools/sokol-shdc/sokol-shdc'
    recipe = (root / 'core/cmake/trussc_shaders.cmake').read_text(encoding='utf-8')
    pin = re.search(r'_TC_SOKOL_SHDC_SHA256_linux "([a-f0-9]+)"', recipe)[1]
    if not shdc.is_file() or hashlib.sha256(shdc.read_bytes()).hexdigest() != pin:
        raise RuntimeError(f'Offline prerequisite: pinned shdc missing or hash mismatch: {shdc}; stopped before configure could download it')
