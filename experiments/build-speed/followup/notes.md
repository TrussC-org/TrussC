# Interpretation notes for the final report

These notes are source-inspection evidence; measured medians and validation
results are generated separately, then reconciled in EXPERIMENTS.md.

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
Final c/f measurements are rerun after this simplification.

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
