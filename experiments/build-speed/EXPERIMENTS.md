# Build-speed refactor experiments a–d and f

Base: `9db2e0ec7b8b5e3e78f594ef1b13f988524de8d8`. Linux x86_64,
Intel i5-13500 (14 cores / 20 threads), GCC 13.3.0 and clang 18.1.3,
libstdc++ 13. Final report generated 2026-12-03T01:52:18+09:00.

**All experiments are measure-only here under the requested validity rule.**
a/b/c/f build and link, match baseline class sizes, and pass the headless reload
probe, but the full behavioral gate cannot pass in this sandbox: every tree,
including untouched base, has the same 20 network-related failures. d intentionally
breaks public JSON/MCP APIs. The orchestrator's full presend gate remains required.

M1 contains only `#include <TrussC.h>`, `-O2 -g -DNDEBUG -std=gnu++20`, no PCH,
tracing or compiler launcher. Final results use **three alternating base/experiment
pairs per compiler, pinned to CPU 0**. The first unpinned series had large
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
absolute times between rows. Sampled 1/5/15-minute load ranges: **1.21–10.28 / 1.91–9.27 / 1.98–9.09**.
Raw load strings and exact argv are retained in [followup/](followup/).

| Experiment | M1 GCC 13 (base → experiment, delta) | M1 clang 18 | M3 GCC 13 configure + clean core, -j8 | Downsides |
| --- | --- | --- | --- | --- |
| a | full: 13.234s → 13.078s (-1.2%)<br>syntax: 6.066s → 6.338s (+4.5%)<br>object: 15,499,184B → 15,230,616B (-1.7%)<br>symbols: 1124 → 693 (-38.3%) | full: 13.255s → 12.382s (-6.6%)<br>syntax: 8.045s → 7.857s (-2.3%)<br>object: 2,441,408B → 2,220,320B (-9.1%)<br>symbols: 761 → 166 (-78.2%) | 81.51s → 84.43s (+3.6%) | Gate blocked; names/types/layout retained; new constant-expression use; optimized-away storage can affect debugging. |
| b | full: 14.968s → 8.842s (-40.9%)<br>syntax: 7.825s → 6.132s (-21.6%)<br>object: 15,499,184B → 9,161,128B (-40.9%)<br>symbols: 1124 → 584 (-48.0%) | full: 12.876s → 9.873s (-23.3%)<br>syntax: 7.806s → 7.893s (+1.1%)<br>object: 2,441,408B → 1,348,424B (-44.8%)<br>symbols: 761 → 754 (-0.9%) | 82.78s → 68.19s (-17.6%) | Gate blocked; new core/host symbol requirements; JSON scalar benchmark slowdown; framework edits require host restart. |
| c | full: 14.213s → 12.866s (-9.5%)<br>syntax: 6.814s → 5.794s (-15.0%)<br>object: 15,499,184B → 15,499,088B (-0.0%)<br>symbols: 1124 → 1124 (+0.0%) | full: 8.277s → 8.052s (-2.7%)<br>syntax: 5.089s → 5.182s (+1.8%)<br>object: 2,441,408B → 2,441,064B (-0.0%)<br>symbols: 761 → 761 (+0.0%) | 84.09s → 86.04s (+2.3%) | Gate blocked; include hygiene only, no body/ABI/ownership change; umbrella still needs chrono. |
| d | full: 12.859s → 10.055s (-21.8%)<br>syntax: 5.847s → 4.554s (-22.1%)<br>object: 15,499,184B → 13,097,832B (-15.5%)<br>symbols: 1124 → 1022 (-9.1%) | full: 8.204s → 6.423s (-21.7%)<br>syntax: 5.206s → 3.999s (-23.2%)<br>object: 2,441,408B → 2,043,864B (-16.3%)<br>symbols: 761 → 761 (+0.0%) | N/A: API-breaking M1-only trial | Public JSON/MCP API removed; M1 only; never apply to product. |
| f | full: 12.279s → 7.565s (-38.4%)<br>syntax: 5.717s → 4.799s (-16.1%)<br>object: 15,499,184B → 8,959,848B (-42.2%)<br>symbols: 1124 → 151 (-86.6%) | full: 7.133s → 5.529s (-22.5%)<br>syntax: 4.524s → 4.483s (-0.9%)<br>object: 2,441,408B → 1,129,632B (-53.7%)<br>symbols: 761 → 159 (-79.1%) | 88.80s → 69.52s (-21.7%) | Gate blocked; combined b linkage/reload ownership and JSON-call cost; no hot draw/notify bodies moved. |

