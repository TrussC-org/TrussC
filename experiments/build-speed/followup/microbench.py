#!/usr/bin/env python3
"""Paired runtime medians, >=5 samples, only after all validation builds."""
import importlib.util, json, statistics, os
from pathlib import Path
spec=importlib.util.spec_from_file_location('paired',Path(__file__).with_name('measure.py'))
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
try:
 allowed=sorted(os.sched_getaffinity(0))
 os.sched_setaffinity(0,{allowed[0]})
 affinity_note='Pinned benchmark driver and children to the first allowed CPU.'
except (AttributeError,OSError) as error:
 affinity_note='Affinity unavailable: '+str(error)
affinity=sorted(os.sched_getaffinity(0)) if hasattr(os,'sched_getaffinity') else []
rows=[]
for label in ('a','b','c','f'):
 for kind,count in [('node',500000),('json',5000000)]:
  for i in range(7):
   for arm in ('base',label):
    exe=m.WORK/f'bs-bin/{arm}/microbench'
    command=[str(exe),str(count),kind]
    _,output=m.run(command)
    row=dict(affinity=affinity,affinity_note=affinity_note,experiment=label,variant=arm,kind=kind,index=i,count=count,load=m.load(),seconds=float(output.split()[0]),output=output,command=command)
    payload=output.split(maxsplit=1)[1]
    previous=[r for r in rows if r['kind']==kind]
    if previous: assert payload==previous[0]['output'].split(maxsplit=1)[1], (arm,kind,output)
    rows.append(row);m.save(m.EVIDENCE/'microbench.json',rows)
  print(label,kind,[(arm,statistics.median(r['seconds'] for r in rows if r['experiment']==label and r['variant']==arm and r['kind']==kind)) for arm in ('base',label)],flush=True)
