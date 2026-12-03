"""Render the investigation's recorded samples; never infer missing measurements."""
import json
from pathlib import Path
import re
import statistics

HERE = Path(__file__).resolve().parent
ROWS = [json.loads(line) for line in (HERE/'results/gcc-pch.jsonl').read_text().splitlines()]
SAMPLES = [row for row in ROWS if row['type'] == 'sample']
EXCLUDED_PROBES = {row['label'] for row in ROWS if row['type'] == 'excluded_probe'}


def values(prefix):
    return [row for row in SAMPLES if re.fullmatch(prefix, row['label'])]


def cell(rows):
    if not rows:
        return '—'
    data = [r['seconds'] for r in rows]
    return f'{statistics.median(data):.3f} [{min(data):.3f}–{max(data):.3f}]'


def load(rows):
    if not rows:
        return 'not measured'
    data = [r['before']['loadavg'][0] for r in rows]
    forced = sum(r['before']['quiet_timeout'] for r in rows)
    return f'{min(data):.3f}–{max(data):.3f}; timeout {forced}/{len(rows)}; PID visibility limited'


def matrix(prefixes):
    lines = ['| Compiler / config | Action | n off/on | OFF median [range] s | ON median [range] s | Δ median | Start load / note |',
             '|---|---|---:|---:|---:|---:|---|']
    for prefix in prefixes:
        for action in ['clean', 'cpp', 'header']:
            if prefix.startswith('small') and action != 'clean':
                continue
            off = values(prefix+'-off-r[1-5]-'+action)
            on = values(prefix+'-on-r[1-5]-'+action)
            delta = (statistics.median(r['seconds'] for r in on)/statistics.median(r['seconds'] for r in off)-1)*100 if off and on else None
            lines.append(f'| {prefix} | {action} | {len(off)}/{len(on)} | {cell(off)} | {cell(on)} | '+
                         (f'{delta:+.1f}%' if delta is not None else '—')+f' | {load(off+on)} |')
    return '\n'.join(lines)


def report_rows(log):
    result = {}
    for line in log.splitlines():
        if ':' not in line:
            continue
        name, text = line.split(':', 1)
        times = re.findall(r'(\d+\.\d+)\s*\(\s*(\d+)%\)', text)
        if len(times) >= 3:
            result[name.strip()] = [(float(t), int(p)) for t, p in times[:3]]
        elif name.strip() == 'TOTAL':
            times = re.findall(r'\d+\.\d+', text)
            if len(times) >= 3:
                result['TOTAL'] = [(float(t), 100) for t in times[:3]]
    return result


def profiles():
    lines = ['| Compiler / config / PCH / TU | Metric (overlap noted below) | User s (%) | Wall s (%) | Peak RSS KiB | Start load / note |',
             '|---|---|---:|---:|---:|---|']
    for row in SAMPLES:
        if not row['label'].endswith('-profile'):
            continue
        log = (HERE/'results'/('gcc-pch-'+row['label']+'.log')).read_text()
        data = report_rows(log)
        rss = re.search(r'Maximum resident set size \(kbytes\): (\d+)', log)
        for metric in ['TOTAL', 'PCH restore', 'PCH main state restore', 'PCH preprocessor state restore',
                       'PCH main state save', 'PCH preprocessor state save', 'PCH pointer reallocation', 'PCH pointer sort',
                       'phase setup', 'phase parsing', 'phase lang. deferred', '|name lookup', '|overload resolution',
                       'template instantiation', 'phase opt and generate', 'phase last asm', 'phase finalize', 'symout']:
            if metric in data:
                user, _, wall = data[metric]
                lines.append(f'| {row["label"]} | {metric.lstrip("|")} | {user[0]:.3f} ({user[1]}%) | {wall[0]:.3f} ({wall[1]}%) | {rss[1] if rss and metric=="TOTAL" else ""} | {load([row]) if metric=="TOTAL" else ""} |')
        if not data:
            user = re.search(r'User time \(seconds\): ([0-9.]+)', log)
            lines.append(f'| {row["label"]} | TOTAL (external timer; Clang trace below) | {user[1] if user else "—"} (100%) | {row["seconds"]:.3f} (100%) | {rss[1] if rss else "—"} | {load([row])} |')
            trace = next((r for r in ROWS if r['type']=='clang_trace' and r['label']==row['label']), None)
            if trace:
                total = trace['seconds'].get('Total ExecuteCompiler', 1)
                for name in ['Total ExecuteCompiler', 'Total ReadAST', 'Total Frontend', 'Total InstantiateClass',
                             'Total InstantiateFunction', 'Total Backend', 'Total OptModule']:
                    if name in trace['seconds']:
                        seconds = trace['seconds'][name]
                        lines.append(f'| {row["label"]} | {name} (trace, overlapping) | — | {seconds:.3f} ({100*seconds/total:.1f}%) | | |')
    return '\n'.join(lines)


