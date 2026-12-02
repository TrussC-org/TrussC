# tc header dependency map and standalone checks

At commit `9db2e0ec7b8b5e3e78f594ef1b13f988524de8d8`, 107 of 167 headers
under `core/include/tc/` compile alone on Linux with the core's clang 18 flags.
An explicitly defined public-candidate subset passes 82 of 128. Missing type
prerequisites and umbrella-provided drawing/context declarations explain most
failures; a clean static include graph does not imply independent headers.

## Measurement scope

Linux x86_64, Intel Core i5-13500, clang 18.1.3 with libstdc++ 13,
RelWithDebInfo (`-O2 -g -DNDEBUG -std=gnu++20`, SOKOL_GLCORE), no forced
umbrella include and no PCH. Checks use the exact common flags from the scratch
core build's `tcGlobal.cpp`, replacing compilation with `-fsyntax-only
-ferror-limit=1`. Each TU contains only its one include. Four jobs, all inside
`tcbuild.sh`; there are no elapsed-time pass/fail thresholds. See
[profile environment](../profile/environment.json) for CPU and uptime/load
samples (0.67/0.41/0.39 initially; 3.55/2.01/1.05 during the checks).
Another worker may be building concurrently.

The static graph includes all 167 tc-subtree `.h` files (including ten generated
shader headers), TrussC.h, and seven root `tc*.h` bridge headers. It has **175
nodes and 374 directed edges**, including 92 direct tc/bridge includes from
TrussC.h. Root bridges are necessary to capture paths through tcNode.h,
tcBaseApp.h and tcMath.h. Literal include directives are parsed after stripping
comments, resolved relative to the including file or core/include. Edges union
all `#if` branches; macro includes are not modeled. This is a Linux working-tree
scan with generated shader headers present, not a platform-aware preprocessor
or a promise about the installed public surface.

The public-candidate subset is tc-subtree headers excluding directories
`internal`, `detail`, `shaders`, and filenames ending `Internal.h`. This is a
reproducible path convention, not an authoritative export manifest; some
remaining names (tcFrameTiming.h, tcWindowContext.h) explicitly describe
themselves as internal. All headers were checked so no genuine public header
is silently omitted by that convention. A Linux pass does not exercise inactive
Windows, Apple, Android, or Web branches.

| Set | Headers | Pass | Fail |
| --- | --- | --- | --- |
| All tc subtree | 167 | 107 | 60 |
| Public candidates | 128 | 82 | 46 |
| Internal/detail/generated remainder | 39 | 25 | 14 |
| Root tc bridges | 7 | 5 | 2 |
| TrussC.h | 1 | 1 | 0 |
| All graph nodes | 175 | 113 | 62 |

## First-error blocker groups

Each failure is counted once using its first error; missing later prerequisites can be hidden. For example, tcTransientUpload first fails on size_t and also expects sokol declarations. A first-error category is a triage hint rather than proof that a single include fixes the header. Complete diagnostics and pass/fail records are in [measurements.json](measurements.json).

| First blocker | All failures | Public-candidate failures | Examples |
| --- | --- | --- | --- |
| other tc declaration / include order | 13 | 12 | `tc/3d/tc3DGraphics.h`, `tc/3d/tcIblUpload.h`, `tc/3d/tcPrimitives.h` |
| tc math / color / geometry declaration | 17 | 15 | `tc/3d/tcEasyCam.h`, `tc/3d/tcLight.h`, `tc/3d/tcMaterial.h` |
| sokol setup / declarations | 18 | 8 | `tc/3d/tcEnvironment.h`, `tc/3d/tcIesProfile.h`, `tc/3d/tcMeshPbrPipeline.h` |
| missing standard-library includes | 6 | 5 | `tc/app/tcFrameTiming.h`, `tc/app/tcHeadlessApp.h`, `tc/app/tcWindowContext.h` |
| umbrella globals / graphics context | 4 | 4 | `tc/app/tcMouseGlobal.h`, `tc/graphics/tcFont.h`, `tc/graphics/tcGlyphBatch.h` |
| incomplete resource / base type | 2 | 2 | `tc/graphics/tcImage.h`, `tc/video/tcVideoRecorder.h` |
| platform / implementation prerequisites | 2 | 0 | `tc/sound/internal/tcAudioToolboxDecode.h`, `tc/sound/internal/tcFFmpegAudio.h` |

