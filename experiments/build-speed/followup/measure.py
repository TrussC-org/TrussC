#!/usr/bin/env python3
"""Follow-up paired M1/M3 measurements. Run ONLY through tcbuild.sh.
No ccache, PCH, downloads or tracing in timed M1; original RelWithDebInfo flags.
"""
import argparse, importlib.util, json, os, shlex, shutil, statistics, subprocess, time
from pathlib import Path
ROOT = Path(__file__).resolve().parents[3]
EVIDENCE = ROOT/'experiments/build-speed/followup'
WORK = ROOT/'.verification'
spec=importlib.util.spec_from_file_location('profile_measure', ROOT/'experiments/build-speed/profile/measure.py')
profile=importlib.util.module_from_spec(spec); spec.loader.exec_module(profile)

def run(command, log=None, cwd=ROOT):
    start=time.monotonic()
    p=subprocess.run(list(map(str,command)),cwd=cwd,text=True,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    elapsed=time.monotonic()-start
    if log: Path(log).write_text(p.stdout)
    if p.returncode: raise RuntimeError(f'{command}\n{p.stdout[-12000:]}')
    return elapsed,p.stdout

def flags(tree):
    db=json.loads((WORK/'bs-config/compile_commands.json').read_text())
    entry=next(e for e in db if e['file'].endswith('/tcGlobal.cpp'))
    command=shlex.split(entry['command']); out=[]; skip=False
    for arg in command[1:]:
        if skip: skip=False; continue
        if arg=='-o': skip=True; continue
        if arg in ('-c',entry['file']): continue
        out.append(arg.replace(str(WORK/'bs-base/core'),str(tree/'core')))
    return out

def load(): return subprocess.check_output(['uptime'],text=True).strip()
def save(path,obj): Path(path).write_text(json.dumps(obj,indent=2)+'\n')

def m1(variants, pin=False):
    if pin:
        allowed=sorted(os.sched_getaffinity(0))
        os.sched_setaffinity(0,{allowed[0]})
    affinity=sorted(os.sched_getaffinity(0))
    print('M1 affinity',affinity,'pin_requested',pin,flush=True)
    scratch=WORK/'bs-m1'; scratch.mkdir(exist_ok=True)
    source=scratch/'m1.cpp'; source.write_text('#include <TrussC.h>\n')
    for label in variants:
        dest=EVIDENCE/f'm1-{label}.json'; rows=[]
        for compiler in ('g++-13','clang++-18'):
            for i in range(3):
                for name in ('base',label):
                    tree=WORK/f'bs-{name}'; opts=flags(tree)
                    for mode in ('full','syntax'):
                        obj=scratch/'m1.o'
                        cmd=[compiler,*opts, *(['-c','-o',str(obj)] if mode=='full' else ['-fsyntax-only']),str(source)]
                        row=dict(variant=name,compiler=compiler,mode=mode,index=i,load=load(),command=cmd,affinity=affinity,pin_requested=pin)
                        row['seconds'],_=run(cmd)
                        if mode=='full':
                            row['object_bytes']=obj.stat().st_size
                            row['groups']=profile.inventory(obj)
                            row['sized_symbols']=sum(v['count'] for v in row['groups'].values())
                            row['defined_symbols']=len(subprocess.check_output(['nm','--defined-only',str(obj)],text=True).splitlines())
                        rows.append(row); save(dest,rows)
                        print(label,compiler,i,name,mode,round(row['seconds'],3),flush=True)

def m3(variants):
    for label in variants:
        dest=EVIDENCE/f'm3-{label}.json'; rows=[]
        for i in range(2):
            for name in ('base',label):
                tree=WORK/f'bs-{name}'; build=WORK/'bs-clean'
                if build.exists(): shutil.rmtree(build)
                row=dict(variant=name,index=i,load=load())
                cmd=['cmake','-S',str(tree/'core'),'-B',str(build),'-DCMAKE_CXX_COMPILER=g++-13','-DCMAKE_C_COMPILER=gcc-13','-DCMAKE_BUILD_TYPE=RelWithDebInfo','-DCMAKE_C_COMPILER_LAUNCHER=','-DCMAKE_CXX_COMPILER_LAUNCHER=','-DFETCHCONTENT_FULLY_DISCONNECTED=ON']
                row['configure_command']=cmd
                row['configure_seconds'],_=run(cmd,EVIDENCE/f'm3-{label}-{name}-{i}-configure.log')
                row['build_load']=load()
                row['build_command']=['cmake','--build',str(build),'--target','TrussC','--parallel','8']
                row['build_seconds'],_=run(row['build_command'],EVIDENCE/f'm3-{label}-{name}-{i}-build.log')
                row['end_load']=load()
                row['seconds']=row['configure_seconds']+row['build_seconds'];rows.append(row);save(dest,rows)
                print('M3',label,i,name,round(row['seconds'],3),flush=True)
                shutil.rmtree(build)

if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('mode',choices=['m1','m3']);p.add_argument('variants',nargs='+');p.add_argument('--pin-m1',action='store_true');a=p.parse_args()
    if a.mode=='m1':m1(a.variants,pin=a.pin_m1)
    else:m3(a.variants)