def render():
    output = '''# GCC app-target PCH investigation

Research for the owner; no product change or PR is proposed by this measurement.

Machine: bantou, Intel i5-13500 (20 logical CPUs). GCC 13.3.0, clang 18.1.3,
CMake 3.28.3, Unix Makefiles, 8 build jobs. Commit `51d22ad4aa4cfe4e459534c902fb16cde48a2da3`.
All timed samples use `CCACHE_DISABLE=1`; both CMake compiler launchers are explicitly empty
and their caches are recorded. Times exclude build-slot admission and quiet waiting.
Each sample waits for load1 < 2 and no visible compiler/linker/make, polling every 30 s,
with a 20 minute fallback that is flagged per sample. **The sandbox exposes only its own PID
namespace: foreign host compiler counts cannot be established.** Recorded visible counts
are not proof that the host was compiler-free. Load averages remain host-wide.
The requested last three lines of `~/.local/state/tcbuild.log` are captured, but that file is
read-only here; this sandbox's guard admissions appear in each raw command log instead.
Negative deltas mean faster. Ranges are min–max, not confidence intervals.

## Task 1: GCC M2

30 generated classes, 32 ordinary app TUs plus the icon TU; core prebuilt with core PCH AUTO
(default OFF on Linux). Five alternating OFF/ON rounds per configuration, three actions.
Shared.h reaches five TUs (three Widget headers plus tcApp/main). Clean removes only app
objects/PCH; all timed app builds check the core artifact snapshot and reject core compile output.
The O0 configuration appends `-O0` to the app target after `-O2 -g -DNDEBUG`; core stays
RelWithDebInfo. This uses a scratch CMake target option, not a product change.
It measures an ordinary app, not the real hot-reload guest.

'''+matrix(['gcc-RelWithDebInfo', 'gcc-Debug', 'gcc-O0'])+'''

## Task 2: compiler costs, memory and page cache

Exact compile commands come from compile_commands.json, preserving all TU flags and the
CMake PCH include/validation options. Only the output path changes; `-ftime-report` and
`/usr/bin/time -v` are added. These are diagnostic runs (n=1 per TU/state), not the M2 samples.
Widget0 is the small representative TU; tcApp includes all 30 Widget headers and instantiates
their shared_ptr construction. PCH construction is also profiled. Raw reports are retained.
Clang trace percentages use ExecuteCompiler wall time; per-phase user time is not
available from that trace. External timer totals include compiler-driver overhead.
GCC phase totals contain subcategories: name lookup, template instantiation and PCH restore
must not be added to phase totals. "PCH restore" is GCC's reported restore category;
it does not isolate mmap or page-fault system-call time.

'''+profiles()+'''

PCH cache experiment: the target file alone is read for warm samples, or fsynced then given
POSIX_FADV_DONTNEED for cold samples. No sudo or global cache drop. fincore is unavailable;
mincore records resident/total pages after the operation without faulting file pages in.
These are three runs per mode and configuration. The same profiled TU command is used.
Scratch storage is ZFS: the operation targets file pages, not ZFS ARC or hardware storage caches.
A zero mincore count would establish file-page eviction, not physical-disk coldness.
Here the cold-request residency remains nonzero: the requested fadvise operation did not
establish a cold file. These are operation timings, **not a verified warm/cold comparison**.

| Config | Mode | n | Median [range] s | Start load / note | Resident pages / total (each run) |
|---|---|---:|---:|---|---|
'''
    for prefix in ['gcc-RelWithDebInfo', 'gcc-O0']:
        for mode in ['warm', 'cold']:
            rows = values(prefix+'-on-Widget0.cpp-profile-'+mode+'-[1-3]')
            residency = '; '.join(str(r.get('fincore')) for r in rows)
            title = 'cold request; eviction not established' if mode == 'cold' else mode
            output += f'| {prefix} | {title} | {len(rows)} | {cell(rows)} | {load(rows)} | {residency or "—"} |\n'
    output += '''
## Task 3: clang control

Same fixture, core/default PCH, uncached settings, actions and alternating rounds as task 1.
C sources still use the native GCC compiler. Debug M2 and O0 M2 are optional and were not run;
Debug PCH size is measured separately without a complete Debug app/core prebuild.

'''+matrix(['clang-RelWithDebInfo'])+'''

## Task 4: compatibility, disk and small app

The tiny cases use GCC 13.3, RelWithDebInfo, ccache disabled with empty launchers,
and a generated one-Widget scratch app; build results include the link step.
These are correctness probes (n=1), not timed performance comparisons; their duration is not
used as evidence of speed. Full compiler/linker diagnostics remain in results.

| Case | App PCH | Build/link result | Evidence | Load note |
|---|---|---|---|---|
'''
    for row in ROWS:
        if row['type']=='command' and row['label'].startswith('case-') and row['label'].endswith('-build'):
            if row['label'] in EXCLUDED_PROBES:
                continue  # Invalid genex pilot; described explicitly below.
            log = (HERE/'results'/('gcc-pch-'+row['label']+'.log')).read_text()
            error = next((line.strip() for line in log.splitlines() if 'error:' in line or 'multiple definition' in line or 'undefined reference' in line), '')
            if 'error:' in error:
                error = 'error:'+error.split('error:', 1)[1]
            elif 'multiple definition' in error:
                error = error[error.index('multiple definition'):].split(';', 1)[0]
            setting = 'CXX-scoped replacement' if 'scoped' in row['label'] else ('ON' if '-on-build' in row['label'] else 'OFF')
            link = f'[log](results/gcc-pch-{row["label"]}.log)'
            output += f'| {row["label"]} | {setting} | {"built and linked" if row["returncode"]==0 else "failed"} | {error.replace("|", "/")} {link} | untimed correctness probe |\n'
    output += '''
The initial CXX-scoping probe had an experiment-script error: an unescaped `>` in the
generator expression generated a literal `#include >` for C. Its failed log is retained
as `gcc-pch-case-c-scoped-build.log`, excluded above, and the corrected case is rerun.
The copied STB write header with STBIW_STATIC still defines public global variables;
both OFF and ON fail to link, so this is a baseline duplicate-implementation problem,
not a PCH-specific regression. A separate STB_IMAGE_STATIC case tests a private implementation.

The private STB image case links OFF and fails ON with duplicate `stbi_failure_reason`
and other public definitions. The forced header arrives before STB_IMAGE_STATIC can
select private linkage; the copied header's implementation still expands. The names
case similarly builds OFF but becomes ambiguous ON because tc::Color is newly visible.
For sources requiring independent names or pre-include macros, the verified baseline is:

```sh
cmake --preset linux -DTC_EXP_APP_PCH=OFF
```

CXX-only scoping fixes the C-source probe. The scratch replacement below clears the
unscoped list before adding a language-scoped header; `$<ANGLE-R>` is required inside
the generator expression. This is CMake configuration; no tcApp API controls PCH scoping.

```cmake
set_property(TARGET ${PROJECT_NAME} PROPERTY PRECOMPILE_HEADERS "")
target_precompile_headers(${PROJECT_NAME} PRIVATE
  "$<$<COMPILE_LANGUAGE:CXX>:<TrussC.h$<ANGLE-R>>")
```

ObjC++ (.mm): **reasoning only**. Non-Apple source discovery excludes .mm/.m, so a Linux
pass would not validate it. On Apple CMake generates a separate PCH for each compile language;
C++ and ObjC++ PCH files are not interchangeable. Mixed-language targets incur another PCH
producer and must preserve language-specific flags/framework imports. No macOS test was run.
The hot-reload guest also uses an unscoped `<TrussC.h>` PCH, and its source list contains app
sources other than main: the C-language risk applies there too (reasoning from CMake).

Disk sizes below are actual PCH outputs before cleanup; OFF creates no app PCH.

| Compiler / config | App PCH bytes | MiB | ccache | Load note |
|---|---:|---:|---|---|
'''
    for row in ROWS:
        if row['type']=='pch_size':
            output += f'| {row["label"]} | {row["bytes"]} | {row["bytes"]/1024**2:.2f} | disabled | size, not a timed sample |\n'
    output += '\nSmall app: copied emptyExample; two ordinary TUs plus icon, core prebuilt. Five alternating rounds.\n\n'+matrix(['small-RelWithDebInfo'])+'\n'
    output += '''
## Interpretation and recommendation

The earlier GCC incremental slowdown did **not** reproduce. Across the three configurations,
PCH ON reduces cpp/header-update medians by about 18–27%; clean gains are only 1–8%.
The RelWithDebInfo clean ranges overlap substantially. These are load-gated shared-host
observations, not proof that earlier differences were caused only by load: host compiler
visibility is unavailable, and only five pairs were measured.

For GCC RelWithDebInfo Widget0, parsing falls from 4.23 s to 0.19 s, including a 0.17 s
PCH main-state restore. Template instantiation still costs 2.60 s (versus 3.80 s OFF),
the deferred-language phase remains 2.91 s (versus 3.06 s), and optimization/generation
remains 4.12 s (versus 3.59 s). PCH does not cache the resulting object code. Fresh GCC
PCH production takes 11.25 s internally: main-state save is 2.73 s, pointer reallocation
1.58 s and pointer sorting 2.67 s (nested within the producer parsing phase).
That serial producer precedes app TUs and limits clean-build savings. With only two
ordinary emptyExample TUs plus its icon, ON is **86.1% slower** (21.125 versus 11.353 s).

Clang's actual CMake producer command includes `-fpch-instantiate-templates`.
Its Widget0 trace shows function-template instantiation dropping from 2.768 s to 0.057 s,
class instantiation from 2.109 s to 0.110 s, and frontend work from 5.450 s to 0.686 s;
backend work stays near 2.12/2.02 s. The producer is 6.50 s and the PCH is 91.3 MiB,
versus GCC's 486.7 MiB. Clang Widget0 peak RSS falls from 640864 to 293956 KiB;
GCC stays near 1175044/1139908 KiB. These measurements are consistent with Clang moving
more header-template work into its PCH, while GCC retains substantial per-TU template
work and pays more to serialize its header state. The compiler controls use their real
CMake PCH flags; they do not isolate identical PCH implementation capabilities.

**Recommendation for GCC: keep app PCH OFF as the general default.** It is a useful
opt-in for homogeneous C++ apps with repeated edits, but does not offer a substantial
RelWithDebInfo clean win here, nearly doubles small-app clean time, and adds roughly
half a GiB per app/configuration. Forced includes also change source-name and macro
visibility and break unscoped C sources. Matching the hot-reload guest's existing PCH
does not remove these compatibility costs. Any adoption needs an explicit language/source
policy; this investigation changes neither the app default nor the guest implementation.

## Reproduction and evidence

`gcc_pch.py` is the serial driver and `summarize_gcc_pch.py` renders these tables.
Bootstrap commands and all phase commands are listed in GCC-PCH-RUN.md. Expanded commands,
compile databases, launcher caches, load data, guard-log tails and exit statuses are in
`results/gcc-pch.jsonl`; individual logs use the `gcc-pch-` prefix. Results are ignored.
Missing cells mean not measured, never a zero-cost operation. No other build/test gate or
reference regeneration is run during this research-only experiment.
Archive an existing study's gcc-pch-prefixed evidence before rerunning; the driver rejects
mixing new samples into an already-measured phase.
'''
    validation = next((row for row in reversed(ROWS) if row['type']=='validation'), None)
    cleanup = next((row for row in reversed(ROWS) if row['type']=='cleanup_final'), None)
    if validation:
        output += f'\nFinal audit: {validation["timed_samples"]} successful timed samples '
        output += f'({validation["m2_and_small_samples"]} M2/small, {validation["diagnostic_samples"]} diagnostic), '
        output += f'{validation["core_checks"]} core-invariance checks, '
        output += f'{validation["quiet_timeouts"]} quiet-timeout fallbacks. '
        output += f'The maximum observed .verification logical size was {validation["max_observed_verification_bytes"]:,} bytes '
        output += f'(<5 GB); minimum observed free space on / was {validation["min_observed_root_free_bytes"]/1024**3:.2f} GiB.\n'
    if cleanup:
        output += '\nCleanup complete: every generated project/build was removed, including .verification/bs/bin and cli-build; '
        output += 'core/build-linux contents were emptied while preserving its symlink. '
        output += 'Pre-existing verification data was preserved. The pinned shader compiler still matches its required hash.\n'
    (HERE/'GCC-PCH.md').write_text(output)


if __name__ == '__main__':
    render()