## M1 sample ranges

Pinning does not remove shared CPU/memory contention. These are the retained three-run min–max ranges; median differences within these wide ranges are not reliable causal wins. c is an important control: its emitted object/symbol output is essentially unchanged, so apparent wall-time gains alone do not establish a header-removal benefit.

- a, g++-13: base: full 12.883–13.269s, syntax 5.912–6.459s → a: full 12.581–13.496s, syntax 6.301–6.904s
- a, clang++-18: base: full 9.639–19.559s, syntax 6.591–10.336s → a: full 10.380–12.570s, syntax 6.929–7.920s
- b, g++-13: base: full 12.935–15.255s, syntax 6.174–9.802s → b: full 8.270–9.337s, syntax 5.924–8.803s
- b, clang++-18: base: full 10.931–12.986s, syntax 7.758–8.229s → b: full 7.926–10.359s, syntax 6.097–8.143s
- c, g++-13: base: full 12.555–16.755s, syntax 5.864–7.083s → c: full 12.518–15.037s, syntax 5.778–9.039s
- c, clang++-18: base: full 8.270–8.582s, syntax 5.080–5.217s → c: full 8.040–8.538s, syntax 5.099–5.516s
- d, g++-13: base: full 12.094–12.865s, syntax 5.759–6.286s → d: full 10.048–10.971s, syntax 4.457–4.699s
- d, clang++-18: base: full 8.130–8.206s, syntax 5.042–5.256s → d: full 6.259–6.570s, syntax 3.896–4.091s
- f, g++-13: base: full 10.545–12.351s, syntax 4.922–6.100s → f: full 6.778–8.364s, syntax 4.789–5.681s
- f, clang++-18: base: full 7.118–7.141s, syntax 4.519–4.538s → f: full 5.508–5.531s, syntax 4.481–4.520s

## Clean-build samples

- a: base total seconds [80.749, 82.271], experiment [86.983, 81.870]. Configure medians 1.919 → 1.899 s; build medians 79.591 → 82.528 s.
- b: base total seconds [81.141, 84.409], experiment [69.336, 67.045]. Configure medians 1.459 → 2.238 s; build medians 81.316 → 65.953 s.
- c: base total seconds [81.466, 86.723], experiment [82.393, 89.694]. Configure medians 1.999 → 2.407 s; build medians 82.096 → 83.636 s.
- f: base total seconds [90.129, 87.480], experiment [72.503, 66.542]. Configure medians 1.536 → 2.241 s; build medians 87.268 → 67.282 s.

## Header parse-elision screen (measure only)

- `<chrono>`: text parse → PCH import, full 11.132 → 10.983 s; syntax 5.144 → 4.736 s, three pairs, GCC 13.
- `<ranges>`: text parse → PCH import, full 11.376 → 11.624 s; syntax 5.313 → 5.723 s, three pairs, GCC 13.
- `<random>`: text parse → PCH import, full 10.593 → 10.695 s; syntax 4.969 → 4.513 s, three pairs, GCC 13.
- `<filesystem>`: text parse → PCH import, full 10.529 → 10.639 s; syntax 4.879 → 4.453 s, three pairs, GCC 13.
- `<thread>`: text parse → PCH import, full 10.488 → 10.658 s; syntax 4.862 → 4.879 s, three pairs, GCC 13.
- `<format>`: text parse → PCH import, full 10.601 → 10.715 s; syntax 4.910 → 4.528 s, three pairs, GCC 13.
- `<regex>` is absent from M1 and private to httplib implementation; no removal timing is invented.

## Files and source changes

a changes one product header (149 objects, three constructor annotations) plus the obsolete CI allowlist entry. b changes six product files (22 cold functions and the matching umbrella forward declaration). c changes two files (one chrono include moved into implementation). d hacks five scratch headers. f changes nine unique product files plus the CI allowlist. No vendor changes. All patches apply independently to base and together in a→b→c order; the combined copy matches the working sources.

## a: colors

`tcColor.h`: 149 named `inline const Color` objects become `inline constexpr
Color`; default, RGBA, and grayscale constructors become constexpr. No initializer
or floating-point conversion changes. Names, `const Color` types, size, member
layout, and function signatures stay the same. New API capability: constant
expressions can use these constructors and colors. Constants no longer have
dynamic initialization guards; unused storage can disappear. Header change
requires rebuilding modules; do not mix definition versions. Drawing/color math
stays inline. The obsolete color wildcard is removed from the header-state
allowlist because constexpr variables are exempt and stale entries fail CI.
Debuggers can optimize unused constants away.

