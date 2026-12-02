#!/usr/bin/env python3
"""Render final reports only from complete, pinned M1 and final M3 evidence."""
from pathlib import Path
import json, statistics, datetime
import summarize as s
root=Path(__file__).resolve().parents[3];e=root/'experiments/build-speed/followup'
labels=('a','b','c','d','f');all_m1={name:json.loads((e/f'm1-{name}.json').read_text()) for name in labels}
for name,rows in all_m1.items():
 assert len(rows)==24 and all(x.get('pin_requested') and len(x.get('affinity',[]))==1 for x in rows),name
 for compiler in ('g++-13','clang++-18'):
  for arm in ('base',name):
   for mode in ('full','syntax'):assert len([r for r in rows if r['compiler']==compiler and r['variant']==arm and r['mode']==mode])==3
m3={name:json.loads((e/f'm3-{name}.json').read_text()) for name in ('a','b','c','f')}
assert all(len(rows)==4 for rows in m3.values())
v=json.loads((e/'validation-summary.json').read_text());base=v['base']
assert all(x['complete'] and not x['build_failures'] for x in v.values())
assert all(x['failures']==base['failures'] and x['reload_passed'] for x in v.values())
assert all(v[x]['abi_matches_base'] for x in ('a','b','c','f'))
runtime=json.loads((e/'microbench.json').read_text());assert len(runtime)==112

def med(rows,key='seconds'):return statistics.median(r[key] for r in rows)
def m3pair(name):return tuple(med([r for r in m3[name] if r['variant']==arm]) for arm in ('base',name))
def saving(pair):return 100*(1-pair[1]/pair[0])
now=datetime.datetime.now(datetime.timezone(datetime.timedelta(hours=9))).isoformat(timespec='seconds')
loads=[]
import re
for rows in [*all_m1.values(),*m3.values()]:
 for row in rows:
  for key in ('load','build_load','end_load'):
   if key in row:
    match=re.search(r'load average: ([\d.]+), ([\d.]+), ([\d.]+)',row[key])
    if match:loads.append({'text':row[key],'load':list(map(float,match.groups()))})
