# clang 18 time-trace and empty-TU symbol profile

Measured commit `9db2e0ec7b8b5e3e78f594ef1b13f988524de8d8` on Linux x86_64,
2026-12-02, Intel Core i5-13500 (14 cores / 20 logical CPUs). Ubuntu clang
18.1.3 (1ubuntu1), GCC 13.3.0 (6ubuntu2~24.04.1), libstdc++ 13.
RelWithDebInfo: `-O2 -g -DNDEBUG -std=gnu++20`, `SOKOL_GLCORE`, no PCH.
The core used Makefiles, `-j4`; M1 used one compiler process; standalone checks
used four. Every configure/build/compile ran through `tcbuild.sh`.

Uptime/load samples: 21:34:15 JST `up 32 days, 21:38`, load `0.67, 0.41, 0.39`;
21:37:08 `up 32 days, 21:41`, load `3.64, 1.56, 0.81`;
21:38:57 `up 32 days, 21:43`, load `3.55, 2.01, 1.05`.
Another worker may be building at the same time; these are shared-machine data.
See [environment.json](environment.json) and [core-totals.json](core-totals.json).

## Scope and method

Built the complete core once, with `-ftime-trace -ftime-trace-granularity=50`
in CXX flags: 50 C++ traces, one additional untraced lz4 C TU. Selected the five
slowest C++ TUs by `Total ExecuteCompiler`. The build linked `libTrussC.a`.
Ninja was unavailable; the first Ninja configure failed before compiling.
No FetchContent dependencies were needed by the standalone core configure.
The existing shader compiler hash matched the tree's pin; no downloads occurred.

M1 contains only `#include <TrussC.h>`. `measure.py` takes the exact flags from
`tcGlobal.cpp` in this build's compile database, replacing source/output;
GCC changes compiler and drops only clang's tracing flags. Three serial full
compiles per compiler, no compiler launcher for these direct invocations.
The third clang run supplies the retained M1 trace. This slice does not measure
PCH, syntax-only M1 timing, user-app builds, or speedups from source changes.

## Five slowest core TUs and compiler phases

All phase values below are milliseconds. Frontend and Backend nearly partition
ExecuteCompiler. OptModule and CodeGenPasses overlap/nest inside Backend;
CodeGen Function occurs during the frontend. Do not sum the columns.

| TU | Total | Frontend | Backend | OptModule | CodeGenPasses | CodeGen Function |
| --- | --- | --- | --- | --- | --- | --- |
| tcMCP.cpp | 24788.6 | 9549.3 | 15171.7 | 5827.4 | 5867.5 | 1337.6 |
| tcWindowRuntime.cpp | 23225.7 | 7529.1 | 15644.6 | 6718.6 | 6761.4 | 1195.5 |
| tcGlobal.cpp | 21539.0 | 7433.7 | 14052.1 | 5896.3 | 5936.3 | 1134.7 |
| tcStandardTools.cpp | 16896.0 | 7809.7 | 9033.3 | 3162.2 | 3182.3 | 833.5 |
| tcAudio_impl.cpp | 14871.0 | 2834.4 | 12019.7 | 5689.3 | 5722.4 | 574.5 |

| Scope | Total ms | Frontend ms | Backend ms | Frontend / total | Backend / total |
| --- | --- | --- | --- | --- | --- |
| Top five (sum) | 101320.3 | 35156.2 | 65921.3 | 34.7% | 65.1% |
| M1 (third run) | 7790.1 | 5739.3 | 2013.1 | 73.7% | 25.8% |

The five heavy TUs spend about 65% in the backend; M1 spends about 74% in the frontend. M1 parsing `TrussC.h` itself takes 3327.8 ms; later frontend work also includes deferred template work and debug/type emission. The trace does not equate frontend time with parsing alone.

## Inclusive header parse times

`Source` durations include nested headers and template work performed while parsing. Rows overlap and origin sums are **not** disjoint CPU/wall-time attribution. Includes are normalized before grouping (`tc/utils/../../impl/httplib.h` belongs to other core/include).

| Origin | M1 inclusive ms | Top five inclusive ms |
| --- | --- | --- |
| libstdc++ | 2261.1 | 11964.5 |
| tc headers | 7094.4 | 33456.7 |
| nlohmann | 216.9 | 842.2 |
| sokol | 20.5 | 82.1 |
| other core/include | 19.4 | 2468.4 |
| system | 43.7 | 489.5 |

