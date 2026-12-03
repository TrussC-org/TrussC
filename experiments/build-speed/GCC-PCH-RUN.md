## GCC app PCH

Bantou, Intel i5-13500, 20 logical CPUs; GCC 13.3.0, clang 18.1.3, CMake 3.28.3,
Unix Makefiles, 8 jobs; source commit 51d22ad4aa4cfe4e459534c902fb16cde48a2da3.
Every configure/build/compiler command uses tcbuild.sh. All timed samples use
CCACHE_DISABLE=1 and both compiler launchers empty; all 23 recorded CMake configurations
passed launcher checks. This follows the research-specific ccache instruction.

There are 162 successful timed samples: 120 M2 app builds, 10 small-app builds and
32 diagnostic compiler runs. All 130 app-build samples passed core artifact timestamp/size
and core-compile-output checks. The initial phase used existing assertions (30 samples);
later phases also wrote 100 explicit core_check records. Five alternating OFF/ON rounds
were completed for every required configuration and action.

The ordinary-app O0 configuration appends -O0 through target_compile_options after
RelWithDebInfo's -O2 -g -DNDEBUG. Core stays at -O2. Four compile-database audits verified
last optimization flags for both GCC/Clang OFF/ON configurations. This isolates optimization
level; it does not reproduce guest PIC, symbol-binding flags or guest definitions.
Core PCH remains AUTO, the Linux default OFF. Core preparation and build-slot admission
are outside app timing.

Before every timed sample, the driver polls ps -eo pid,ppid,comm,args and loadavg every
30 seconds, with the specified 20-minute fallback. All 162 starts had load1 < 2.0;
the maximum was 1.9990234375 and no timeout fallback occurred. Each sample records UTC
time, load1/5/15, visible compiler count, the last three requested tcbuild state-log lines,
ccache state and disk bounds. The PID-namespace limitation below prevents asserting that
the host was compiler-free.

Two driver issues and one probe refinement were handled without product edits:

- The first pilot clean sample changed libTrussC.a: switching separate Makefile app trees
  refreshed shared core ownership (#885) and relinked the archive. The pilot exited 1 and
  is excluded. Its evidence remains in gcc-pch-pilot.jsonl and gcc-pch-pilot-*.log.
  The correction prepares target TrussC outside timing after each tree switch, then
  snapshots core artifacts. Full-app warmups were unnecessary and removed.
- The first CXX-scope expression used a literal closing angle inside a generator expression,
  producing #include > for C. That failed probe is excluded explicitly. Escaping it with
  $<ANGLE-R> fixed the case; the retry linked and verified C has no forced PCH while C++ does.
- STB_IMAGE_WRITE_IMPLEMENTATION with STBIW_STATIC failed OFF and ON because the copied
  header still defines public global variables. This is a baseline conflict with core STB,
  not a new PCH regression. The additional STB_IMAGE_STATIC private-image case links OFF
  and fails ON with duplicate symbols, establishing a PCH-specific change.

GCC Widget0 parsing fell from 4.23 s to 0.19 s, with PCH restore only 0.17 s; template
instantiation and code generation remain per-TU costs. The GCC PCH producer took 11.25 s,
including substantial pointer sorting/reallocation/state saving, and serialized ahead of
app TUs. Clang's actual producer uses -fpch-instantiate-templates and its trace shows
substantially less repeated template work. GCC PCH files are approximately 480–487 MiB,
versus Clang's 91–92 MiB. The report distinguishes nested timer categories from phase totals.

## Decision ↔ change

| Decision point | Where implemented | How verified |
|---|---|---|
| GCC 30-class M2, RWD/Debug/O0, three actions, five alternating rounds | gcc_pch.py matrix/options/cfg; gen_app.py reused unchanged | 90 successful GCC M2 samples; medians/ranges/deltas in task 1 |
| Core prebuilt/default PCH; app-only timing | unmeasured TrussC preparation, check_build, common core_snapshot/app_clean reused | 130 app samples pass core-invariance and output checks |
| Quiet waiting and per-sample noise records | quiet/inner | 162 starts below load1 2; zero 20-minute fallbacks; PID limitation disclosed |
| ccache OFF and empty launchers | execute environment and cfg cache arguments | all samples disable ccache; 23 cache records have both launchers empty |
| App-only O0 resembling guest optimization | scratch CMake target option; inner scope audits | 4 audits: app/PCH last -O0, core last -O2; actual guest not driven |
| GCC TU phase/user/wall breakdown and peak RSS; PCH size/producer time | profile, exact compile database commands, -ftime-report, time -v | Widget0/tcApp and producer logs for RWD/O0; seconds/% and RSS in task 2 |
| File-specific warm/cold operation, 3 runs each | own-file read/fsync/posix_fadvise; mincore fallback | 12 runs recorded; residency unchanged, so true cold comparison not established |
| Clang TU comparison and M2 RWD control | matrix/profile, -ftime-report and -ftime-trace | 30 M2 samples; 10 traces cover RWD/O0 diagnostics and producers |
| C source and language-scoped replacement | scratch C probes and corrected c-scoped retry | OFF links, ON fails C PCH, corrected CXX-only replacement links; compile commands checked |
| Source without TrussC include / name clash | names probe | OFF links, ON Color ambiguity |
| Third-party implementation macro / compile and link outcomes | copied STB write and image headers in scratch only | write baseline fails both; private image links OFF, duplicate symbols ON |
| ObjC++ and guest PCH language behavior | GCC-PCH.md, reading trussc_app.cmake | reasoning only; Linux excludes .mm/.m; guest also has unscoped PCH |
| Disk sizes GCC/Clang RWD/Debug | profile, clang_debug_size | six PCH-size records, including additional O0 sizes |
| Copied emptyExample clean comparison | matrix small mode | 10 successful samples, OFF 11.353 s vs ON 21.125 s median (+86.1%) |
| Raw evidence, results and recommendation | results/gcc-pch.jsonl, individual logs/traces, GCC-PCH.md | count/flag/exit-status audit passed |
| Disk bounds and cleanup | disk_check, final cleanup | max observed .verification 2,400,524,228 bytes; minimum / free 95.06 GiB; all owned scratch deleted |

## Commands and results

Run from the repository root. Bootstrap configure and build both passed; the CLI configure
reported FETCHCONTENT_FULLY_DISCONNECTED unused, with no download attempted. All five
runtime output cache variables point into .verification/bs/bin, and the binary hash and
complete CLI cache are retained in the environment record. The pinned shader compiler and
tools/bin/trusscli guard were never replaced or bypassed.

```bash
mkdir -p .verification/bs/bin
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh env CCACHE_DISABLE=1 cmake \
  -S tools -B .verification/bs/cli-build -G 'Unix Makefiles' \
  -DCMAKE_BUILD_TYPE=MinSizeRel -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
  -DCMAKE_C_COMPILER_LAUNCHER= -DCMAKE_CXX_COMPILER_LAUNCHER= \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY="$PWD/.verification/bs/bin" \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG="$PWD/.verification/bs/bin" \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE="$PWD/.verification/bs/bin" \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY_RELWITHDEBINFO="$PWD/.verification/bs/bin" \
  -DCMAKE_RUNTIME_OUTPUT_DIRECTORY_MINSIZEREL="$PWD/.verification/bs/bin"
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh env CCACHE_DISABLE=1 \
  cmake --build .verification/bs/cli-build --parallel 8
python3 experiments/build-speed/gcc_pch.py --phase gcc-rel  # excluded pilot, exit 1
python3 experiments/build-speed/gcc_pch.py --phase gcc-rel  # corrected run, exit 0
python3 experiments/build-speed/gcc_pch.py --phase rest     # exit 0
python3 experiments/build-speed/gcc_pch.py --phase c-scoped # corrected probe, exit 0
python3 experiments/build-speed/gcc_pch.py --phase stb-image # probe driver exit 0
python3 experiments/build-speed/summarize_gcc_pch.py
python3 experiments/build-speed/results/gcc-pch-audit.py
python3 -m py_compile experiments/build-speed/gcc_pch.py experiments/build-speed/summarize_gcc_pch.py
git diff --check
git diff --name-only
```

The two follow-up probe phase commands were invoked sequentially by a checked Python
subprocess loop; gcc-pch-driver-probes.log retains its output. Each phase's expanded
CMake/build/compiler command, working directory, status and timing is in gcc-pch.jsonl.
The initial pilot generated its two fixtures through scratch trusscli directly; valid-run
and subsequent fixture generation is guarded too. No pilot timing enters any final table.

The inline Python evidence audit and retained results/gcc-pch-audit.py both passed: exact per-config/action counts, unique labels,
all timed statuses zero, load gates, three state-log lines per sample, launcher settings,
core checks, four O0 scope checks, ten Clang traces and all expected correctness outcomes.
The validation record retains these totals and disk observations; gcc-pch-audit.log records
the final read-only protocol, cleanup and handoff-format audit. Script syntax and diff
whitespace checks passed; git diff --name-only is empty (all delivered source files are new).
No performance assertion was used as a pass/fail test.

Cleanup used shutil.rmtree only for the owned ordinary .verification/bs directory and
common.clear_directory for the contents of core/build-linux, preserving the build symlink.
All generated GCC/Clang apps, tiny probes, copied emptyExamples, profile outputs and PCHs
had already been removed by the phases. Final deletion removed remaining bin/trusscli and
cli-build. Existing verification data (209,680,364 logical bytes after cleanup) was preserved.
The .verification symlink remains and the pinned shader compiler hash still matches.

## Not verified locally

- The sandbox exposes only its own PID namespace. ps cannot observe other workers' host
  compilers; recorded zero counts are visible counts, not proof of zero foreign processes.
  Host-wide load averages are available. A host-visible rerun would be needed for the full
  requested compiler-quietness condition.
- fincore is unavailable. mincore shows nonzero, unchanged residency after fsync plus
  POSIX_FADV_DONTNEED on the owned ZFS PCH file. All requested hint-operation trials were
  taken, but a genuinely cold PCH load was not established. No sudo/global cache drop,
  pressure eviction or replacement method was attempted. ZFS ARC/storage caches also remain.
- GCC reports PCH restore as a category; mmap syscall time is not separately isolated.
  Diagnostic timers are nested and introduce overhead; their elapsed times are not M2 samples.
- ObjC++ is reasoning only; no Apple SDK/OS was available. No Windows, Web, mobile or actual
  hot-reload guest target was built. Optional Clang Debug/O0 M2 matrices were not run; Debug
  PCH size and O0 TU diagnostics were taken. Apps were linked but not launched; no display,
  Xvfb or device was used or requested by this research Decision.

## Scope and risk

Nothing outside the approved research scope was implemented. No product/vendor source,
existing measurement source, generated API content or public behavior was changed. No
network, downloads, installations, sudo, git write command, commit or PR was performed.
The research-only restriction permits experiment edits only and forbids other build/test
gates during measuring. No core suite, docs/reference regeneration or API strict gate was
run; all tracked generated files remain exactly as in git. Regeneration would write outside
this experiment-only source scope and is unnecessary for these API-independent scripts.

Risk: medium — product integration is unchanged; hidden host processes and unsuccessful
cold-cache eviction limit how broadly the performance results can be inferred.

Suggested commit message: `doc: investigate GCC app PCH build costs`.
PR_DRAFT.md is a requested handoff artifact only; do not open a PR for this research.