load_min=[min(x['load'][i] for x in loads) for i in range(3)];load_max=[max(x['load'][i] for x in loads) for i in range(3)]
(e/'load-summary.json').write_text(json.dumps({'min_1_5_15':load_min,'max_1_5_15':load_max,'samples':loads},indent=2)+'\n')
load_text=' / '.join(f'{a:.2f}–{b:.2f}' for a,b in zip(load_min,load_max))
intro=f'''# Build-speed refactor experiments a–d and f

Base: `9db2e0ec7b8b5e3e78f594ef1b13f988524de8d8`. Linux x86_64,
Intel i5-13500 (14 cores / 20 threads), GCC 13.3.0 and clang 18.1.3,
libstdc++ 13. Final report generated {now}.

**All experiments are measure-only here under the requested validity rule.**
a/b/c/f build and link, match baseline class sizes, and pass the headless reload
probe, but the full behavioral gate cannot pass in this sandbox: every tree,
including untouched base, has the same 20 network-related failures. d intentionally
breaks public JSON/MCP APIs. The orchestrator's full presend gate remains required.

M1 contains only `#include <TrussC.h>`, `-O2 -g -DNDEBUG -std=gnu++20`, no PCH,
tracing or compiler launcher. Final results use **three alternating base/experiment
pairs per compiler, pinned to CPU {all_m1['a'][0]['affinity'][0]}**. The first unpinned series had large
scheduling/load swings, including an implausible b clang syntax regression; all
five M1 cases were repeated once using the same CPU. Every unpinned sample is
retained separately, not selected into these medians. Pinning cannot exclude
another worker, so small deltas remain inconclusive.

Object bytes and defined-symbol counts are medians of full runs. Symbols are all
`nm --defined-only` records, including unsized compiler labels; the previous
profile's 790/579 counts included only sized records. Per-group sized counts are
retained too. Object sizes include DWARF/path strings and are not linked sizes.

M3 is configure plus the complete static TrussC build, GCC 13 RelWithDebInfo,
`-j8`, two alternating pairs, fresh build directory each sample, C/C++ compiler
launchers explicitly empty. M3 uses the full CPU set. Normal shader-generation
rules use the checked existing compiler, SHA-256
`f1a5b91e55696d4e4f615b5d1cf524ac2636fc9a052dac6d568d448e2af86b39`.
All compilers/builds ran beneath the unchanged shared `tcbuild.sh`; no downloads,
installs, vendor edits, display or Xvfb. a's later allowlist/comment cleanup does
not change its compiled C++ tokens or line counts and is outside M3's inputs.

Every row has its own contemporaneous baseline. Do not add deltas or compare
absolute times between rows. Sampled 1/5/15-minute load ranges: **{load_text}**.
Raw load strings and exact argv are retained in [followup/](followup/).

'''
downsides={
'a':'Gate blocked; names/types/layout retained; new constant-expression use; optimized-away storage can affect debugging.',
'b':'Gate blocked; new core/host symbol requirements; JSON scalar benchmark slowdown; framework edits require host restart.',
'c':'Gate blocked; include hygiene only, no body/ABI/ownership change; umbrella still needs chrono.',
'd':'Public JSON/MCP API removed; M1 only; never apply to product.',
'f':'Gate blocked; combined b linkage/reload ownership and JSON-call cost; no hot draw/notify bodies moved.'}
table=['| Experiment | M1 GCC 13 (base → experiment, delta) | M1 clang 18 | M3 GCC 13 configure + clean core, -j8 | Downsides |','| --- | --- | --- | --- | --- |']
for name in labels:table.append(f'| {name} | {s.cell(name,"g++-13")} | {s.cell(name,"clang++-18")} | {s.m3cell(name)} | {downsides[name]} |')
body='\n'.join(table)+'\n\n## M1 sample ranges\n\nPinning does not remove shared CPU/memory contention. These are the retained three-run min–max ranges; median differences within these wide ranges are not reliable causal wins. c is an important control: its emitted object/symbol output is essentially unchanged, so apparent wall-time gains alone do not establish a header-removal benefit.\n\n'
for name in labels:
 for compiler in ('g++-13','clang++-18'):
  values=[]
  for arm in ('base',name):
   modes=[]
   for mode in ('full','syntax'):
    rr=[r['seconds'] for r in all_m1[name] if r['compiler']==compiler and r['variant']==arm and r['mode']==mode]
    modes.append(f'{mode} {min(rr):.3f}–{max(rr):.3f}s')
   values.append(arm+': '+', '.join(modes))
  body+=f'- {name}, {compiler}: '+ ' → '.join(values)+'\n'
body+='\n## Clean-build samples\n\n'
for name,rows in m3.items():
 vals=lambda arm,key:', '.join(f'{r[key]:.3f}' for r in rows if r['variant']==arm)
 body+=f'- {name}: base total seconds [{vals("base","seconds")}], experiment [{vals(name,"seconds")}]. Configure medians {med([r for r in rows if r["variant"]=="base"],"configure_seconds"):.3f} → {med([r for r in rows if r["variant"]==name],"configure_seconds"):.3f} s; build medians {med([r for r in rows if r["variant"]=="base"],"build_seconds"):.3f} → {med([r for r in rows if r["variant"]==name],"build_seconds"):.3f} s.\n'
body+='\n## Header parse-elision screen (measure only)\n\n'
for file in ('header-cost.json','header-cost-format.json'):
 rows=json.loads((e/file).read_text())
 for header in dict.fromkeys(r['header'] for r in rows):
  rr=[r for r in rows if r['header']==header]
  mm=lambda arm,mode:med([r for r in rr if r['arm']==arm and r['mode']==mode])
  body+=f'- `<{header}>`: text parse → PCH import, full {mm("parse","full"):.3f} → {mm("preparsed","full"):.3f} s; syntax {mm("parse","syntax"):.3f} → {mm("preparsed","syntax"):.3f} s, three pairs, GCC 13.\n'
