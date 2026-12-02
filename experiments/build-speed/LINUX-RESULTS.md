# Linux build-speed follow-up

Measurement dates: 2026-12-02–03 JST. Checkout: `w-legacy-3`, branch `exp/build-speed`, commit `583ae0b02`. Machine: bantou. CPU: Intel Core i5-13500, 20 logical CPUs. GCC 13.3.0 (Ubuntu 13.3.0-6ubuntu2~24.04.1), Clang 18.1.3 (`clang++-18`, Ubuntu 1ubuntu1), CMake 3.28.3, ccache 4.9.1. Clang selections change the C++ compiler; C compilation remains GCC 13.3 via native `cc`. Unix Makefiles throughout; no downloads, installs, display sessions, or product-source changes.

All measured builds use RelWithDebInfo and `-j 8`. Every configure/build runs through `/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh`. Timing excludes guard admission wait. Another worker builds concurrently; each sample records `uptime` immediately before and after. Results are observations under shared load, not isolated-machine benchmarks. Negative deltas mean faster.

M2 and unity use `CCACHE_DISABLE=1` and explicitly empty C/C++ compiler launchers. M4 unsets `CCACHE_DISABLE`, configures the ccache launcher, uses a private cache, clears it after the core prebuild, and resets counters before the second build. M3 reference measurements also disable ccache for an uncached reference.

The fixture has 30 Widget sources plus `tcApp.cpp` and `main.cpp` (32 ordinary app TUs), and a generated icon source. `Shared.h` is included directly by exactly three Widget headers and reaches five app TUs through `tcApp.h`. All 80 timed M2/M4 app builds passed the core-rebuild checks. Core-PCH-ON prebuilds completed with both compilers; M2 excludes that compilation, and the clean-core references use AUTO/OFF.

## M2 — GCC 13.3

Thirty generated classes; RelWithDebInfo, `-j 8`, ccache disabled, C/C++ launchers empty. Three rounds in core/app order off/off → off/on → on/off → on/on. Core is prebuilt and checked unchanged after every timed app build. Percentages compare medians with core/app off/off for this compiler.

| Core PCH | App PCH | n | App clean s (Δ) | One cpp s (Δ) | Shared header s (Δ) | Load 1 min range |
|---|---|---:|---:|---:|---:|---:|
| off | off | 3 | 93.804 (+0.0%) | 15.467 (+0.0%) | 22.271 (+0.0%) | 7.78–16.39 |
| off | on | 3 | 85.300 (-9.1%) | 18.773 (+21.4%) | 26.330 (+18.2%) | 7.46–15.43 |
| on | off | 3 | 104.165 (+11.0%) | 14.844 (-4.0%) | 18.529 (-16.8%) | 6.96–17.58 |
| on | on | 3 | 107.527 (+14.6%) | 17.666 (+14.2%) | 26.828 (+20.5%) | 7.55–16.78 |

Sample ranges in seconds (clean / cpp / shared):

- off/off: 81.005–115.966 / 13.654–27.420 / 17.770–29.822.
- off/on: 82.002–116.677 / 17.230–19.542 / 16.082–26.414.
- on/off: 75.837–117.512 / 13.586–21.348 / 16.789–31.441.
- on/on: 81.331–121.295 / 12.236–18.025 / 14.710–27.824.

App-PCH changes holding core PCH fixed (clean / cpp / shared): off: -9.1% / +21.4% / +18.2%; on: +3.2% / +19.0% / +44.8%.

## M2 — Clang 18.1.3

Thirty generated classes; RelWithDebInfo, `-j 8`, ccache disabled, C/C++ launchers empty. Three rounds in core/app order off/off → off/on → on/off → on/on. Core is prebuilt and checked unchanged after every timed app build. Percentages compare medians with core/app off/off for this compiler.

| Core PCH | App PCH | n | App clean s (Δ) | One cpp s (Δ) | Shared header s (Δ) | Load 1 min range |
|---|---|---:|---:|---:|---:|---:|
| off | off | 3 | 54.604 (+0.0%) | 9.099 (+0.0%) | 12.964 (+0.0%) | 6.69–15.60 |
| off | on | 3 | 36.397 (-33.3%) | 4.959 (-45.5%) | 7.313 (-43.6%) | 6.90–14.18 |
| on | off | 3 | 64.945 (+18.9%) | 9.312 (+2.3%) | 19.431 (+49.9%) | 8.06–15.46 |
| on | on | 3 | 40.754 (-25.4%) | 5.195 (-42.9%) | 8.399 (-35.2%) | 9.49–14.33 |

Sample ranges in seconds (clean / cpp / shared):

