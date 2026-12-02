#!/usr/bin/env python3
"""Verify retained patches/evidence before deleting this run's scratch trees."""
from pathlib import Path
import ast
import hashlib
import json
import subprocess

root = Path(__file__).resolve().parents[3]
out = root / 'experiments/build-speed/followup'
patches = root / 'experiments/build-speed/patches'
checks = json.loads((out / 'patch-check.json').read_text())
for row in checks:
    if 'patch' in row:
        patch = patches / row['patch']
        assert hashlib.sha256(patch.read_bytes()).hexdigest() == row['sha256']
        subprocess.run(['git', 'apply', '--check', str(patch)],
                       cwd=(root / '.verification/bs-base').resolve(), check=True)
    else:
        for name in row['exact_source_identity']:
            assert (root / name).read_bytes() == (root / '.verification/bs-f' / name).read_bytes(), name
for path in (root / 'experiments/build-speed').rglob('*.py'):
    ast.parse(path.read_text(), filename=str(path))
subprocess.run(['git', 'diff', '--check'], cwd=root, check=True)
subprocess.run(['python3', '.github/scripts/check_header_state.py'], cwd=root, check=True)
head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=root, text=True).strip()
assert head == '9db2e0ec7b8b5e3e78f594ef1b13f988524de8d8'
binary = root / 'core/tools/sokol-shdc/sokol-shdc'
assert hashlib.sha256(binary.read_bytes()).hexdigest() == 'f1a5b91e55696d4e4f615b5d1cf524ac2636fc9a052dac6d568d448e2af86b39'
groups = {}
for label in ('a', 'b', 'c', 'd', 'f'):
    rows = json.loads((out / f'm1-{label}.json').read_text())
    groups[label] = [{k: row[k] for k in ('compiler', 'variant', 'index', 'groups')}
                     for row in rows if row['mode'] == 'full' and row['index'] == 0]
(out / 'symbol-groups.json').write_text(json.dumps(groups, indent=2) + '\n')
(out / 'final-verification.json').write_text(json.dumps({
    'head': head, 'patch_hashes_match': True, 'independent_patch_checks': True,
    'combined_source_identity': True, 'python_syntax': True,
    'diff_check': True, 'header_state': True, 'shader_compiler_hash': True,
}, indent=2) + '\n')
print('Final patch/source, evidence syntax, header-state and SHA checks passed.')