body+='- `<regex>` is absent from M1 and private to httplib implementation; no removal timing is invented.\n'
body+='\n## Files and source changes\n\na changes one product header (149 objects, three constructor annotations) plus the obsolete CI allowlist entry. b changes six product files (22 cold functions and the matching umbrella forward declaration). c changes two files (one chrono include moved into implementation). d hacks five scratch headers. f changes nine unique product files plus the CI allowlist. No vendor changes. All patches apply independently to base and together in a→b→c order; the combined copy matches the working sources.\n\n'
notes=(e/'notes.md').read_text();notes=notes[notes.index('## a: colors'):].replace('Final c/f measurements are rerun after this simplification.','Final b/c/f measurements use the corrected/simplified sources.')
body+=notes
body+='\n## Runtime microbenchmarks\n\nThe same source is compiled at `-O2 -g -DNDEBUG` against each production core. Seven alternating base/experiment pairs, CPU affinity '+str(runtime[0]['affinity'])+'. Node churn constructs/destroys 500,000 empty shared Nodes; JSON repeatedly overwrites one float key 5,000,000 times. The checksum/final JSON output is asserted equal. Timers exclude process startup, so this does not measure color initialization or whole-document/file throughput.\n\n'
for name in ('a','b','c','f'):
 for kind in ('node','json'):
  arms=[[r for r in runtime if r['experiment']==name and r['variant']==arm and r['kind']==kind] for arm in ('base',name)];assert all(len(a)==7 for a in arms)
  b,x=map(med,arms);count=arms[0][0]['count']
  ranges=['–'.join(f'{r:.6f}' for r in (min(z['seconds'] for z in a),max(z['seconds'] for z in a))) for a in arms]
  body+=f'- {name}, {kind}: median {b:.7f} → {x:.7f} s ({(x/b-1)*100:+.2f}%); {b/count*1e9:.3f} → {x/count*1e9:.3f} ns/operation. Seven-run ranges {ranges[0]} → {ranges[1]} s.\n'
body+='\nNode churn shows no measured penalty; small control changes illustrate noise/code placement. Direct scalar JSON writes do lose caller-side inlining/constant propagation: the measured b/f slowdowns are about one nanosecond per visit in this synthetic tight loop, not measured file-I/O regressions. Both caller and core need LTO for eligible direct calls to be inlined again; recovery is plausible for static apps but not measured or guaranteed here. LTO cannot recover inlining across the separately loaded host/guest boundary. No math, Color, Vec, draw or event-notify body moved.\n'
body+='\n## Validity and hot reload results\n\nAll five examples (empty template, graphics/colorExample, events/eventsExample, input_output/jsonXmlExample, tests/HotReloadFallback) and allCoreTests build through the scratch CLI for every product experiment. b\'s first three example links caught the remaining inline forward declaration; all three were corrected-source retries, now successful, with the initial logs retained. The four matching own-binary tests (eventClearAllocation, eventDisconnectAllocation, logAllocationFailure, recorderLogReentry) pass on every tree.\n\n'
for name in ('base','a','b','c','f'):
 row=v[name];body+=f'- {name}: {row["passed"]} pass, {len(row["skipped"])} declared/daily skips, {len(row["failures"])} failures; no new failing tests versus base. Latest build failures: {len(row["build_failures"])}.\n'
body+='\nThe 198 aggregate entries plus four own-binary entries total 202. Optional display flags were not invoked; default headless entries ran, including CPU portions of display-capable tests. Daily-only and explicit no-device/no-GPU skips remain skips. Socket creation reports EPERM, loopback HTTP binds fail and getifaddrs fails. externalMainDelivery exits with SIGSEGV after a failed socket creation on base and every variant. These are not claimed fixed or passing. Full names/statuses, latest versus historical build results and skip reasons are in [validation-summary.json](followup/validation-summary.json) and per-tree JSON/logs.\n\nAll native size/alignment outputs match: Color 16/4, Node 592/8, App 1296/8, JsonWriteReflector 112/8. Every tree passes three actual RTLD_NOW/load/create/JSON/destroy/dlclose/RTLD_NOLOAD cycles using the production guest and host link flags, plus a forced guest rebuild. This verifies Linux symbol resolution/unload, not graphical frame/audio/input behavior. Windows/macOS export routes are source-inspected, not runtime-tested. Header-state checks pass for base/a/b/c/f (182 findings on base/b/c; 33 on a/f).\n'
body+='\n## Code-emission evidence\n\n'
for group in ('EventTree / listeners','Node code','JsonWriteReflector','shared_ptr control blocks','std::function handlers'):
 rows=all_m1['b'];arms=[next(r for r in reversed(rows) if r['compiler']=='g++-13' and r['variant']==arm and r['mode']=='full') for arm in ('base','b')]
 vals=[a['groups'].get(group,{'count':0,'bytes':0}) for a in arms];body+=f'- GCC b, {group}: {vals[0]["count"]} / {vals[0]["bytes"]:,} bytes → {vals[1]["count"]} / {vals[1]["bytes"]:,} bytes (sized symbols).\n'
