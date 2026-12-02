#!/usr/bin/env python3
"""Read-only summaries of validation evidence, including baseline differences."""
from pathlib import Path
import json
root=Path(__file__).resolve().parents[3];e=root/'experiments/build-speed/followup'
def bad(row):
 code=row.get('returncode')
 return code not in (0,77) and not str(code).startswith('skipped')
def summarize(label):
 p=e/f'validation-{label}.json'
 if not p.exists():return {'complete':False}
 rows=json.loads(p.read_text());runs=[x for x in rows if x['stage']=='run']
 failures={x['test']:x['returncode'] for x in runs if bad(x)}
 skipped=[x['test'] for x in runs if x.get('returncode')==77 or str(x.get('returncode')).startswith('skipped') or x.get('declared_skip')]
 latest_builds={}
 for x in rows:
  if x['stage'] in ('build','configure','update','guest-rebuild'):latest_builds[(x.get('project',x.get('test')),x['stage'])]=x
 abi=[x['output'] for x in rows if x['stage']=='abi-probe']
 return dict(complete=any(x.get('test')=='recorderLogReentry' and x['stage']=='run' for x in rows),
   test_entries=len(runs),passed=sum(x.get('returncode')==0 and not x.get('declared_skip') for x in runs),
   skipped=skipped,failures=failures,
   build_failures=[x for x in latest_builds.values() if bad(x)],
   historical_build_failures=[x for x in rows if x['stage'] in ('build','configure','update','guest-rebuild') and bad(x)],
   built_projects=[x['project'] for x in rows if x['stage']=='build' and 'project' in x and x['returncode']==0],
   abi=abi,reload_passed=any(x['stage']=='reload-probe' and x.get('returncode')==0 for x in rows))
summary={label:summarize(label) for label in ('base','a','b','c','f')}
base=summary['base'].get('failures',{})
for label,row in summary.items():
 if label=='base' or 'failures' not in row:continue
 row['new_failing_tests']=sorted(set(row['failures'])-set(base))
 row['baseline_failure_status_changes']={name:[base[name],code] for name,code in row['failures'].items() if name in base and base[name]!=code}
 row['abi_matches_base']=row['abi']==summary['base'].get('abi',[])
(e/'validation-summary.json').write_text(json.dumps(summary,indent=2)+'\n')
for label,row in summary.items():
 print(label,'complete',row['complete'],'passed',row.get('passed'),'skips',len(row.get('skipped',[])),'failures',len(row.get('failures',{})),'new',row.get('new_failing_tests',[]))