- off/off: 54.532–91.810 / 8.847–14.930 / 12.531–21.719.
- off/on: 35.403–48.012 / 4.724–6.974 / 6.758–11.797.
- on/off: 57.774–95.680 / 9.019–14.512 / 13.921–24.481.
- on/on: 38.144–49.766 / 5.164–7.094 / 7.813–13.299.

App-PCH changes holding core PCH fixed (clean / cpp / shared): off: -33.3% / -45.5% / -43.6%; on: -37.2% / -44.2% / -56.8%.

## M4 — private ccache with app PCH on

RelWithDebInfo, `-j 8`, core PCH AUTO (off on Linux), app PCH ON. One cold/second pair per setting (`n=1` for each reported time). Cache contents are cleared after prebuild; counters are reset before the second build. Base sloppiness is `pch_defines,time_macros`; relaxed adds `include_file_mtime,include_file_ctime`. Clang also uses `-Xclang -fno-pch-timestamp`. Deltas compare second with cold in the same pair. Hits below are second-build-only.

| Compiler | Relax include times | Cold s | Second s | Δ | Hits (direct/preprocessed) | Misses | Other results | PCH call results on second build | Load 1 min range |
|---|---|---:|---:|---:|---:|---:|---|---|---:|
| GCC 13.3 | no | 129.370 | 28.829 | -77.7% | 33/0 | 0 | 1 unsupported_code_directive | 32/32 ordinary users hit; producer hit | 14.17–15.41 |
| GCC 13.3 | yes | 91.004 | 17.824 | -80.4% | 33/0 | 0 | 1 unsupported_code_directive | 32/32 ordinary users hit; producer hit | 11.20–20.97 |
| Clang 18.1.3 | no | 46.226 | 6.125 | -86.8% | 33/0 | 0 | 1 unsupported_code_directive | 32/32 ordinary users hit; producer hit | 12.23–13.07 |
| Clang 18.1.3 | yes | 66.326 | 11.105 | -83.3% | 33/0 | 0 | 1 unsupported_code_directive | 32/32 ordinary users hit; producer hit | 18.66–19.68 |

All four second builds cached the PCH producer and all 32 ordinary app PCH users. The generated icon source also uses PCH, but its `.incbin` directive produces `unsupported_code_directive` and stays uncacheable. Include-time relaxation added no cache coverage in these samples. Full source-to-result mappings are retained in the ccache logs and [source audit](results/linux-cache-source-audit.jsonl). Both builds use the same configuration and generated sources.

## Core unity — GCC 13.3

Fresh standalone core build directory for each attempt; target `TrussC`, RelWithDebInfo, `-j 8`, core PCH AUTO (off), `CCACHE_DISABLE=1`, both compiler launchers empty. Order: normal → default unity → batch 16, repeated once; a failing variant is stopped after its first attempt. Build times exclude configure and guard admission; configure is shown separately. Default unity uses CMake’s default batch size 8, verified from the generated include lists.

| Variant | Successful/attempted | Configure median s | Core build median s | Δ vs normal | Load 1 min range | Status |
|---|---:|---:|---:|---:|---:|---|
| normal | 2/2 | 2.534 | 135.089 | +0.0% | 11.52–18.28 | built |
| default | 0/1 | 2.610 | failed after 59.390 | — | 13.26–16.80 | compile failed; no retry |
| batch16 | 0/1 | 2.019 | failed after 66.673 | — | 11.56–13.40 | compile failed; no retry |

First errors for `unity-default-r1-build` ([full log](results/linux-20261202T135409Z-unity-default-r1-build.log)):

```text
core/include/stb/stb_image.h:989:37: error: macro "stbi__err" requires 2 arguments, but only 1 given
core/include/stb/stb_perlin.h:96:22: error: redefinition of ‘unsigned char stb__perlin_randtab [512]’
core/include/stb/stb_perlin.h:141:22: error: redefinition of ‘unsigned char stb__perlin_randtab_grad_idx [512]’
core/include/stb/stb_perlin.h:179:14: error: redefinition of ‘float stb__perlin_lerp(float, float, float)’
core/include/stb/stb_perlin.h:184:12: error: redefinition of ‘int stb__perlin_fastfloor(float)’
```

First errors for `unity-batch16-r1-build` ([full log](results/linux-20261202T135409Z-unity-batch16-r1-build.log)):