body+='\nThese sums are not object/linked sizes. a/f remove all 149 color guards on both compilers; clang already avoided much of GCC\'s emitted code, so symbol counts alone do not explain debug-object changes.\n'
body+=f'''\n## Recommendation and limitations

b is the strongest measured candidate: final clean-core saving {saving(m3pair('b')):.1f}%, with Node churn neutral and a small direct-JSON-call cost. Keep the cold lifecycle changes for review; evaluate JSON-heavy workloads before adopting all visitor moves. a guarantees constant initialization and smaller M1 objects, but its clean-core timing does not show a win. c is optional include hygiene, not an advertised build-speed optimization. d is an API-breaking sensitivity result, not a product change. f's direct clean-core saving is {saving(m3pair('f')):.1f}%; it is measured directly, not obtained by adding a/b/c deltas.

No product experiment clears the requested full pass gate in this sandbox, so
all remain measure-only pending the orchestrator's unrestricted presend run.
No commits, pushes or PRs. The final working product tree is a+b+c.

## Exploratory evidence

The Node/JSON-only b trial, b with the stale inline declaration, and c's rejected
thread-accessor cleanup are retained with initial/inline-trial/thread-trial
suffixes. A core archive alone did not detect b's missing emitted symbol;
example linking did. The thread cleanup was dropped after finding both core
and intentional test callers. Final table rows use only final sources. The
unpinned M1 series is retained with unpinned-final suffixes; the table uses the
predeclared replacement CPU-pinned protocol for every M1 row.

See [patch-check.json](followup/patch-check.json), [method.json](followup/method.json),
[final-phases.json](followup/final-phases.json), the measurement scripts and
[REPORT.md](../../REPORT.md) for commands/load/cleanup details.
'''
(root/'experiments/build-speed/EXPERIMENTS.md').write_text(intro+body)
# Preserve all prior report content; replace only this follow-up's section.
p=root/'REPORT.md';old=p.read_text();prefix=old.split('\n## Follow-up 1',1)[0]
report=f'''\n\n## Follow-up 1

Completed a, b, c, d and f against `9db2e0ec`; the final product tree is a+b+c.
Patches apply independently and together. Results, per-function hot/cold lists,
API/ABI, reload, debugging, runtime costs and recommendations are in
[EXPERIMENTS.md](experiments/build-speed/EXPERIMENTS.md). Prior profile/depmap
files are preserved. No commit, push, PR, download, install or vendor edit.

Final combined clean-core median: {m3pair('f')[0]:.3f} → {m3pair('f')[1]:.3f} s
({saving(m3pair('f')):.1f}% faster). b alone: {m3pair('b')[0]:.3f} →
{m3pair('b')[1]:.3f} s ({saving(m3pair('b')):.1f}% faster). Every M1 row uses
three paired runs per compiler on the same pinned CPU; M3 uses two fresh
configure+build pairs, GCC13 RelWithDebInfo -j8, compiler launchers empty.
The 149 color guards disappear. c moves only Process chrono into its .cpp;
the thread-accessor trial was rejected. d removes JSON-dependent public APIs
in scratch and has no successful core/runtime claim.

Validation is **measure-only under the requested rule**: all product trees
build/link the five examples and allCoreTests, match class layout and pass
three headless Linux reload/unload cycles, but each has the same 148 passes,
34 declared/daily skips and 20 failures as untouched base. Socket/bind/interface
operations are denied; externalMainDelivery crashes after a failed socket.
No new failing test appears. The orchestrator must run the full presend gate.
The direct scalar JSON benchmark regresses in b/f; Node churn shows no penalty.
All seven-pair -O2 runtime results, ranges and LTO limits are in EXPERIMENTS.md.

Exact per-sample argv/load/status are retained under
`experiments/build-speed/followup/`. Commands ran from this checkout; every
configure, build, compiler and fixture/probe build ran beneath the unchanged
shared guard. Core shader generation used only the checked local compiler,
SHA-256 `f1a5b91e55696d4e4f615b5d1cf524ac2636fc9a052dac6d568d448e2af86b39`.
M1 shader headers were preseeded with hashes recorded; M3 ran normal generation.

```sh
mkdir -p .verification/bs-base
git archive HEAD | tar -x -C .verification/bs-base
sha256sum core/tools/sokol-shdc/sokol-shdc
# Symlink the checked binary into the archive; preseed generated .glsl.h files.
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh cmake -S .verification/bs-base/core -B .verification/bs-config -DCMAKE_CXX_COMPILER=g++-13 -DCMAKE_C_COMPILER=gcc-13 -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_EXPORT_COMPILE_COMMANDS=ON -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON -DFETCHCONTENT_FULLY_DISCONNECTED=ON
# The first unpinned/trial sequences are preserved separately:
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/measure.py m1 a b
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/header_cost.py --headers chrono ranges random filesystem thread
python3 experiments/build-speed/followup/make_c.py
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/measure.py m1 b c d f
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/measure.py m3 a b c f
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/measure.py m3 c f
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/header_cost.py --headers format --output header-cost-format.json
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/validate.py cli
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/validate.py base a b c f
# Corrected-source retries, runtime, M1 b/c/f and M3 b/c/f, serial under one guard:
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/final_checks.py
# Replace the noisy unpinned M1 series for ALL five rows using one CPU:
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/followup/measure.py m1 a b c d f --pin-m1
python3 experiments/build-speed/followup/validation_summary.py
python3 experiments/build-speed/followup/write_results.py
python3 .github/scripts/check_header_state.py
git diff --check
```

`make_c.py` now reconstructs final independent trees from patches and requires
fresh destination directories. Scratch CLI configuration sets all five
CMAKE_RUNTIME_OUTPUT_DIRECTORY variables under `.verification/bs-bin/cli`,
never tools/bin; exact argv is in `followup/cli.json`. Examples build through
that CLI. Runtime probes reuse actual core/example link flags. All 20 network
failures and the initial b link failures remain in the logs; successful b
retries are separate latest attempts, not overwritten failures.

Each M3 sample uses a fresh `.verification/bs-clean`, explicit GCC13 compilers,
RelWithDebInfo, empty launchers and disconnected fetching, then builds target
TrussC with --parallel 8 and deletes the directory. All timed samples alternate
base then experiment; no own builds overlap controlled timing. Another worker
may build. Sampled 1/5/15-minute load ranges: **{load_text}**. Initial unpinned M1
had large timing swings; all final M1 rows use the same one-CPU protocol.
M1 has wide scheduling/contention ranges even when pinned; medians alone are not significance claims. c has essentially unchanged emission and no demonstrated core-build gain. Runtime also pins one allowed CPU.

The a-side CI allowlist entry is pruned because constexpr colors are exempt;
all base/a/b/c/f header-state checks pass. The annotation/comment/allowlist
cleanup does not alter a's timed C++ tokens or M3 inputs. Source changes total
nine product files plus this CI metadata file. Final cleanup size/status and
retained evidence are recorded below after scratch deletion.
'''
cleanup_file=e/'cleanup.json'
if cleanup_file.exists():
 cleanup=json.loads(cleanup_file.read_text())
 cleanup_text=f'''\nFinal cleanup: all run-created `bs-*` scratch trees and Python bytecode were
removed. `.verification` retains only its preexisting contents:
{cleanup['verification_allocated_bytes']:,} allocated bytes
({cleanup['verification_allocated_bytes']/1024**2:.2f} MiB). Both build-cache
symlinks remain intact. Retained follow-up scripts, JSON and local logs total
{cleanup['retained_followup_logical_bytes']:,} logical bytes
({cleanup['retained_followup_logical_bytes']/1024**2:.2f} MiB); earlier profile
and dependency-map evidence remains intact. Exact deletion paths and sizes are
in [cleanup.json](experiments/build-speed/followup/cleanup.json). Final patch
hash/source identity, independent apply, Python syntax, header-state, pinned
shader hash and whitespace checks passed before cleanup; HEAD is unchanged.
No commits.\n'''
 report+=cleanup_text
 experiment=root/'experiments/build-speed/EXPERIMENTS.md'
 with experiment.open('a') as stream:
  stream.write('\n## Cleanup\n\nAll run-created scratch builds, source copies and bytecode were removed; '
   f'.verification is back to its preexisting {cleanup["verification_allocated_bytes"]/1024**2:.2f} MiB. '
   'Patches, scripts, small JSON evidence and local logs remain. See '
   '[cleanup.json](followup/cleanup.json) and [final-verification.json](followup/final-verification.json).\n')
p.write_text(prefix+report)
(e/'table.md').write_text('\n'.join(table)+'\n')
print('Final reports rendered',now)