## b: out of line

22 cold functions move into existing `tc/app/tcGlobal.cpp`:

- Node constructor and destructor (2): allocation/lifecycle; borderline for
  applications creating Nodes every frame, so benchmark Node churn.
- App constructor/destructor, onSetupStart/onSetupDone/onCleanupStart (5):
  construction, initialization and cleanup only.
- internal::attachAppAudio and detachAppAudio (2): subscribe/unsubscribe/wait at
  lifecycle boundaries. Their two callback lambdas remain implicitly inline in
  the cold registration bodies; the audio callback still makes the same
  std::function-to-virtual-call chain. Event notification is unchanged.
- JsonWriteReflector visit(float/int/bool/string/Vec2/Vec3/Color/enum/HasTexture)
  (9), beginGroup/endGroup (2), cur/want (2): JSON serialization and inspector
  work. Direct scalar writes are also benchmarked to expose lost caller inlining.

Pull-in paths: TrussC.h -> tcBaseApp.h -> App virtual setup hook -> audio
registration -> Event<AudioOutBuffer>/Event<const AudioInBuffer> listen ->
EventTree listener records, shared_ptr control blocks and std::function
managers. TrussC.h -> tcNode.h -> Node lifecycle -> localMatrixChanged Event
and timers/mods. TrussC.h -> tcJsonReflect.h -> polymorphic writer vtable ->
JSON operations; tcHasTexture.h supplies the formerly inline image visit.

Kept inline: Event notify/snapshot traversal and generic EventTree code, Node
update/draw/transforms/input dispatch, math/Color/Vec/drawing functions, writer
vertex/draw methods. EventTree insert/erase are cold but generic definitions
must remain available for arbitrary user event entries unless specialization
or type erasure is designed. shared_ptr and std::function machinery is compiler
code; moving the cold caller is the safe way to relocate its instantiations.

Kept `internal::sglWriter` and `shaderWriter` inline: TrussC.h -> graphics writer
header (and Shader) creates them. Hot inline writer dispatch uses their storage;
changing it to exported data introduces Windows data-import ownership concerns,
or an accessor call in drawing. Kept typeName caches inline: TrussC.h ->
RenderContext/Node -> tcTypeName.h; they hold type_index/RTTI keys and have an
explicit per-module policy on Windows. A host cache must not newly retain a
module's type_info after guest unload. No cache centralization is claimed.

The matching detachAppAudio forward declaration in TrussC.h also becomes
non-inline; leaving it inline initially suppressed its standalone symbol and
was caught by example linking, then corrected and retried.

No public signature, member layout, or vtable slot change. Binary ownership does
change: on the Itanium ABI, Node/App destructors and the writer's first virtual
visit anchor their vtables in core; MSVC vtable emission differs. New function
references require a matching core/host.
JSON reflector users that were header-only now need the core library; putting
these bodies in tcGlobal.cpp can pull a large core archive member into a tiny
utility. Rebuild host and guests together. Debugging gains one implementation
and stable breakpoints, with visible cold call boundaries and less duplicate
header code/debug information. Framework implementation changes now require
rebuilding/restarting the host; guest-only reload cannot update host code.

LTO can inline eligible direct calls again in an ordinary static app if both
caller and core are compiled/linked with LTO. It cannot recover inlining across
the host/dlopen guest boundary; no LTO speedup is asserted without a measurement.

## c: heavy standard headers

The final safe cleanup moves `<chrono>` from `tcProcess.h` to
`tcProcess.cpp`, which uses clocks for process timing and termination waits.
No function body moves. Public APIs, ABI, debugging and hot-reload ownership
are unchanged. Process's transitive dependencies still bring chrono into the
umbrella, so a speedup is not expected from this cleanup alone.

A trial also removed `<thread>` and the `getHttpThread()` declaration from
`tcMCP.h`. A clean build exposed tcGlobal.cpp's use, and a wider source scan
found intentional mcpHttpGuard test callers too. That trial was rejected rather
than adding a new private header for an unmeasurable umbrella benefit. The
final patch keeps this declaration and its direct thread dependency intact.
Final b/c/f measurements use the corrected/simplified sources.