```text
core/include/stb/stb_image.h:989:37: error: macro "stbi__err" requires 2 arguments, but only 1 given
core/include/tc/network/tcTcpServer.cpp:59:6: error: redefinition of ‘bool trussc::{anonymous}::setNonBlocking(socket_t)’
core/include/stb/stb_perlin.h:96:22: error: redefinition of ‘unsigned char stb__perlin_randtab [512]’
core/include/stb/stb_perlin.h:141:22: error: redefinition of ‘unsigned char stb__perlin_randtab_grad_idx [512]’
core/include/stb/stb_perlin.h:179:14: error: redefinition of ‘float stb__perlin_lerp(float, float, float)’
```

Both unity sizes combine [stb_impl.cpp](../../core/include/impl/stb_impl.cpp) with [tcCommandLine.cpp](../../core/include/tc/app/tcCommandLine.cpp) in the first C++ batch. `STB_IMAGE_IMPLEMENTATION` and `STB_PERLIN_IMPLEMENTATION` remain defined after the implementation TU; `tcCommandLine.cpp` then includes `TrussC.h`, which reaches the STB headers again. Their implementation sections expand twice, causing the first `stbi__err` macro-arity error and Perlin redefinitions. Both sizes also merge [tcTcpClient.cpp:28](../../core/include/tc/network/tcTcpClient.cpp#L28) and [tcTcpServer.cpp:59](../../core/include/tc/network/tcTcpServer.cpp#L59), whose anonymous-namespace `setNonBlocking` helpers become duplicate definitions in one TU. No exclusions, macro workarounds, vendor edits, or retries were applied. The generated batch lists are retained in [linux-unity-sources.jsonl](results/linux-unity-sources.jsonl).

## M3 — default clean reference

RelWithDebInfo, `-j 8`, core PCH AUTO (off on Linux), app PCH OFF, ccache disabled and launchers empty. Each sample clears both app/core build directories and times configure plus the whole core/empty-app build. This is a default reference, not a core-PCH-ON comparison. Clang selections change the C++ compiler; C compilation remains the native GCC `cc`.

| C++ compiler | n | Median s | Sample range s | Δ vs GCC | Load 1 min range |
|---|---:|---:|---:|---:|---:|
| GCC 13.3 | 3 | 114.975 | 104.854–150.913 | +0.0% | 8.29–15.42 |
| Clang 18.1.3 | 3 | 77.304 | 76.449–103.167 | -32.8% | 9.98–12.47 |

## Evidence and cleanup

The [guarded command manifest](results/linux-followup-20261202T135409Z.jsonl) contains all 41 expanded command arguments, per-command stdout log paths, exit statuses, and timings inside the guard. The two expected nonzero exits are the unity compile failures. M2/M3/M4 JSONL paths appear in those stdout logs; earlier smoke/CI records were excluded from these tables. [Validation records](results/linux-followup-validation.jsonl) check sample counts, actual PCH settings, compilers, empty launchers, cache results, load records, and unity batch contents. [CLI configuration evidence](results/linux-cli-configuration.jsonl) verifies all five runtime output directories under `.verification/bs/bin`, the source tree, and the scratch binary hash before deletion.

The [15-second disk log](results/linux-followup-disk.jsonl) observed a maximum `.verification` size of **1,728,123,180 bytes (1.728 GB; 1.609 GiB)**, including pre-existing verification data, below 5 GB. `.verification/bs` was deleted, all four private caches were removed, and the shared core build directory was emptied while preserving its symlink. Both monitoring processes exited successfully. The [cleanup record](results/linux-followup-cleanup.jsonl) retains sizes and symlink evidence. Product/vendor sources and HEAD remain unchanged; no commit or PR was made.

## Conclusions

- GCC app PCH changed clean medians by -9.1% with core PCH off and +3.2% with it on: no consistent clean-build win in this run.
- GCC app-PCH incremental medians were slower: +19–21% for one cpp and +18–45% for the shared header, under variable shared load.
- Clang app PCH reduced clean medians by 33–37%, one-cpp medians by 44–46%, and shared-header medians by 44–57% across both core settings.
- Core PCH built successfully on GCC and Clang; its clean-core speed benefit remains unmeasured because M2 prebuilds core and M3/unity use AUTO/OFF. App-side core-setting differences do not measure core compilation savings.
- ccache cached the app PCH producer and all 32 ordinary PCH users on both compilers; the generated icon's `.incbin` was the sole uncacheable call.
- Extra include mtime/ctime relaxation added no hit coverage here; base `pch_defines,time_macros` worked, with Clang's `-fno-pch-timestamp`. Cache timings are single pairs under changing load.
- Unity batch sizes 8 and 16 both fail on STB implementation-macro leakage and duplicate TCP helpers; no valid unity speedup can be reported.
- Default uncached M3 medians were 114.975 s GCC and 77.304 s Clang. Sample/load ranges qualify comparisons across groups and compilers.
