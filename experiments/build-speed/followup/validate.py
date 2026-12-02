#!/usr/bin/env python3
"""Headless validation via scratch trusscli. Invoke through tcbuild.sh.
Only generated scratch project trees are written; no repository tools/bin.
"""
import argparse, importlib.util, json, os, re, shutil, subprocess, time
from pathlib import Path
spec=importlib.util.spec_from_file_location('paired',Path(__file__).with_name('measure.py'))
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
CLI=m.WORK/'bs-bin/cli/trusscli'
import probes

def output_flags(path):
 return [f'-DCMAKE_RUNTIME_OUTPUT_DIRECTORY{s}={path}' for s in ('','_RELEASE','_DEBUG','_RELWITHDEBINFO','_MINSIZEREL')]

def execute(command,log,cwd=m.ROOT,timeout=None):
 start=time.monotonic()
 try:
  p=subprocess.run(list(map(str,command)),cwd=cwd,text=True,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,timeout=timeout)
  result=dict(command=list(map(str,command)),cwd=str(cwd),returncode=p.returncode,seconds=time.monotonic()-start)
  Path(log).write_text(p.stdout)
  if p.returncode==77 or (p.stdout.strip().startswith('SKIP') and 'PASS' not in p.stdout): result['declared_skip']=p.stdout.strip()[:500]
 except subprocess.TimeoutExpired as e:
  result=dict(command=list(map(str,command)),cwd=str(cwd),returncode='timeout',seconds=time.monotonic()-start)
  Path(log).write_text(str(e))
 return result

def bootstrap():
 tree=m.WORK/'bs-base';build=m.WORK/'bs-cli-build'
 commands=[['cmake','-S',tree/'tools','-B',build,'-DCMAKE_BUILD_TYPE=MinSizeRel','-DFETCHCONTENT_FULLY_DISCONNECTED=ON',*output_flags(CLI.parent)], ['cmake','--build',build,'--parallel','8']]
 rows=[]
 for i,cmd in enumerate(commands):
  row=execute(cmd,m.EVIDENCE/f'cli-{i}.log');rows.append(row)
  if row['returncode']:m.save(m.EVIDENCE/'cli.json',rows);raise RuntimeError(row)
 m.save(m.EVIDENCE/'cli.json',rows)
 # CLI binary is all we need after this; release space for the variant checks.
 shutil.rmtree(build)
 if (tree/'core/build-linux').exists():shutil.rmtree(tree/'core/build-linux')

def validate(label):
 tree=m.WORK/f'bs-{label}';rows=[];dest=m.EVIDENCE/f'validation-{label}.json'
 projects=['examples/templates/emptyExample','examples/graphics/colorExample','examples/events/eventsExample','examples/input_output/jsonXmlExample','examples/tests/HotReloadFallback','core/tests/allCoreTests']
 for rel in projects:
  project=tree/rel;name=project.name;build=project/'build-linux';out=m.WORK/f'bs-bin/{label}/{name}'
  if build.exists():shutil.rmtree(build)
  commands=[['update',str(CLI),'update','-p',project,'--tc-root',tree,'--ide','cmake'],['configure','cmake','-S',project,'-B',build,'-DCMAKE_BUILD_TYPE=Release','-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG','-DCMAKE_EXPORT_COMPILE_COMMANDS=ON','-DFETCHCONTENT_FULLY_DISCONNECTED=ON',*output_flags(out)],['build',CLI,'build','-p',project,'--release','-j','8','--verbose']]
  success=True
  for stage,*cmd in commands:
   row=execute(cmd,m.EVIDENCE/f'validation-{label}-{name}-{stage}.log');row.update(project=rel,stage=stage);rows.append(row);m.save(dest,rows)
   print(label,name,stage,row['returncode'],round(row['seconds'],2),flush=True)
   if row['returncode']:success=False;break
  if success and name=='eventsExample':
   probes.probe(m,tree,build,label,'microbench',rows)
  if success and name=='allCoreTests':
   exe=project/'bin'/name
   listing=subprocess.check_output([str(exe),'--list'],text=True).splitlines()
   for test in listing:
    td=tree/'core/tests'/test
    # Run the aggregate's whole headless PR inventory, including affected areas.
    # display-test files list OPTIONAL flagged invocations; the no-argument
    # core entries remain headless and include useful CPU color/event checks.
    reason = 'daily-only' if (td/'daily-only').exists() else None
    if reason:
     rows.append(dict(test=test,returncode='skipped: '+reason,stage='run'));continue
    row=execute([exe,test],m.EVIDENCE/f'test-{label}-{test}.log',cwd=td,timeout=120);row.update(test=test,stage='run');rows.append(row);m.save(dest,rows)
   m.save(m.EVIDENCE/f'tests-{label}-inventory.json',listing)
  if success and name=='HotReloadFallback':
   probes.probe(m,tree,build,label,'reload',rows)
   guests=list(build.glob('libguest.*'))
   out.mkdir(parents=True,exist_ok=True)
   shutil.copy2(project/'bin'/name,out/name)
   for guest in guests:
    if guest.suffix=='.so':shutil.copy2(guest,out/guest.name)
   # Also force a genuine guest rebuild through the same CMake rules.
   (project/'src/tcApp.cpp').touch()
   row=execute(['cmake','--build',build,'--target','guest','--parallel','8'],m.EVIDENCE/f'validation-{label}-guest-rebuild.log');row.update(project=rel,stage='guest-rebuild');rows.append(row);m.save(dest,rows)
  # Own-binary allocation/logging tests are handled after aggregate tests.
  if build.exists():shutil.rmtree(build)
 # Keep aggregate binary and hot-reload binaries for targeted probes until cleanup.
 for td in sorted((tree/'core/tests').iterdir()):
  if not td.is_dir() or not re.search('event|node|json|color|log',td.name,re.I):continue
  if not (td/'own-binary').exists():continue
  build=td/'build-linux';out=m.WORK/f'bs-bin/{label}/{td.name}'
  success=True
  for stage,cmd in [('update',[CLI,'update','-p',td,'--tc-root',tree,'--ide','cmake']),('configure',['cmake','-S',td,'-B',build,'-DCMAKE_BUILD_TYPE=Release','-DCMAKE_CXX_FLAGS_RELEASE=-O2 -DNDEBUG','-DCMAKE_EXPORT_COMPILE_COMMANDS=ON','-DFETCHCONTENT_FULLY_DISCONNECTED=ON',*output_flags(out)]),('build',[CLI,'build','-p',td,'--release','-j','8','--verbose']),('run',[td/'bin'/td.name])]:
   row=execute(cmd,m.EVIDENCE/f'test-{label}-{td.name}-{stage}.log',cwd=td,timeout=900);row.update(test=td.name,stage=stage);rows.append(row);m.save(dest,rows)
   if row['returncode']:break
  if build.exists():shutil.rmtree(build)
 if (tree/'core/build-linux').exists():shutil.rmtree(tree/'core/build-linux')
 m.save(dest,rows)

if __name__=='__main__':
 p=argparse.ArgumentParser();p.add_argument('variants',nargs='+');a=p.parse_args()
 if a.variants==['cli']:bootstrap()
 else:
  for label in a.variants:validate(label)
