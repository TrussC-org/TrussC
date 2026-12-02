#!/usr/bin/env python3
"""Retry failed examples after the b inline-declaration correction.
Invoke through tcbuild.sh after the main validation driver finishes.
"""
import argparse, importlib.util, json, shutil
from pathlib import Path
import validate as v
m=v.m
p=argparse.ArgumentParser();p.add_argument('label');a=p.parse_args();label=a.label
dest=m.EVIDENCE/f'validation-{label}.json';rows=json.loads(dest.read_text());tree=m.WORK/f'bs-{label}'
latest={x['project']:x for x in rows if x.get('stage')=='build' and x.get('project','').startswith('examples/')}
for rel,row in latest.items():
 if row['returncode']==0:continue
 project=tree/rel;name=project.name;build=project/'build-linux';out=m.WORK/f'bs-bin/{label}/{name}'
 commands=[('update',[v.CLI,'update','-p',project,'--tc-root',tree,'--ide','cmake']),('configure',['cmake','-S',project,'-B',build,'-DCMAKE_BUILD_TYPE=Release','-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG','-DCMAKE_EXPORT_COMPILE_COMMANDS=ON','-DFETCHCONTENT_FULLY_DISCONNECTED=ON',*v.output_flags(out)]),('build',[v.CLI,'build','-p',project,'--release','-j','8','--verbose'])]
 for stage,cmd in commands:
  result=v.execute(cmd,m.EVIDENCE/f'validation-{label}-{name}-retry-{stage}.log');result.update(project=rel,stage=stage,attempt='retry-final');rows.append(result);m.save(dest,rows)
  print(label,name,'retry',stage,result['returncode'],flush=True)
  if result['returncode']:raise RuntimeError(result)
 if name=='eventsExample':v.probes.probe(m,tree,build,label,'microbench',rows);m.save(dest,rows)
 if name=='HotReloadFallback':v.probes.probe(m,tree,build,label,'reload',rows);m.save(dest,rows)
 if build.exists():shutil.rmtree(build)
 p=project/'bin'/name
 if p.exists():p.unlink()
if (tree/'core/build-linux').exists():shutil.rmtree(tree/'core/build-linux')
