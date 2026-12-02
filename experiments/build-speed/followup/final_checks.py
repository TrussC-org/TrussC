#!/usr/bin/env python3
"""Serial final checks under ONE outer tcbuild.sh invocation.
No nested guards: all child compilers/builds inherit the existing guard.
"""
from pathlib import Path
import argparse, datetime, json, subprocess, sys, time
root=Path(__file__).resolve().parents[3];e=root/'experiments/build-speed/followup'
steps=[('retry-b',['retry_examples.py','b']),('runtime',['microbench.py']),('m1',['measure.py','m1','b','c','f']),('m3',['measure.py','m3','b','c','f'])]
p=argparse.ArgumentParser();p.add_argument('--from-phase',choices=[x[0] for x in steps],default='retry-b');a=p.parse_args();enabled=False
path=e/'final-phases.json';rows=json.loads(path.read_text()) if path.exists() else []
for name,args in steps:
 if name==a.from_phase:enabled=True
 if not enabled:continue
 command=[sys.executable,str(e/args[0]),*args[1:]]
 row=dict(phase=name,command=command,start_utc=datetime.datetime.now(datetime.timezone.utc).isoformat())
 rows.append(row);path.write_text(json.dumps(rows,indent=2)+'\n');print('BEGIN',name,flush=True)
 start=time.monotonic();result=subprocess.run(command,cwd=root)
 row.update(returncode=result.returncode,seconds=time.monotonic()-start);path.write_text(json.dumps(rows,indent=2)+'\n')
 print('END',name,'exit',result.returncode,round(row['seconds'],3),flush=True)
 if result.returncode:sys.exit(result.returncode)
