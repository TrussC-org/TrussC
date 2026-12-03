## Follow-up 2

Owner request 2026-12-03: measure warm ccache with real content edits and isolate
how much the generated icon TU contributes to app PCH costs. Research only;
no product change, commit or PR. This extends [GCC-PCH.md](GCC-PCH.md) and
[Follow-up 1](GCC-PCH-FU1.md); previous measurements remain separate.

The new serial driver is `gcc_pch_followup2.py`; the new evidence auditor and
table renderer is `summarize_gcc_pch_followup2.py`. They reuse the FU1 source
facade setup, build command and statistics parser, the original quiet/disk gate,
common app cleaning/core snapshots, and the existing generator unchanged.
The driver adds two scratch-only fixture options:

- `BS_ICON_SKIP_PCH` in generated CMake sets
  `set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/${PROJECT_NAME}_icon.cpp"
  PROPERTIES SKIP_PRECOMPILE_HEADERS ON)`. Full compile databases confirm
  that OFF has no forced PCH, ON applies it to all 32 ordinary TUs and the icon,
  and ON + icon skip applies it to the 32 ordinary TUs alone.
- `EditGroup.h` declares an inline constexpr float, used by `update()` in
  Widget0.cpp through Widget9.cpp. Only those implementation files include it;
  tcApp/main do not. Actual `.o.d` dependency files confirm exactly 10 dependent
  TUs on every round/variant. Widget20.cpp supplies the separate one-body edit.

All projects, builds, private caches and the read-only source facade live under
`.verification/bs/followup2`. The facade symlinks unchanged core sources but owns
a real `source/core/build-linux`, keeping Makefiles core ownership and generated
outputs away from product build directories. Each compiler uses three projects
and three private caches. One app's objects/PCH/output are retained at a time;
private caches survive all five rounds. GCC core outputs are deleted before the
Clang matrix; all owned scratch is deleted after both matrices.

The required GCC 13.3 and clang++-18 18.1.3 use RelWithDebInfo, Unix Makefiles,
30 generated classes and 8 parallel jobs. The recorded host is
`nextcloud-server`, Intel i5-13500, source commit
`12da38b6dbf516af7ca5f9b60adb148db4633062`. Earlier studies record a different
source commit; their timings are not pooled with this matrix. C uses GCC, as before. Core PCH stays
AUTO. Every generation, configure and build command goes through
`/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh`. Core is prebuilt outside timing
after each app-tree switch, with caching disabled for that untimed preparation.
Both configured C/C++ launchers remain `ccache`, verified in all CMake caches.

The inner process overrides the guard's shared-cache exports after admission:

```text
CCACHE_DIR=.verification/bs/followup2/<compiler>-<variant>-cache
CCACHE_CONFIGPATH=.verification/bs/followup2/ccache.conf
CCACHE_SLOPPINESS=pch_defines,time_macros
CCACHE_MAXSIZE=400M
SOURCE_DATE_EPOCH=1796256000
CCACHE_LOGFILE=experiments/build-speed/results/gcc-pch-followup2-<sample>.ccache.log
```

The private config sets max_size=400M, empty base_dir and hash_dir=false. The
smaller cap and removal of app outputs between variants control scratch usage;
counter checks detect any resulting cache eviction. The shared build-cache/ccache
is never queried, used or cleared. No extra sloppiness is added. All Clang variants add
`-Xclang -fno-pch-timestamp`, the PCH caching prerequisite documented by the
installed ccache manual (`/usr/share/doc/ccache/manual.html`, Precompiled headers)
and already used by `m4.py`. GCC flags are unchanged.

Five rounds alternate OFF, ON, ON + icon skip. For each variant/round:

1. Restore baseline source contents, prepare core, and build the full baseline
   outside timing to populate the private cache. Inspect header dependencies.
2. Remove app objects/PCH/dependencies only and time the warm clean build.
3. Restore/build baseline outside timing, replace Widget20::update's numeric
   constant with a unique value and time the body edit.
4. Restore/build baseline outside timing, replace EditGroup.h's constant with
   another unique value and time the header edit.

