## Follow-up 1

Owner request 2026-12-03: keep GCC app PCH measurements with ccache OFF and ON
separate, and measure linked binary size. This adds to the original
[GCC-PCH-RUN.md](GCC-PCH-RUN.md#gcc-app-pch) and
[GCC-PCH.md](GCC-PCH.md); neither original section is replaced.

The new serial driver is gcc_pch_followup.py. It reuses gen_app.py unchanged,
common.app_clean/core_snapshot, gcc_pch.quiet/disk_check and m4.parse_stats.
summarize_gcc_pch_followup.py joins the previous OFF samples with the new ON
samples and classifies each ccache invocation from its diagnostic log.

All projects, app/core build directories, strip copies and private caches are
under .verification/bs/followup1. A source facade contains symlinks to the
unchanged core source and a real, private core/build-linux. This keeps the Unix
Makefiles shared-core ownership mechanism and its generated files in scratch,
without editing product CMake or using the ordinary core/build-linux directory.
The facade has an archival version string copied from git describe. The existing
tools/bin/trusscli guard is used through tcbuild.sh; no CLI bootstrap is needed.
The pinned shader compiler is checked before generation; nothing is downloaded.

Every configure, generation and build goes through
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh. The inner Python process overrides
the guard's exported shared cache path BEFORE executing CMake or the build:

```text
CCACHE_DIR=<scratch>/<compiler>-<config>-<variant>-cache
CCACHE_CONFIGPATH=<scratch>/ccache.conf
CCACHE_SLOPPINESS=pch_defines,time_macros
CCACHE_MAXSIZE=700M
CCACHE_LOGFILE=experiments/build-speed/results/<sample>.ccache.log
```

The private config sets max_size=700M, base_dir empty, hash_dir=false, following
m4.py's private-cache behavior. Both CMAKE_C_COMPILER_LAUNCHER and
CMAKE_CXX_COMPILER_LAUNCHER are explicitly ccache, checked in CMakeCache and
retained with the complete compile database. CCACHE_DISABLE is removed after
guard admission for cache-enabled commands. ccache statistics are read using
--print-stats immediately before/after each command in the same environment.
The shared build-cache/ccache is neither queried nor cleared by the experiment.

Five alternating rounds execute OFF cold/warm/cpp/header, then ON
cold/warm/cpp/header. Core is prepared outside timing after every tree switch.
Each cold sample deletes only its own private cache and app objects/PCH/deps;
warm repeats app cleaning with the populated cache. Touches preserve contents:
Widget0.cpp changes one TU timestamp; Shared.h reaches five ordinary TUs.
Core artifact snapshots and compile-output checks reject core rebuilding during
the timed samples. The icon TU is counted separately in cache diagnostics.

Timing starts inside the guard after quiet waiting. The gate polls every 30 s
for load1 < 2 and no visible compiler/linker/make, falling back after 20 min with
a flag. Each sample records load1/5/15, visible foreign process count/list,
visibility limitation, requested state-log tail, wait seconds and disk bounds.
As before, each tool execution has a sandbox PID namespace: host-wide foreign
compiler quietness cannot be verified. Loadavg is host-wide. The requested state
log is read only; the guard's own admission message is retained in command logs.

Commands from the repository root:

```bash
python3 -m py_compile experiments/build-speed/gcc_pch_followup.py \
  experiments/build-speed/summarize_gcc_pch_followup.py
python3 experiments/build-speed/gcc_pch_followup.py \
  > experiments/build-speed/results/gcc-pch-followup1-driver.log 2>&1
python3 experiments/build-speed/gcc_pch_followup.py --sizes-only \
  > experiments/build-speed/results/gcc-pch-followup1-normalized-driver.log 2>&1
python3 experiments/build-speed/summarize_gcc_pch_followup.py \
  > experiments/build-speed/results/gcc-pch-followup1-summary.log
git diff --check
git diff --name-only
```

The normalized-size command is queued by a Python subprocess after the first
driver's complete record. It is sequential, with no overlapping build workloads.
The first driver was already running when the binary-comparison method was
refined: its preliminary binary records use variant-specific project paths.
Those are retained, excluded from the final size table and superseded by labels
ending in -binary. The final driver source incorporates the refinement directly,
so a fresh ordinary run produces normalized binary records without the extra
--sizes-only pass. The summarizer's ccache log parser was corrected for this
installation's single-bracket timestamp/PID format before its results were used.
Neither refinement changes a timed cache sample.

For the final size comparison, the same binary-app project/path/target is reused
OFF then ON; app objects/PCH/deps are removed between builds. Both launchers are
empty and CCACHE_DISABLE=1. SOURCE_DATE_EPOCH=1796256000 freezes CMake build-time
macros and avoids timestamp-string differences. Scratch CMake appends only
target_link_options(... -Wl,-Map=${CMAKE_BINARY_DIR}/link.map), to retain actual
discarded input sections. No PCH/config/optimization flags are manually replaced.
GCC and clang++-18 each build RelWithDebInfo and Debug with the corresponding
core configuration and default core PCH AUTO. These size builds are untimed.

Evidence per binary: executable bytes; GNU size text/data/bss; strip --strip-all
on an owned scratch copy and its size/SHA256; summed app .o bytes (icon included,
PCH excluded); nm -C --size-sort --print-size; readelf -SW; linker map; per-object
COMDAT group counts, duplicate signatures and one symbol's object/link copies.
The actual build output is never stripped. Executables are linked, never launched.

Raw data, expanded commands, logs and derived tables are ignored under results/.
The final numerical conclusions and cleanup audit are added below after all runs.

Final results and checks:

- Required RelWithDebInfo and optional Debug both completed: 80 successful
  timed cache samples, five per config/variant/action, in the requested alternating
  order. All 80 core snapshots and compile-output checks passed. Both launchers
  were verified ccache in all four cache configurations.
- All cold/warm cache counters match the per-invocation logs. Cold OFF has 32
  misses plus one uncacheable icon; cold ON has 33 misses plus that icon. Warm
  OFF/ON have 32/33 direct hits, zero misses, plus the icon. The ON count includes
  the PCH producer; all 32 ordinary PCH users hit. Touches hit 1/1 and 5/5. The
  icon itself never hits, including when it consumes the PCH. No preprocessed hits.
  The base sloppiness works, so the conditional mtime/ctime relaxation was not run.
- ccache ON warm-clean medians OFF/ON are 1.918/13.002 s (RelWithDebInfo) and
  2.180/12.142 s (Debug). Cold medians are 62.062/62.552 s and 48.515/49.175 s,
  with overlapping ranges. The full median/min–max table includes the original
  ccache OFF numbers, clearly separated. General GCC app PCH OFF remains the
  recommendation, now strengthened for warm-cache workloads.
- Four normalized binary pairs passed core-artifact invariance checks. Final
  `size`, ELF bytes, stripped bytes, object sums and COMDAT counts are in GCC-PCH.md.
  All stripped hashes differ. GCC Debug retains another set of private shader
  strings from the icon TU; COMDAT duplicate functions are coalesced, but private
  data, per-TU initialization and DWARF can remain. The linked binary is not
  byte-identical or generally size-identical merely because PCH caches compiler
  state. No claim of runtime equivalence was tested.
- Four additional, guarded/load-gated GCC icon diagnostics use exact compile
  database commands with only the object output changed, plus /usr/bin/time -v.
  OFF/ON wall times are 0.024/4.669 s (RelWithDebInfo) and 0.028/3.792 s (Debug).
  These n=1 compiler-only probes are separate from the app timing medians. The
  icon's assembly directive prevents caching; forced TrussC inclusion explains a
  measured cost that remains in warm builds, alongside PCH/cache lookup work.
- No quiet fallback occurred across all 84 timed commands. Start load1 ranged
  1.19677734375–1.99658203125; every start had zero *visible* compiler processes
  and exactly three requested state-log lines. Foreign host process counts remain
  unavailable, so the full host compiler-quiet condition is unverified.
- Maximum observed verification logical size: 2,914,562,254 bytes (<5 GB).
  Minimum observed free disk on /: 101,719,080,960 bytes (94.73 GiB, >15 GiB).

Evidence audit command:

```bash
python3 experiments/build-speed/audit_gcc_pch_followup.py \
  > experiments/build-speed/results/gcc-pch-followup1-audit.log
```

The read-only auditor checks all 80 sample labels/order, core checks, statuses,
noise/log fields, exact counter patterns, logged producer results, four normalized
pairs, object counts, actual duplicate-symbol/link probes, four pair core checks,
four diagnostics and scratch removal. It passed. The JSON audit and full text log
are retained. Expanded guarded commands and complete configuration/compile data
are in gcc-pch-followup1.jsonl; the normalized environment also records compiler,
CMake, ccache versions and the existing real trusscli binary's SHA256.

Evidence-parser fixes: concurrent ccache writes sometimes interleave within one
line, so the summarizer parses complete timestamp/PID markers rather than fixed
line offsets. The preliminary COMDAT parser captured numeric section indices
instead of group signatures; it was corrected to match the signature after the
`.group` name before normalized measurements. Preliminary counts are explicitly
excluded. Neither issue blocked or changed a build sample. The final source
keeps the corrected parsing and normalized binary procedure.

After all measurement processes exited successfully, the summarizer compressed
full link maps and nm listings with gzip to keep evidence small. It can reread
compressed evidence. This compression ran after timing/cleanup and adds no sample
noise. No executable, object, PCH, generated project or ccache content is retained.

Cleanup completed in both the initial and normalized passes. Deleted all owned:

- `.verification/bs/followup1/cache-{RelWithDebInfo,Debug}-{off,on}` projects,
  their app build trees, objects/PCH and linked outputs;
- preliminary `clang-{RelWithDebInfo,Debug}-{off,on}` projects/builds/outputs;
- reused `binary-app` project/build/output after each normalized compiler/config;
- private source facade and its real `source/core/build-linux`, generated core
  outputs and source symlinks;
- every `fu1-*-cache` private ccache, `unused-cache`, private config,
  stripped-copy executable and icon-diagnostic object;
- the final followup1 directory and empty `.verification/bs` parent.

Pre-existing verification directories remain. Product core/build-linux and the
trusscli guard/binary were not replaced or used as scratch destinations. No lock
file was directly accessed; all builds used the required guard. The owner's
requested read-only state log was never edited by this experiment.

Not measured: foreign host compiler quietness (PID namespace), content-changing
edits/mixed cache-hit workloads (the task specifies touch), extra ccache
sloppiness (not needed), an icon excluded from PCH (would be another experiment),
Clang ccache timing (GCC-only task), repeated statistical binary-size samples
(one linked binary per cell), or runtime/GUI behavior (no display requested).
No network, download, install, sudo, product/vendor edit, commit or PR occurred.

Final source/artifact checks also passed: all three added Python scripts compile;
compressed nm evidence can be reread by the summarizer; git diff --check is clean;
git diff --exit-code -- core tools addons REPORT.md confirms product/vendor and
root REPORT.md are unchanged. Owned Python bytecode from syntax checks was removed.
The new evidence set is approximately 60.7 MB after compressing 16 nm listings
(preliminary plus normalized) and eight full normalized link maps. The small
validation record is results/gcc-pch-followup1-validation.json.
