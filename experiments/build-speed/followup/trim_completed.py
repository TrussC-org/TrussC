#!/usr/bin/env python3
"""Delete only completed, reproducible validation binaries; retain benchmarks."""
from pathlib import Path
import json, shutil
root=Path(__file__).resolve().parents[3];work=root/'.verification';e=root/'experiments/build-speed/followup'
examples=['templates/emptyExample','graphics/colorExample','events/eventsExample','input_output/jsonXmlExample','tests/HotReloadFallback']
for label in ('base','a','b','c','f'):
 p=e/f'validation-{label}.json'
 if not p.exists():continue
 rows=json.loads(p.read_text());tree=work/f'bs-{label}';out=work/f'bs-bin/{label}'
 if any(x.get('project')=='core/tests/allCoreTests' for x in rows):
  for rel in examples:
   p=tree/'examples'/rel/'bin'/Path(rel).name
   if p.exists():p.unlink()
  for p in out.glob('*.o'):p.unlink()
  p=out/'reload'
  if p.exists():p.unlink()
  p=out/'HotReloadFallback'
  if p.exists():shutil.rmtree(p)
 if any(x.get('test')=='recorderLogReentry' and x.get('stage')=='run' for x in rows):
  for name in ('allCoreTests','eventClearAllocation','eventDisconnectAllocation','logAllocationFailure','recorderLogReentry'):
   p=tree/'core/tests'/name/'bin'/name
   if p.exists():p.unlink()