UUID-derived integer literals are new per sample, including across variants and
compilers. The JSONL records values and content SHA256; the final audit checks
all 60 values are distinct. Both constants affect compiled function bodies.
A fixed SOURCE_DATE_EPOCH freezes CMake TRUSSC_BUILD_* definitions when app
configuration is refreshed by core ownership switches. Per-round baseline
records hash every source and compile_commands.json; all source trees must
match, and each variant must retain identical compile commands across rounds.
Each action starts from the same baseline content and a populated cache; body
changes do not carry into the header case. Restoring a baseline may itself
trigger an untimed cache hit. No timestamp-only sample enters the FU2 tables.

Timing starts after guard admission and the quiet gate. The gate polls every
30 seconds for no visible compiler/linker/make and load1 < 2.0; after 20 minutes
it takes a flagged sample. Each sample records load1/5/15, visible process count
and list, requested state-log tail, wait/timeout and disk bounds. The sandbox's
PID namespace hides host foreign compilers; a zero visible count is not evidence
of host-wide compiler quietness. The state log is read only; guard admission is
also recorded in command logs. No lock file is directly touched by the driver.
Core timestamps/sizes and build output are checked for every timed sample.

ccache --print-stats runs immediately before/after each command under the same
private environment. Expected hits/misses/uncacheable are warm OFF 32/0/1,
warm ON and ON + skip 33/0/1 (including the PCH producer), body 0/1/0 and
header 0/10/0. Every mismatch is explicitly flagged, never silently dropped.
The auditor independently reconciles diagnostic invocation outcomes with
counters and verifies that edit invocations are exactly the intended sources.

A fresh run requires no existing followup2 scratch or final JSONL. Archive the
complete final evidence set before rerunning; the driver rejects mixed studies.

Commands from the repository root:

```bash
python3 -m py_compile experiments/build-speed/gcc_pch_followup2.py \
  experiments/build-speed/summarize_gcc_pch_followup2.py
python3 experiments/build-speed/gcc_pch_followup2.py \
  > experiments/build-speed/results/gcc-pch-followup2-driver.log 2>&1
python3 experiments/build-speed/summarize_gcc_pch_followup2.py \
  > experiments/build-speed/results/gcc-pch-followup2-summary.log
git diff --check
git diff --name-only
git diff --exit-code -- core tools addons
```

An initial setup-only pilot stopped on the ordinary-TU path assertion: the
compile database resolves the `.verification` symlink while the driver initially
compared its lexical path. Resolving both paths fixed the check. The pilot
contained no timed sample or explicit app build; its logs and JSONL are preserved with the
`gcc-pch-followup2-setup-pilot` prefix, and its owned scratch was removed before
the full run. The final script includes the correction.

A second preflight was stopped before its body-edit baseline command after
checking the local Clang PCH caching prerequisite above. It produced one GCC
warm-clean sample, which is excluded along with the rest of its evidence under
`gcc-pch-followup2-clang-preflight`. Owned scratch was deleted and the complete
matrix restarted with the Clang prerequisite enabled. These preflight timings
are excluded.

A third preflight revealed changing TRUSSC_BUILD_* command definitions on the
second round: the shared-core ownership switch reconfigures each app and updates
CMake timestamps. Its first 11 timed samples had correct immediate warm-cache
counters but lacked a fixed baseline across rounds. They are all excluded under
`gcc-pch-followup2-date-preflight`. That trial was stopped before its next build,
its scratch deleted, and the complete matrix restarted with SOURCE_DATE_EPOCH
and baseline fingerprints. No preliminary timing enters the final tables.

Raw evidence uses the ignored `results/gcc-pch-followup2` prefix: JSONL command,
configuration and sample records; per-command stdout and ccache diagnostic logs;
derived tables; per-invocation cache audit; and final validation JSON. Full
CMake caches and compile databases are retained in configuration records.

