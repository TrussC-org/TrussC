#!/usr/bin/env python3
"""Measure-only per-header parse-elision upper bounds using a header PCH.
The 'without parsing' arm still imports identical declarations. Not a proposal
for header removal. PCH creation is excluded; preprocessing order is equal in
both arms. No product or standard/vendor headers are edited.
Run through tcbuild.sh.
"""
import argparse, importlib.util, json, subprocess
from pathlib import Path
spec=importlib.util.spec_from_file_location('paired',Path(__file__).with_name('measure.py'))
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
w=m.WORK/'bs-header-cost';w.mkdir(exist_ok=True)
source=w/'m1.cpp';source.write_text('#include <TrussC.h>\n')
parser=argparse.ArgumentParser()
parser.add_argument('--headers',nargs='+',default=['chrono','format','ranges','random','filesystem','thread'])
parser.add_argument('--output',default='header-cost.json')
args=parser.parse_args()
rows=[]
for header in args.headers:
 h=w/'preparse.h';h.write_text(f'#include <{header}>\n')
 opts=m.flags(m.WORK/'bs-base');pch=Path(str(h)+'.gch')
 creation,_=m.run(['g++-13',*opts,'-x','c++-header',str(h),'-o',str(pch)])
 for i in range(3):
  for arm in ('parse','preparsed'):
   hidden=w/'hidden.gch'
   if arm=='parse':pch.rename(hidden)
   for mode in ('full','syntax'):
    cmd=['g++-13',*opts,'-include',str(h),'-Werror=invalid-pch',*(['-c','-o',str(w/'m1.o')] if mode=='full' else ['-fsyntax-only']),str(source)]
    row=dict(header=header,index=i,arm=arm,mode=mode,load=m.load(),command=cmd,pch_creation_seconds=creation)
    row['seconds'],_=m.run(cmd)
    rows.append(row);m.save(m.EVIDENCE/args.output,rows)
    print(header,i,arm,mode,round(row['seconds'],3),flush=True)
   if arm=='parse':hidden.rename(pch)
 pch.unlink()
