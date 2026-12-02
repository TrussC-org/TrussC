#!/usr/bin/env python3
"""Render measured paired medians. No builds or shell execution."""
import json, statistics
from pathlib import Path
root=Path(__file__).resolve().parents[3];e=root/'experiments/build-speed/followup'

def med(rows,key):return statistics.median(r[key] for r in rows)
def change(a,b,fmt):return f'{fmt(a)} → {fmt(b)} ({(b/a-1)*100:+.1f}%)'
def cell(name,compiler):
 rows=json.loads((e/f'm1-{name}.json').read_text());out=[]
 for title,mode,key,fmt in [('full','full','seconds',lambda v:f'{v:.3f}s'),('syntax','syntax','seconds',lambda v:f'{v:.3f}s'),('object','full','object_bytes',lambda v:f'{int(v):,}B'),('symbols','full','defined_symbols',lambda v:str(int(v)))]:
  arms=[[r for r in rows if r['compiler']==compiler and r['variant']==arm and r['mode']==mode] for arm in ('base',name)]
  out.append(title+': '+change(med(arms[0],key),med(arms[1],key),fmt))
 return '<br>'.join(out)

def m3cell(name):
 p=e/f'm3-{name}.json'
 if not p.exists():return 'N/A: API-breaking M1-only trial' if name=='d' else 'NOT MEASURED'
 rows=json.loads(p.read_text());arms=[[r for r in rows if r['variant']==a] for a in ('base',name)]
 return change(med(arms[0],'seconds'),med(arms[1],'seconds'),lambda v:f'{v:.2f}s')

if __name__=='__main__':
 downsides={'a':'No layout/signature change; new constant-expression use; rebuild modules.','b':'New required host symbols; cold call boundaries; Node churn/JSON benchmark below.','c':'Internal declaration/include cleanup; umbrella still needs both headers.','d':'Removes public JSON and dependent MCP surfaces; never ship.','f':'Combined ownership/linkage changes from b; benchmark and reload limitations below.'}
 lines=['| Experiment | M1 GCC 13 (base → experiment, delta) | M1 clang 18 | M3 GCC 13 configure + clean core, -j8 | Downsides |','| --- | --- | --- | --- | --- |']
 for name in ('a','b','c','d','f'):
  lines.append(f'| {name} | {cell(name,"g++-13")} | {cell(name,"clang++-18")} | {m3cell(name)} | {downsides[name]} |')
 (e/'table.md').write_text('\n'.join(lines)+'\n')
 print('\n'.join(lines))