Limitations: host foreign-process visibility; five samples per cell on one
machine/workload; warm filesystem caches are uncontrolled; no runtime/GUI,
Debug, O0, other platform, cold ccache, or binary-size experiment in this pass.
Different project paths/target names are used by variants, as in FU1's timing
matrix. Absolute timing differences against earlier studies also include run
conditions; conclusions compare variants within this study. Ranges are min–max,
not confidence intervals. Separate PCH images and uncontrolled file-page
residency limit causal interpretation of the ON versus icon-skip body difference.
No network, download, install, sudo, product/vendor
edit, commit or PR is performed.


Final results and checks:

- All 90 timed app builds completed successfully, five per compiler/variant/action,
  in the requested alternating order. All 90 core artifact/output checks passed.
  Six configurations verify launchers and PCH scope; 30 actual dependency audits
  confirm exactly 10 header-dependent TUs. All 30 baseline source hashes match,
  each variant's compile database stays identical across rounds, and all 60 edit
  values are unique.
- All 1,340 timed compiler invocations reconcile with ccache counters: 980 direct
  hits, zero preprocessed hits, 330 misses and 30 uncacheable icon invocations.
  Every sample has its expected counters; none is flagged. PCH producers and all
  32 ordinary users hit in every warm clean. Only Widget20 misses for body edits;
  only Widget0–9 miss for header edits. The icon remains uncacheable without PCH.
- GCC warm-clean medians OFF/ON/ON + skip are 2.127/13.615/5.947 s; body edits
  11.470/8.961/11.861 s; header edits 23.983/18.903/18.792 s. Ordinary ON helps
  real edits about 22%; icon skip's body case is roughly flat versus OFF, while
  its 10-TU header case improves 21.6%. Icon skip removes 66.7% of the warm-clean
  penalty but leaves +3.820 s versus OFF.
- Clang warm-clean medians are 0.961/2.694/1.572 s; body edits 8.201/3.501/3.548 s;
  header edits 16.719/6.933/6.708 s. Both PCH variants improve real edits about
  57–60%. Icon skip removes 64.8% of the warm-clean penalty but leaves +0.611 s.
  Full ranges and deltas are in GCC-PCH.md. The general GCC OFF recommendation
  remains unchanged, so its existing Updated GCC recommendation paragraph was
  left intact; the new section distinguishes real misses from FU1's all-hit touches.
- Start load1 ranges 1.34912109375–1.98779296875; all visible process counts are
  zero, every sample has three requested state-log lines, and no timeout fallback
  occurred. Host foreign compiler visibility remains unverified.
- Maximum observed verification size is 2,918,079,346 logical bytes (<5 GB).
  Minimum root free space is 64,698,056,704 bytes (60.25 GiB, >15 GiB).
  Final pre-existing verification data is 209,680,364 logical bytes.

The first post-run audit detected four interleaved long ccache command records.
The final auditor uses short PID-tagged `Source file` records for TU identity,
reconciles every result with statistics, and checks source roles against the
recorded compile database when a command is incomplete. Raw records and the
incomplete-command flags are retained. This parser correction did not alter or
exclude any measured sample. The final audit passes all 90 samples and 1,340
invocations; its summary and validation JSON retain the counts above.

Cleanup completed after the driver exited 0. All owned items were removed:

- GCC and Clang OFF/ON/ON + skip generated projects, app build trees, objects,
  PCH files and linked executables;
- all six compiler/variant private caches, the unused configuration cache and
  private ccache.conf;
- source facade, source symlinks and its private core/build-linux outputs;
- followup2 and the empty .verification/bs parent; all three preflight scratch
  trees had already been deleted before their replacement run.

Pre-existing verification data remains. No executable, object, PCH, project or
private ccache is retained; raw text/JSON evidence stays under ignored results/.
No product build directory, shared cache or lock file was manually cleaned.

Final source checks passed: both new Python scripts compile, git diff --check is
clean, all 222 generation/configure/build commands have tcbuild admission logs,
product/vendor diffs are empty, the pinned shader compiler and existing trusscli
binary are unchanged, and removing the new section reproduces the entire prior
GCC-PCH.md byte for byte. The final check record is
`results/gcc-pch-followup2-final-checks.json`. Owned Python bytecode from this
pass was removed. No commit or PR was created.