| Header | M1 ms | Top five ms |
| --- | --- | --- |
| TrussC.h | 3327.8 | 14108.3 |
| tc/utils/tcMCP.h | 341.2 | 1477.6 |
| /usr/include/c++/13/chrono | 296.2 | 1517.3 |
| tc/utils/tcJson.h | 250.0 | 973.1 |
| nlohmann/json.hpp | 216.9 | 842.2 |
| tc/math/tcFFT.h | 206.8 | 862.3 |
| tc/utils/tcLog.h | 185.8 | 790.3 |
| /usr/include/c++/13/cstdlib | 173.1 | 745.6 |
| tc/utils/tcUtils.h | 158.4 | 714.2 |
| tcBaseApp.h | 143.7 | 560.0 |
| tc/graphics/tcFont.h | 133.0 | 536.2 |
| /usr/include/c++/13/bits/chrono_io.h | 129.2 | 696.1 |
| tc/events/tcEvent.h | 128.3 | 605.0 |
| tcNode.h | 128.0 | 496.3 |
| tc/sound/tcSound.h | 112.2 | 585.6 |
| tc/utils/tcJsonReflect.h | 87.5 | 362.6 |
| tc/events/tcCoreEvents.h | 86.9 | 373.7 |
| /usr/include/c++/13/format | 81.6 | 461.6 |

Additional top-five hotspots: `tc/sound/tcAudioDeviceInternal.h` 1645.1 ms, `miniaudio.h` 1644.2 ms, and `impl/httplib.h` 742.1 ms. The umbrella M1 does not pull in those implementation headers.

## Template instantiations

Compiler display names are aggregation keys; repeated events can share a display name without representing the same specialization. Counts omit events below the 50 microsecond threshold. Nested template durations overlap. Full top lists by both duration and count are in [summary.json](summary.json); the CLI prints both rankings.

| M1 instantiation (abbreviated) | ms | Events |
| --- | --- | --- |
| InstantiateFunction: nlohmann::basic_json<>::parse<const char *> | 120.1 | 1 |
| InstantiateFunction: nlohmann::detail::parser<nlohmann::basic_json<>, nlohmann::detail::iterator_input_adapter<const char *>>::parse | 115.6 | 1 |
| InstantiateFunction: nlohmann::detail::parser<nlohmann::basic_json<>, nlohmann::detail::iterator_input_adapter<const char *>>::sax_parse_internal<nlohmann::detail::json_sax_do | 94.1 | 1 |
| InstantiateFunction: nlohmann::basic_json<>::basic_json | 91.0 | 5 |
| InstantiateFunction: nlohmann::basic_json<>::json_value::json_value | 87.7 | 6 |
| InstantiateClass: std::unique_ptr<std::basic_string<char>, (lambda at core/include/nlohmann/json.hpp:20400:24)> | 69.7 | 16 |
| InstantiateFunction: trussc::Event<trussc::LogEventArgs>::listen | 60.7 | 2 |
| InstantiateFunction: trussc::internal::ResourceLoadSlot<trussc::VideoPlayer::AsyncState>::begin<(lambda at core/include/tc/video/tcVideoPlayer.h:100:43)> | 56.7 | 1 |

| Top-five instantiation (abbreviated) | ms | Events |
| --- | --- | --- |
| InstantiateFunction: nlohmann::basic_json<>::operator<=><int> | 786.5 | 2 |
| InstantiateFunction: nlohmann::basic_json<>::operator<=> | 716.9 | 2 |
| InstantiateFunction: std::__detail::_Synth3way::operator()<nlohmann::basic_json<>, nlohmann::basic_json<>> | 627.5 | 2 |
| InstantiateFunction: std::__detail::_Synth3way::_S_noexcept<nlohmann::basic_json<>, nlohmann::basic_json<>> | 608.6 | 2 |
| InstantiateFunction: nlohmann::basic_json<>::parse<const char *> | 408.4 | 4 |
| InstantiateFunction: nlohmann::detail::parser<nlohmann::basic_json<>, nlohmann::detail::iterator_input_adapter<const char *>>::parse | 389.5 | 4 |
| InstantiateFunction: nlohmann::basic_json<>::basic_json | 383.0 | 20 |
| InstantiateFunction: trussc::Event<trussc::LogEventArgs>::listen | 378.9 | 10 |

The most frequent displayed M1 template is the nlohmann string-deleter `std::__uniq_ptr_impl<...>::_M_ptr` (32 events, 11.9 ms); its matching `std::get` and `std::__get_helper` also appear 32 times. Across the top five these three displayed names each occur 160 times (see JSON for durations).

## Code emitted by every empty TU

| Compiler | Full compile runs (s) | Median (s) | Object bytes | Sized symbols | Sum of symbol sizes (bytes) |
| --- | --- | --- | --- | --- | --- |
| clang | 8.003, 8.124, 7.847 | 8.003 | 2441000 | 579 | 42497 |
| gcc | 10.733, 11.012, 11.968 | 11.012 | 15497888 | 790 | 184081 |

`nm -S -C --defined-only --size-sort` inventories code, data, guards, RTTI and vtables. These counts cover sized symbols printed by nm; aliases may share storage. Summed symbol sizes are not section sizes, object sizes, linked size, or guaranteed savings. Debug information accounts for much of the object size. GCC and clang make different emission/inlining decisions; the older 1145-symbol contextual measurement is not this run. Zero means the group emitted no sized symbol here.