Filesystem exposes path types, random implements hot inline math helpers,
ranges supplies public StorageBuffer constraints, chrono supplies clocks/timer
state, and thread supplies public worker members/internal accessor types.
Format arrives transitively through libstdc++ chrono_io.h; removing it would
require changing the standard header/public chrono dependency. Regex lives in
the private httplib implementation and is absent from M1. Do not claim inclusive
trace times as savings from deleting redundant include lines.

The measure-only header screen forces one standard header first, then alternates
text parsing with importing exactly its PCH declarations. Creation is excluded.
This is sensitivity to avoiding textual parsing, not literal API removal or a
strict upper bound: include order, PCH deserialization/debug emission, compiler
caches, and shared load affect it. Both arms retain all public declarations.
This screen substitutes for the requested per-header removal hack; it does not
fulfill a literal with/without-header comparison. The final c patch itself has
the required direct base/experiment M1 and M3 measurements. Its unchanged symbol
counts and lack of a clean-core gain do not support a build-speed claim.

## d: without json.hpp, measure only

An isolated archive copy removes tcJson.h, tcJsonReflect.h, JSON-dependent MCP
and standard-tool surfaces, and the HasTexture JSON visitor. Non-JSON runtime
bridge declarations and capture helpers remain so M1 parses. No vendor edits.
This measures removal of JSON *and dependent public surfaces*, not the isolated
216.9 ms json.hpp Source trace or a drop-in forward-declaration optimization.
The patch starts with a measure-only/public-API-break warning and never enters
product or f. Core/apps/tests are not expected to build against this hacked API.
No M3 successful core speedup or runtime/hot-reload compatibility is claimed.

## Hot reload source contract

core/cmake/trussc_app.cmake:332-404: guest intentionally does not link TrussC;
Linux leaves symbols unresolved, resolving them at load time from the host.
Lines 432-570 force-load/export the core archive on Linux/macOS and generate
Windows exports/import library. Moving functions to core follows that route.
Windows/macOS are source-inspected only; no SDK/runtime result is implied.

tcHotReloadHost.h:505-518 blocks guest rebuilding when the archive is newer
than the executable, asking for host rebuild and restart. That rule remains.
The headless probe uses production host link flags and the production example
.so, RTLD_NOW, real construction tickets/adoption, JSON writes, destruction,
dlclose, and RTLD_NOLOAD to check actual unload, repeated three times. It does
not cover frame rendering, live input/audio, or a graphical app's whole reload
lifecycle. No display or Xvfb is used.

## Runtime microbenchmarks

The same source is compiled at `-O2 -g -DNDEBUG` against each production core. Seven alternating base/experiment pairs, CPU affinity [0]. Node churn constructs/destroys 500,000 empty shared Nodes; JSON repeatedly overwrites one float key 5,000,000 times. The checksum/final JSON output is asserted equal. Timers exclude process startup, so this does not measure color initialization or whole-document/file throughput.

- a, node: median 0.0212466 → 0.0213209 s (+0.35%); 42.493 → 42.642 ns/operation. Seven-run ranges 0.021182–0.022558 → 0.020605–0.021325 s.
- a, json: median 0.0706463 → 0.0682130 s (-3.44%); 14.129 → 13.643 ns/operation. Seven-run ranges 0.069476–0.072950 → 0.067471–0.068452 s.
- b, node: median 0.0212087 → 0.0209536 s (-1.20%); 42.417 → 41.907 ns/operation. Seven-run ranges 0.020397–0.021558 → 0.020149–0.021143 s.
- b, json: median 0.0707797 → 0.0748402 s (+5.74%); 14.156 → 14.968 ns/operation. Seven-run ranges 0.070408–0.071531 → 0.074414–0.075830 s.
- c, node: median 0.0211648 → 0.0213212 s (+0.74%); 42.330 → 42.642 ns/operation. Seven-run ranges 0.020210–0.021540 → 0.020852–0.021403 s.
- c, json: median 0.0712281 → 0.0709036 s (-0.46%); 14.246 → 14.181 ns/operation. Seven-run ranges 0.070561–0.074287 → 0.070012–0.074714 s.
- f, node: median 0.0212636 → 0.0209705 s (-1.38%); 42.527 → 41.941 ns/operation. Seven-run ranges 0.020455–0.021464 → 0.020162–0.021060 s.
- f, json: median 0.0711581 → 0.0768942 s (+8.06%); 14.232 → 15.379 ns/operation. Seven-run ranges 0.070137–0.074036 → 0.076436–0.078170 s.