The 18 sokol failures include ten generated shader files which intentionally
require sokol_gfx.h first; they are not ten public API regressions. The two
implementation-prerequisite failures are Apple AudioFileID in
`tc/sound/internal/tcAudioToolboxDecode.h` and miniaudio's ma_data_source_base
in `tc/sound/internal/tcFFmpegAudio.h`. No SDKs or dependencies were downloaded.

## Static adjacency and common dependencies

The full [DOT graph](measurements.dot) and JSON adjacency lists record all
edges, including the inactive platform branches. A few illustrative nodes:

| Header | Explicit tc prerequisites / observation |
| --- | --- |
| tc/graphics/tcPath.h | No tc includes, despite Vec2/Vec3, Rect and drawing/context use. |
| tc/gpu/tcTexture.h | Only tcAnnotations.h; first missing type is LoadResult. |
| tc/gpu/tcHasTexture.h | No tc includes; first missing type is Texture. |
| tc/graphics/tcRenderContext.h | tcCurveTessellation.h and tcTypeName.h; first missing type is Direction. |
| tc/events/tcEvent.h | Includes event dispatch/listener/tree/external delivery, atomic shared pointers, main-thread and teardown prerequisites; passes. |
| tcNode.h | 18 explicit tc prerequisites, but failure originates in its transitive tcPath.h dependency. |

| Header | Direct incoming tc edges |
| --- | --- |
| tc/utils/tcAnnotations.h | 34 |
| tc/utils/tcLog.h | 18 |
| tcMath.h | 16 |
| tc/events/tcEvent.h | 13 |
| tc/utils/tcOnceGate.h | 11 |
| tc/sound/tcSound.h | 9 |
| tc/utils/tcFileIO.h | 9 |
| tc/utils/tcMainThread.h | 8 |
| tc/events/tcEventListener.h | 8 |
| tc/events/tcEventArgs.h | 7 |

## Heaviest tc headers in the M1 trace

Inclusive Source times below belong to one `#include <TrussC.h>` parse (third M1 clang run, 50 microsecond trace granularity). Unique external includes are the set of standard/vendor/system Source events nested under that header in this trace, including transitive children. Lists are retained per header in measurements.json. These sets overlap, include only first parses, and omit already-included dependencies: a zero does **not** mean a header has no external dependency. Costs depend on umbrella order and are not independent standalone costs.

| tc header | Inclusive ms | Unique external includes | Examples / ownership |
| --- | --- | --- | --- |
| tc/utils/tcMCP.h | 341.189 | 2 | <future>, bits/atomic_futex.h |
| tc/utils/tcJson.h | 250.028 | 18 | nlohmann/json.hpp, <ranges>, <valarray>, <any> |
| tc/math/tcFFT.h | 206.844 | 32 | <complex>; tcLog brings filesystem/thread/queue/map |
| tc/utils/tcLog.h | 185.766 | 31 | <filesystem>, <thread>, <condition_variable>, <map>, <queue> |
| tc/utils/tcUtils.h | 158.398 | 1 | <bitset> |
| tcBaseApp.h | 143.664 | 0 | Already parsed prerequisites / see JSON |
| tc/graphics/tcFont.h | 132.969 | 1 | stb_truetype.h |
| tc/events/tcEvent.h | 128.275 | 24 | <thread>, <deque>, <condition_variable>, <map> |
| tcNode.h | 127.979 | 0 | Already parsed prerequisites / see JSON |
| tc/sound/tcSound.h | 112.200 | 0 | Already parsed prerequisites / see JSON |
| tc/utils/tcJsonReflect.h | 87.490 | 3 | STL set headers |
| tc/events/tcCoreEvents.h | 86.890 | 1 | Already parsed prerequisites / see JSON |
| tc/network/tcTcpClient.h | 74.823 | 14 | socket headers, <netdb.h>, <poll.h> |
| tcMath.h | 68.731 | 13 | <random>, <algorithm>, <numeric> |
| tc/app/tcWindow.h | 64.082 | 0 | Already parsed prerequisites / see JSON |
| tc/graphics/tcMesh.h | 62.202 | 0 | Already parsed prerequisites / see JSON |
| tc/gpu/tcFbo.h | 60.488 | 0 | Already parsed prerequisites / see JSON |
| tc/network/tcTcpServer.h | 59.296 | 1 | Already parsed prerequisites / see JSON |