| Group | GCC count | GCC bytes | clang count | clang bytes |
| --- | --- | --- | --- | --- |
| EventTree / listeners | 65 | 44544 | 12 | 6003 |
| Node code | 62 | 21937 | 1 | 36 |
| other tc symbols | 34 | 19121 | 19 | 5984 |
| nlohmann JSON | 40 | 15199 | 0 | 0 |
| logging / error reporting | 8 | 11812 | 7 | 4610 |
| other standard library | 33 | 9749 | 16 | 3588 |
| graphics context | 7 | 8972 | 0 | 0 |
| App event adapters / lifecycle | 38 | 8579 | 0 | 0 |
| JsonWriteReflector | 18 | 8267 | 0 | 0 |
| shared_ptr control blocks | 97 | 7123 | 11 | 561 |
| shader / vertex writer code | 21 | 6752 | 12 | 4690 |
| global initialization functions | 1 | 4617 | 151 | 8692 |
| std::function handlers | 24 | 4370 | 7 | 758 |
| other tc reflection | 5 | 3924 | 0 | 0 |
| main-thread dispatch | 5 | 3419 | 4 | 2744 |
| colors storage | 149 | 2384 | 149 | 2384 |
| tc polymorphic metadata | 23 | 1896 | 7 | 270 |
| colors guards | 149 | 1192 | 149 | 1192 |
| inline static storage / writers | 4 | 168 | 1 | 64 |
| other / compiler symbols | 4 | 32 | 32 | 913 |
| other inline static guards | 3 | 24 | 1 | 8 |

### Header origins of the emitted code

These are source locations and inclusion/emission triggers, not measured per-line compiler time. Line numbers refer to the recorded commit.

| Group | tc source location and trigger |
| --- | --- |
| EventTree / listeners, shared_ptr blocks | `tc/events/tcEventTree.h:24` creates tree nodes with make_shared; `tc/events/tcEvent.h:322` / `:327` instantiate listeners and entries; `:388` / `:425` instantiate snapshot delivery/copies. `tc/utils/tcLog.h:167` subscribes a LogEventArgs sink; `tcBaseApp.h:502` subscribes audio adapters. These are bodies visible through the umbrella. |
| Node code, reflection, App adapters | `tcNode.h:467` expands TC_REFLECT_ROOT, `tc/utils/tcReflect.h:475` defines the virtual reflection hook; `tcBaseApp.h:63` declares the App derived class, and `:343` / `:502` attach audio adapters. GCC emits bodies/vtables that clang largely eliminates from M1. |
| JsonWriteReflector, JSON | `tc/utils/tcJsonReflect.h:54` / `:68` define the virtual visitor bodies; `:295` defines reflectToJson; `tc/gpu/tcHasTexture.h` supplies the HasTexture visitor. TrussC.h includes this reflection layer and tcJson.h/nlohmann. |
| Shader / vertex writers, graphics context | `tc/graphics/tcVertexWriter.h:128` / `:129` define the inline polymorphic sglWriter and shaderWriter instances, making vtables and reachable bodies necessary; `tc/gpu/tcShader.h:436` contains submitVertices. RenderContext's inline warning/scissor bodies are also visible. |
| Logging / error reporting, main-thread dispatch, std::function | `tc/utils/tcLog.h:76` and `:472` define LogEventArgs and LogStream destruction; `tc/utils/tcMainThread.h:216` / `:261` define queued callbacks; `tc/events/tcEvent.h:428` wraps snapshot delivery in another queued closure. Their closures instantiate std::function handlers. |
| Colors / initialization | `tcColor.h:604` / `:606` define 149 inline const Color objects with dynamic initialization. Both compilers emit 149 eight-byte guards and 149 sixteen-byte objects. clang emits many separate initialization functions; GCC combines initialization into one. |
| Other inline statics | `tc/graphics/tcVertexWriter.h:128-129` creates the two writer guards; `tc/utils/tcTypeName.h:57-61` creates the type-name cache, mutex and cache guard. GCC emits three non-color guards; clang emits only the shaderWriter guard here. |

[Symbols and representative names](symbols-summary.json) retain counts, byte totals, top three names per group, exact reference flags and each compile's command/time. Full nm listings and the six retained traces are local-only in ignored `raw/` (under 200 MiB). The scratch archive and objects are deleted after analysis.

## Interpretation

The strongest code-emission candidates for a separate experiment are the Event/Node/App inline bodies, reflection visitors, and polymorphic inline writer instances; colors provide a small, directly visible initialization target. Their measured symbol bytes do not establish a compile-time speedup. Moving a few non-template bodies out of headers can be tested separately without redesigning the event system. No product changes were made here.

For parsing, MCP, JSON, logging/Event and the standard chrono/format chain are worth inspecting. tcFFT's apparent cost includes its first inclusion of tcLog; per-header costs depend on umbrella order. See the [dependency map results](../depmap/RESULTS.md) before treating an include as removable.

Reproduce the analyses after the commands in REPORT.md:

```sh
python3 experiments/build-speed/profile/aggregate_trace.py experiments/build-speed/profile/raw/m1-clang.json
python3 experiments/build-speed/profile/aggregate_trace.py experiments/build-speed/profile/raw/tc{MCP,WindowRuntime,Global,StandardTools,Audio_impl}.cpp.json
```