Node churn shows no measured penalty; small control changes illustrate noise/code placement. Direct scalar JSON writes do lose caller-side inlining/constant propagation: the measured b/f slowdowns are about one nanosecond per visit in this synthetic tight loop, not measured file-I/O regressions. Both caller and core need LTO for eligible direct calls to be inlined again; recovery is plausible for static apps but not measured or guaranteed here. LTO cannot recover inlining across the separately loaded host/guest boundary. No math, Color, Vec, draw or event-notify body moved.

## Validity and hot reload results

All five examples (empty template, graphics/colorExample, events/eventsExample, input_output/jsonXmlExample, tests/HotReloadFallback) and allCoreTests build through the scratch CLI for every product experiment. b's first three example links caught the remaining inline forward declaration; all three were corrected-source retries, now successful, with the initial logs retained. The four matching own-binary tests (eventClearAllocation, eventDisconnectAllocation, logAllocationFailure, recorderLogReentry) pass on every tree.

- base: 148 pass, 34 declared/daily skips, 20 failures; no new failing tests versus base. Latest build failures: 0.
- a: 148 pass, 34 declared/daily skips, 20 failures; no new failing tests versus base. Latest build failures: 0.
- b: 148 pass, 34 declared/daily skips, 20 failures; no new failing tests versus base. Latest build failures: 0.
- c: 148 pass, 34 declared/daily skips, 20 failures; no new failing tests versus base. Latest build failures: 0.
- f: 148 pass, 34 declared/daily skips, 20 failures; no new failing tests versus base. Latest build failures: 0.

The 198 aggregate entries plus four own-binary entries total 202. Optional display flags were not invoked; default headless entries ran, including CPU portions of display-capable tests. Daily-only and explicit no-device/no-GPU skips remain skips. Socket creation reports EPERM, loopback HTTP binds fail and getifaddrs fails. externalMainDelivery exits with SIGSEGV after a failed socket creation on base and every variant. These are not claimed fixed or passing. Full names/statuses, latest versus historical build results and skip reasons are in [validation-summary.json](followup/validation-summary.json) and per-tree JSON/logs.

All native size/alignment outputs match: Color 16/4, Node 592/8, App 1296/8, JsonWriteReflector 112/8. Every tree passes three actual RTLD_NOW/load/create/JSON/destroy/dlclose/RTLD_NOLOAD cycles using the production guest and host link flags, plus a forced guest rebuild. This verifies Linux symbol resolution/unload, not graphical frame/audio/input behavior. Windows/macOS export routes are source-inspected, not runtime-tested. Header-state checks pass for base/a/b/c/f (182 findings on base/b/c; 33 on a/f).

## Code-emission evidence

- GCC b, EventTree / listeners: 65 / 44,544 bytes → 7 / 4,930 bytes (sized symbols).
- GCC b, Node code: 62 / 21,937 bytes → 0 / 0 bytes (sized symbols).
- GCC b, JsonWriteReflector: 18 / 8,267 bytes → 0 / 0 bytes (sized symbols).
- GCC b, shared_ptr control blocks: 97 / 7,123 bytes → 15 / 1,050 bytes (sized symbols).
- GCC b, std::function handlers: 24 / 4,370 bytes → 6 / 1,218 bytes (sized symbols).

These sums are not object/linked sizes. a/f remove all 149 color guards on both compilers; clang already avoided much of GCC's emitted code, so symbol counts alone do not explain debug-object changes.

## Recommendation and limitations

b is the strongest measured candidate: final clean-core saving 17.6%, with Node churn neutral and a small direct-JSON-call cost. Keep the cold lifecycle changes for review; evaluate JSON-heavy workloads before adopting all visitor moves. a guarantees constant initialization and smaller M1 objects, but its clean-core timing does not show a win. c is optional include hygiene, not an advertised build-speed optimization. d is an API-breaking sensitivity result, not a product change. f's direct clean-core saving is 21.7%; it is measured directly, not obtained by adding a/b/c deltas.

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

## Cleanup

All run-created scratch builds, source copies and bytecode were removed; .verification is back to its preexisting 56.80 MiB. Patches, scripts, small JSON evidence and local logs remain. See [cleanup.json](followup/cleanup.json) and [final-verification.json](followup/final-verification.json).