TrussC.h itself is 3327.826 ms inclusive with 337 distinct observed external
Source paths. Standard-library headers can appear attributed to the first
feature that happens to include them: tcFFT includes tcLog, so its 206.844 ms
is not just FFT math. The heavy MCP header has only two *new* external Source
paths because most of its standard prerequisites have already been parsed.
The static `direct_external_includes` map gives the order-independent literal
include names alongside this measured, order-dependent view.

## Changes with the largest potential reach

These are candidates for a later source-change experiment, not implemented
fixes or measured improvements. Counts describe first-error fan-out, not
confirmed recoveries; subsequent errors must be checked after each change.

1. Make the small math/geometry foundation explicit, then separate drawing
   bodies from Path's value/container API. Eleven checks first fail in
   tcPath.h (nine public candidates plus tcNode.h/tcBaseApp.h). Some lack Vec2,
   others Rect, and Font/GlyphBatch reach getDefaultContext. Merely adding
   tcMath.h cannot settle that chain; Path-to-Mesh and render-context use need
   ordered declarations or out-of-line bodies. This is the largest common
   first blocker and deserves one bounded experiment before broader refactoring.
2. Establish the GPU resource prerequisite order explicitly: sokol types,
   LoadResult, Texture, then HasTexture and drawing resources. tcTexture is the
   first failing header for two checks; tcHasTexture for three. Eight public
   candidates first fail on sokol declarations, and Image/Fbo/VideoRecorder can
   reveal more missing resource types after those are supplied. Generated
   shader headers should retain their explicit sokol-first contract.
3. Add direct standard includes to tcFrameTiming.h (chrono), tcWindowContext.h
   (standard types it uses), and tcTransientUpload.h (cstddef plus its existing
   sokol prerequisite). These are first blockers in six checks total, five
   public candidates. The latter two have additional framework prerequisites,
   so only the straightforward first include gaps are established here.
4. Complete the small drawing-type edges: Light/Material/Noise/Shape need math
   or color types, EasyCam needs Rect, and RenderContext needs Direction.
   Seventeen checks first fail on math/color/geometry declarations (15 public
   candidates), including the Path chain already counted above. Avoid counting
   these sets as additive potential wins.

Headers explicitly documented as umbrella fragments may reasonably stay that
way. Do not make every generated/internal fragment independent just to raise
the pass count, and do not introduce broad umbrella includes as a shortcut:
the static map shows the dependencies that a smaller foundation must expose.

## Reproduce

First configure/build the scratch clang core as recorded in REPORT.md, then:

```sh
/home/toru/TrussC-dev/trussc-ai-tools/tcbuild.sh python3 experiments/build-speed/depmap/depmap.py --check .verification/build-speed-profile/core-make/compile_commands.json --scratch .verification/build-speed-profile/headers --jobs 4 --trace experiments/build-speed/profile/raw/m1-clang.json --output experiments/build-speed/depmap/measurements.json
```

The script is stdlib-only. A graph-only run needs neither compiler nor build
cache: `python3 experiments/build-speed/depmap/depmap.py --output graph.json`.
The analysis scripts and all 175 compile outcomes were checked on Linux; no
product source, public API, vendor source, or runtime behavior was changed.
