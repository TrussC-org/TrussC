#!/usr/bin/env python3
"""Reconstruct isolated experiment trees from final independent patches.
Run after archiving HEAD into .verification/bs-base and measuring header costs.
Destination trees must not exist. Does not edit the working product sources.
"""
from pathlib import Path
import json, shutil, subprocess
r=Path(__file__).resolve().parents[3];w=r/'.verification'
rows=json.loads((r/'experiments/build-speed/followup/header-cost.json').read_text())
assert len(rows)>=5*3*2*2
assert {'chrono','ranges','random','filesystem','thread'} <= {row['header'] for row in rows}
for name in ('a-colors','b-out-of-line','c-std-headers'):
 subprocess.run(['git','apply','--check',str(r/f'experiments/build-speed/patches/{name}.patch')],cwd=(w/'bs-base').resolve(),check=True)
for label,names in [('a',['a-colors']),('b',['b-out-of-line']),('c',['c-std-headers']),('f',['a-colors','b-out-of-line','c-std-headers'])]:
 tree=w/f'bs-{label}';shutil.copytree(w/'bs-base',tree,symlinks=True)
 for name in names:
  p=r/f'experiments/build-speed/patches/{name}.patch'
  subprocess.run(['git','apply','--check',str(p)],cwd=tree.resolve(),check=True)
  subprocess.run(['git','apply',str(p)],cwd=tree.resolve(),check=True)
print('Independent and sequential patch checks passed')
