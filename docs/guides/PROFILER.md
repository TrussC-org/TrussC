# Sampling profiler

## Find where main-thread time goes

Use the sampling profiler to find where main-thread time goes when the app slows down or stutters. It records sampled function stacks, Node and class activity, and dispatch phases. GPU execution time is not measured. The default RelWithDebInfo build includes profiling; Release and MinSizeRel builds leave it out.

## Start profiling

Use the Hub's **PROFILER** tab, the MCP tool `tc_get_profile`, or the `TRUSSC_PROFILE_CAPTURE_*` environment variables to start sampling. Use RelWithDebInfo (the default for `trusscli build`) or Debug. See [Platform and build caveats](#platform-and-build-caveats) for supported targets and runtime limitations.

### Hub

Use RelWithDebInfo or Debug (see [Start profiling](#start-profiling)). Run the app from TrussC Hub, open **PROFILER** on the Monitor screen and press **START**. Use the app for a few seconds, then press **PAUSE** to stop sampling while the app keeps running. Start with **Callstack**; see [Hub profiler views](TrussC_Hub.md#4-profiler--where-the-time-goes) for Callstack, Nodes and Classes.

### MCP

Use RelWithDebInfo or Debug (see [Start profiling](#start-profiling)). Run `trusscli run --mcp` during development to enable Control permission, which `tc_get_profile` requires even for reads. A shipped app must grant Control in `tcApp::setup()`; see [MCP permissions](AI_AUTOMATION.md#enabling-mcp-mode).
Send this tool call through your MCP client:

```json
{"name":"tc_get_profile","arguments":{"action":"start"}}
```

The default sampling rate is 1000 Hz. Use `action:"stop"` to stop and retain the captured window, or `action:"reset"` to clear counts without changing the running state.

### One-shot capture

Use RelWithDebInfo or Debug (see [Start profiling](#start-profiling)). Set a capture duration when launching the app to save a profile without adding app code:

```sh
TRUSSC_PROFILE_CAPTURE_DURATION=15 TRUSSC_PROFILE_CAPTURE_DELAY=0 TRUSSC_PROFILE_CAPTURE_PATH=./profiles ./myApp
```

Set `TRUSSC_PROFILE_CAPTURE_DURATION` to positive finite seconds, with no upper limit. `TRUSSC_PROFILE_CAPTURE_DELAY` defaults to 0. The environment and current working directory are read at app startup, before App construction and `setup()`. DELAY counts from app startup and never pauses the app. With DELAY 0, sampling starts at 1000 Hz before setup and includes setup work. Start and stop are checked on the main thread once per main-loop turn (each OS event-loop wake, or each pass of the headless loop), not at frame starts. With DELAY > 0, sampling starts at the first turn after DELAY; if setup is still running when DELAY elapses, it starts at the first turn after setup returns. DURATION counts from the actual profiling start, and stop and save happen at the first turn after DURATION, so a very slow app (for example 1 FPS) can save a capture with `frames` 0. A visible window keeps getting turns from its display refresh even in EVENT_DRIVEN mode with nothing to draw, so an idle app still stops on time; a hidden or minimized window may get no turns until its next event, which delays the stop. With DELAY 0, if setup overruns the duration, the whole capture is retained until setup returns and the next turn. No capture worker or periodic saving is used.

### One-shot output and shutdown

For an environment-triggered capture (see [One-shot capture](#one-shot-capture)), `TRUSSC_PROFILE_CAPTURE_PATH` selects the output. A value ending in `.json` is the exact file, overwritten if it exists. Any other value is a folder, created if missing, containing `profile-<datetime>.json`; an existing file is never replaced: the first free name with `-2`, `-3`, etc. is used, checked again at save time. Relative paths resolve against the working directory at startup. When unset, the folder is `getUserDataPath()`. PATH alone does not trigger capture. Files are written to a temporary file in the same folder and atomically renamed over the target (Windows uses `MoveFileExW`), so readers see a complete file.

The shared `tc_get_profile` serializer is used with `topN:1000`, plus a top-level `complete` flag. A finished capture has `"complete": true` and the app keeps running. Normal shutdown (window close, `exitApp()` or `std::exit`) saves the partial capture with `"complete": false` and logs that it was cut short. A crash or kill loses the capture. A notice at capture start gives duration and output path; a second notice at completion gives the path and top five non-wait functions by self count, with `shortName`, self % (of non-wait samples) and total % (of all samples), followed by one compact line of the top three app functions by own %.

### One-shot limits and interruptions

For environment-triggered captures (see [One-shot capture](#one-shot-capture)), memory grows by about 2.9 MB per minute per sampled thread at 1000 Hz; the capture pins its start so an overlong setup cannot evict early samples.

Invalid values, DELAY without DURATION, an existing profiling session at capture start, and unsupported/Release builds warn and skip capture. If app code or MCP restarts profiling while the capture runs, the capture is dropped with a warning and the new session is left alone; if it only stops profiling, what was captured is saved with `"complete": false`. Unsupported/Release warnings appear on every launch with a duration/delay request; when neither is set there is no per-frame capture work.

## Terminal report

Launch a native development build, then request a report from a second terminal in the same project:

```sh
trusscli run --mcp --relwithdebinfo
# In another terminal:
trusscli profile --seconds 5
trusscli profile --json > profile.json
```

`profile` samples once, prints, and exits. The default is five seconds (1–30),
Callstack / My code, with the thread table. The report uses the Hub's row classification,
CPU percentages, idle accounting and milliseconds per frame. Piped output is plain text;
`NO_COLOR=1` also disables styling. Progress and errors go to stderr.
`--json` writes the raw `tc_get_profile` result payload, without terminal formatting or
symbol rewriting, for AI tools and scripts. A selected `--thread` returns that thread's payload.

Use `-p <project>` to attach from another directory. CLI `run --mcp` writes temporary
`build-<native preset>/run-mcp.json` with the local port, token, PID and OS process start
identity; it removes the file on exit. On POSIX the file is created with mode 0600.
Stale records, including a reused PID, are rejected; launch the app again:

```sh
trusscli run --mcp --relwithdebinfo
```

For an independently launched local dev build without a token, pass its port:

```sh
trusscli profile --port 8080 --seconds 3
```

Token-protected apps launched by `run --mcp` use the project's attachment file instead.
The CLI connects to localhost on the same machine, including over SSH; no port forwarding is needed.

Select `--view callstack|nodes|classes`, `--all` for library frames, `--phase
all|update|draw|event|present` for Nodes/Classes, `--depth N`, or `--thread <id|name>`
(an exact ID or unambiguous label prefix). `--all-threads` removes the five-row limit
for active non-main thread groups; quiet groups remain summarized.

```sh
trusscli profile --view nodes --phase draw
trusscli profile --all --thread Audio
```

The command leaves an existing sampler running; when it starts sampling itself, it
stops on completion, errors, SIGINT or SIGTERM while the app remains reachable.
Concurrent clients share sampler state. Release and unsupported builds report the app's
error; use a supported native RelWithDebInfo or Debug build:

```sh
trusscli run --mcp --debug
```

Older apps without call trees show a note; use `--json` to inspect their function list.
Exit codes are 0 for a report, 1 for invalid options/thread selection, 2 for attachment
or profiler errors, and 128 + signal number for interruption.

## Read a profile

Read a trailing ten-second main-thread snapshot with `tc_get_profile` after starting sampling. The tool requires Control permission; omit `thread` to select main. Repeated reads cover overlapping windows.

```json
{"name":"tc_get_profile","arguments":{"action":"read","seconds":10,"topN":20}}
```

Compare function `self` counts to find sampled work in the function itself and `own` counts to find work attributed to the calling app function. Check `dropped`, `truncated` and `unattributed` before interpreting the result. Present can include vsync waits, and Idle covers OS-loop waits; exclude them when estimating active CPU work.

`tc_get_profile` marks OS wait functions, and functions that only run below one (such as an unnamed syscall trampoline), with `functions[].wait` and counts selected-thread samples containing any wait frame in `waitSamples`. Use `samples - waitSamples` as the denominator for shares excluding waits, guarding zero. `functions[].own` attributes each non-wait sample to its nearest calling app function (leaf toward root, skipping main/_start/CRT); it includes library, system, TrussC and addon work called by that function and is zero for non-app functions. App code must belong to the executable or a hot-reload guest and pass the shared code-source classifier. The function list retains the union of the top N by self and top N with positive own, in self order, so it can contain up to 2N rows.

`frames` counts app frame starts in the requested time span, the same for every selected thread; `seconds * 1000 / frames` gives milliseconds per frame when nonzero. Every window's frame counts, so an app with two windows at the same rate reports twice the frames; divide `frames` by the number of equally paced windows before computing the interval: `seconds * 1000 / (frames / windowCount)`. Functions include `shortName`, and edges include `callerShort`/`calleeShort`, with templates and nonempty parameter lists shortened for display.

## MCP request and result fields

Use `tc_get_profile` with Control permission to start, stop, reset or read the sampling profiler. Unsupported or failed starts return `status:"error"`, a message, and `supported`/`running`. The following fields describe the retained capture; see [Start profiling](#start-profiling) for launch methods and [Platform and build caveats](#platform-and-build-caveats) for target support.

`action`: read (default), start, stop, reset. `seconds`: trailing snapshot window, default 0 = retained window. Sampling intervals are randomized around 1/sampleHz so samples do not lock to the frame rate. Start-only `sampleHz`: positive, default 1000, max 1000; `windowSeconds`: positive, default 60, max 3600. `topN`: integer 1–1000, default 20 **per list**. Read/stop-only `lifecycle`: boolean, default false; see [Lifecycle stacks](#lifecycle-stacks). Returns Profile fields (`running`, `seconds`, `sampleHz`, `samples`, `dropped`, `truncated`, `unattributed`, `functions`, `edges`, `nodes`, `classes`, `threads`) plus `status`, `schemaVersion:1`, `supported`. Functions sort by self then total descending; nodes/classes by samples descending. Edges sort by samples descending, then caller name, then callee name; topN limits edges after sorting. Node IDs are decimal strings, function and edge addresses hex strings, `byPhase` follows ProfilePhase.

### Select a profiler thread

For `tc_get_profile` read/stop requests (Control permission; see [MCP request and result fields](#mcp-request-and-result-fields)), read/stop-only `thread` is a positive decimal string ID from `threads`; omission selects main. Numbers, names, malformed/unknown/stale IDs, and `thread` on start/reset are rejected before any stop side effect.

Every successful read/stop includes all `threads: [{id, name, entry, samples, main, cpuSeconds, alive}]`, main first then ID, unaffected by topN; IDs are decimal strings; sample counts and `cpuSeconds` use the request window.

### Thread CPU time and labels

In `tc_get_profile` thread results (see [Select a profiler thread](#select-a-profiler-thread)), CPU-time values are linearly interpolated between reads at the discovery interval; CPU before a thread's first read (about one discovery interval after the thread or profiling starts) is not counted. Reads occur about every 10 ms on macOS and about every 100 ms on Linux and Windows. Live threads extrapolate only the stale tail from the last two points, bounded to one CPU-second per second; Windows cpuSeconds converts thread cycle counts with a per-session TSC calibration; on CPUs without an invariant TSC the error is proportional to frequency drift. For a thread that exited, cpuSeconds can under-count by up to the last read interval (Linux and Windows reuse the existing per-tick prefilter reads). `alive` becomes false after observed exit/retirement; main stays true while the run exists. The Hub computes thread share as cpuSeconds / seconds and per-function time as cpuSeconds × (function samples / thread running samples); core does not compute per-function times.

Names are OS labels; `entry` is a label from the most-sampled outermost known non-runtime symbol across that thread’s whole retained window, independent of the `seconds` sub-window (empty if no known eligible symbol, lexical tie break; CRT startup, unresolved/stub and module-offset fallback rows are skipped), and std::thread trampolines are returned with the callable in their template arguments, for Hub labels such as `(unnamed) <root function>`. Malformed UTF-8 is replaced in JSON.

### Thread sampling and identity

For `tc_get_profile` thread selection (see [Select a profiler thread](#select-a-profiler-thread)), non-main nodes/classes/edges (and their byPhase data) are empty; all other counts/functions/tree describe the selected thread. macOS, Linux, and Windows x64 (MSVC/clang-cl) sample all process threads by default, including audio, and exclude the sampler. Main retains elapsed-time sampling, including waits; other threads contribute best-effort running samples only. If the Windows NT thread-discovery adapter is unavailable, Windows warns and falls back to main-only capture. Reset preserves thread IDs and clears counts; start replaces IDs, and exited and zero-sample rows remain selectable until then. Refresh the list after a new start before reusing an ID. An invalid thread selection on stop returns an error and leaves profiling running. Unknown fields and action-incompatible settings are rejected.

### Snapshot dispatch

`tc_get_profile` dispatches on the main thread, so a hung main thread cannot answer it. For read/stop, when the owning App has a live Window or an unowned request has exactly one open Window, the next afterFrame safe point copies an owning snapshot under the store lock; aggregation and JSON construction/serialization run on the waiting HTTP worker. If no deferred target can be resolved (including headless use or ambiguous unowned Windows), or the target is already known to be unable to present, the tool computes synchronously. Start/reset and validation errors remain synchronous. The public C++ `getProfile()` also remains synchronous. Snapshot counting, copying, and expiry still cost main-thread time; stop also waits for the sampler and scans retained Node IDs. The tool requires Control permission, including reads (see [Start profiling](#start-profiling)).

## Call trees and phase attribution

Read or stop `tc_get_profile` with `tree:true` to add a call tree to the sampling profiler response. Control permission is required. Function edges and Node/class phase counts describe sampled stack presence and dispatch work, rather than call counts or GPU time.

For a call tree, use `tree` (boolean, default false) and `treeMinSamples`
(integer, default 2, minimum 1). Both fields apply only to `read` and `stop`;
including either on `start` or `reset`, even `tree:false`, returns the existing
error shape. Unknown fields, wrong types, and values below the minimum are errors.

With `tree:true`, the response adds `callTree`, a root-first array of
`{name, module, address, samples, self, children}` nodes. It uses the same retained
samples, selected time window, function-start addresses, names, and modules as
`functions` and `edges`. Addresses are hex strings. Each sample walks from its
outermost frame to its leaf: `samples` counts paths through a node and `self`
counts paths ending there. Same-address siblings merge; recursion remains nested,
and the same function under different parents stays separate.

At every level, including roots, siblings below `treeMinSamples` fold into one
`"(other)"` node with address `"0x0"`, empty module, summed `samples` and `self`,
and no children. The summed `self` is the folded siblings' own leaf counts.
Siblings sort by samples descending, then name, then address. `topN` does not
limit the tree, and there is no extra depth limit.

When `tree` is false, no `callTree` field is emitted and the flat response stays
unchanged. `schemaVersion` remains 1. To fold nothing, set the threshold to 1.

### Edges and phase attribution

In `tc_get_profile` read/stop results (Control permission; see [MCP request and result fields](#mcp-request-and-result-fields)), `edges` contains `{caller, callerAddress, callee, calleeAddress, samples}` objects.
Caller and callee reuse the function rows' `(address, module, name)` keys. Adjacent captured
frames produce caller -> callee edges; each caller/callee key pair, including a recursive
self-edge, counts once per sample. Edges have no `byPhase` breakdown. These are
sample counts, not invocation counts.

### Lifecycle stacks

Main-thread `tc_get_profile` reads and stops with `lifecycle:true` include `lifecycleClasses` (Control permission; see [MCP request and result fields](#mcp-request-and-result-fields)). Each row has `classes: [string]` and six `byPhase` counts in STRUCTURE strip order: setup, update, draw, events, audio, threads. Rows group stacks with the same set of app-class matching keys, including qualified and bare class names. Template callables additionally carry `templates: [{owner, name}]` to preserve specialization matching. The groups cover the same window across all sampled threads and are unaffected by `topN`, `tree` or `treeMinSamples`. Audio means the engine's `audio` callback thread; other workers count as threads. An empty class set still contributes to phase denominators. An empty array means no lifecycle samples.

The app classifies each distinct frame name once per read and aggregates counts in the HTTP worker stage; the main stage copies counted stacks and symbol rows under the store lock. Main-thread stacks reuse the ordinary profile counting pass. No full lifecycle stacks are sent. Sparse module-offset frames that still need background symbolization are retained as `unresolved: [{name, module, address}]` within a group; the Hub merges their resolved class keys into that group without adding its samples twice. The Hub credits each matching app class once per sample; several methods or recursion do not add weight. File unions count a group once even if several classes match. Shares use all samples in that phase as the denominator, so nested classes can have overlapping shares. A class doing draw work without overriding `draw()` gets a filled Draw slot. The Hub prefers `lifecycleClasses`, falls back to `lifecycleStacks` from older apps, then scope-attributed class timing from apps predating stack evidence. Older Hubs use scope-attributed class timing with new apps; updating the Hub enables the new evidence (there is no app API for upgrading the Hub).

```json
{"name":"tc_get_profile","arguments":{"action":"read","seconds":10,"lifecycle":true}}
```

### Main-thread phases

Node and class `byPhase` results in `tc_get_profile` use these phases; see [Edges and phase attribution](#edges-and-phase-attribution) for stack counts.

| Phase | Main-thread work |
| --- | --- |
| Setup | App construction and setup, including Nodes added during a frame. |
| Prelude | Main-thread work queues, async load delivery, console and MCP processing. |
| Event | Window/runtime events, Node input dispatch, maintenance and afterFrame listeners. |
| Update | App and Node updates. |
| Draw | App and Node drawing, including onRender listeners. |
| Submit | Final rendering flush, pass end and sg_commit. |
| Present | Waiting for the display to give or take a buffer: swapchain acquire, swapchain pass begin, swap/Present, and screenshot readback. Wait placement depends on the backend and driver. |
| Idle | Waiting in the OS loop after afterFrame and screenshot draining. |
| Cleanup | App exit and Node cleanup. |

Node and class byPhase arrays follow the table order and their length comes from ProfilePhase::Count; Count is a non-serialized sentinel. An unphased scope inherits its outer phase, and the innermost Node owns the sample. A mid-frame addChild whose setup() runs inside the frame appears as Setup inside that frame. GPU execution time is not measured. Present may include vsync waits; Idle is where OS-loop waiting appears.

Profile::unattributed counts accepted samples with no active scope, including startup gaps or code outside framework entries. It should be small because OS-loop waits are tagged Idle. A large value warrants checking where main-thread work runs; these samples remain in `samples` and function/edge output.

## Platform and build caveats

Use a supported desktop build with profiling enabled. Sampling can interrupt waits and suspend threads, and hot-reload builds can change the cost of app code. These limitations apply to Hub, MCP and one-shot captures alike.

### Build configurations and supported targets

The profiler is included in every configuration except Release and MinSizeRel on every OS; there is no user override. `trusscli build` defaults to RelWithDebInfo; `trusscli build --release` has no profiler. For CMake, use RelWithDebInfo (or Debug); with a multi-config generator, select it at build time.
```sh
trusscli build
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --config RelWithDebInfo
```

`isProfilingSupported()` is true only for a build with the profiler and a macOS/Linux desktop arm64/x86-64 sampler or Windows x64 built with MSVC or clang-cl. It is false for Release/MinSizeRel, Web, iOS, Android, Windows ARM64/ARM64EC/MinGW, and unsupported architectures.

A supported build can still fail to start, for example if the Linux profiler signal is already taken.

In Release/MinSizeRel, start returns false with a warning to use RelWithDebInfo (or Debug), isProfiling is false, getProfile returns an empty Profile, and stop/reset do nothing. `tc_get_profile` returns its existing error shape with `supported:false` and the same build recommendation.

GCC/Clang builds outside Release/MinSizeRel preserve frame pointers; Apple macOS builds also link with `-no_deduplicate` so identical functions keep their own names, while Release/MinSizeRel keep deduplication.

### Linux interrupted waits

Use a supported Linux profiling build (see [Build configurations and supported targets](#build-configurations-and-supported-targets)). On Linux, profiling interrupts main unconditionally and other running threads with the reserved real-time signal
`SIGRTMIN + 4`, installed with `SA_RESTART`. `poll`, `select`, `epoll_wait`,
`nanosleep`/`clock_nanosleep`, and socket calls with a receive/send timeout can
still return early with `EINTR`. The running-state filter reduces but cannot eliminate interruptions, including in third-party code. Core waits retry interruptions; external code must do so too. For a finite wait, recompute the remaining absolute deadline after each interruption. Use a steady-clock deadline so repeated signals cannot restart the timeout:

```cpp
// tcApp.h (Linux)
#include "TrussC.h"
#include <poll.h>
#include <cerrno>
#include <chrono>

using namespace tc;

class tcApp : public App {
public:
    void update() override;
};
```

```cpp
// tcApp.cpp (Linux)
#include "tcApp.h"

void tcApp::update() {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
    while (true) {
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) break;
        const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(deadline - now);
        const int ready = ::poll(nullptr, 0, static_cast<int>(remaining.count()));
        if (ready >= 0) break;
        if (errno != EINTR) break;
    }
}
```

### Linux signals and symbols

For supported Linux profiling builds (see [Build configurations and supported targets](#build-configurations-and-supported-targets)), Linux start fails with a warning if the signal is initially occupied or blocked on main.
There is no API to select another signal. After the first session, keep it reserved
for the process lifetime: stop leaves an inert host-owned handler for late signals.
Concurrent handler changes are unsupported. A live blocked thread keeps its outstanding request across restart until delivery; it reports drops and is never unmasked. Linux discovers `/proc/self/task` at start and about every 100 ms, pins each task directory, and checks incarnation liveness before publishing non-main captures. Running-state checks scale with thread count; there is no cap.

Linux names static and local functions from the ELF symbol table, using the same
symbol for the demangled name and runtime function-start address. Stripped binaries
fall back to dynamic symbols or `module+offset`. Missing or rejected ELF files use
the same fallback. Linux GL swap waits are attributed as `Present`.

Linux PLT hits use the same `[stub]` prefix as macOS stubs: `[stub] <target>` for a recognized `.plt` or `.plt.sec` entry, or `[stub] <module>+0x<offset>` for a section fallback, including `.plt.got` and PLT headers. The row address is the entry start when named, otherwise the section start.

### Windows sampling and symbols

On supported Windows x64 profiling builds (see [Build configurations and supported targets](#build-configurations-and-supported-targets)), the sampler suspends the main thread, copies its live stack, resumes it, and
then unwinds the copy with the x64 unwind tables, so frame pointers are not needed. Names come
from local PDBs through DbgHelp (no symbol server, `_NT_SYMBOL_PATH` ignored). A module without a
matching PDB, such as a system DLL, is named from its export table when an export starts the
function; other functions show `module+0xOFFSET` rows keyed by function start.
Incremental-link thunks show as `[stub] <target>`, with a decorated C++ target undecorated and an
`extern "C"` target kept as is; only a thunk name that cannot be parsed shows `[stub] <module>+0x<offset>`. Hot-reload guests link with
`/PDBALTPATH:none`, so their frames currently use offsets. DbgHelp options are process-wide: while sampling runs, the profiler's
options (local symbols only) also apply to other DbgHelp users in the process. DbgHelp is
single-threaded, so using it from elsewhere in the process (minidump writers, other stack walkers)
while profiling is unsupported. D3D11 swap waits are attributed as `Present`. Windows ARM64 is unsupported.
If `ResumeThread` fails, further capture stops. Store locking and DbgHelp cleanup are skipped, but local cache destruction still frees heap memory and can block on an allocator lock held by the suspended main thread, leaving `stopProfiling()` waiting to join.

Restart after a resume-failure warning is allowed (macOS and Windows); if the app then hangs, a thread stayed suspended — restart the app.

### Hot reload costs and symbols

Profiling can continue across hot reloads. After each guest unload/load, the sampler
refreshes symbols and executable ranges; stored samples retain their resolved names.
Each function has one row keyed by `(address, module, name)`, shared by edges and call trees.
Across reload generations, unchanged functions merge; rows at the same address stay
separate only when the name or module differs.
Caution: a sample captured before unload and resolved afterward can still encounter
missing or replacement code, including RTTI. This rare race is not synchronized with the loader.

Caution: macOS/Linux hot-reload guests intentionally use `-O0` for faster iteration,
so user-code timings are unoptimized. MSVC guests keep configured optimization
(`/O2` in RelWithDebInfo). For real costs, disable hot reload (remove `TC_HOT_RELOAD`)
and profile a normal RelWithDebInfo build:

```sh
trusscli build --relwithdebinfo
```

### Windows worker sampling

Windows samples a non-main thread only when its CPU cycle time advanced since the previous check and is advancing at the check (running now). Read errors skip that thread for the tick. The NT snapshot refreshes thread enumeration/identity about every 100 ms and never supplies per-tick running state. On Windows, the sampled share of short-burst threads can be off by about ±10%; use `cpuSeconds` for a thread's CPU share. Suspending audio or a lock-owning worker can delay output; real-device audio validation remains required.

### Sampler failures

If the sampler stops on an error, a warning logs the reason and isProfiling() returns false; the MCP running field also becomes false. Exception warnings include what() when available and repeat for each occurrence. After a failed target resume, the warning is deferred to a main-thread isProfiling(), control, or profile-read call, before any store lock or join. Profiler control calls made by a diagnostic log listener are ignored to prevent reentrant joins.

### macOS scheduling and resume failures

Use a supported macOS profiling build (see [Build configurations and supported targets](#build-configurations-and-supported-targets)).

On macOS the sampler runs at the main thread’s QoS (user-interactive) because it suspends running threads; other platforms keep the default priority.

Caution: if thread_resume fails on macOS, further capture stops. Local cache destruction can still block on an allocator lock held by the suspended target, so stopProfiling can wait indefinitely. This existing exceptional failure is not recoverable here.

### macOS and Linux worker stacks

For macOS and Linux captures (see [Build configurations and supported targets](#build-configurations-and-supported-targets)):

Caution: macOS checks running state before suspension; Linux samples non-main threads only when their CPU clock advanced since the previous check and a retained task stat FD reports R. Time spent runnable but waiting for a CPU is not counted for non-main threads. The first observation and clock read errors fall through to the stat check. Both can race with a state change; these counts are not exact scheduled CPU time. Sleeping threads are skipped without a dropped record. Threads shorter than the discovery interval (~10 ms on macOS, ~100 ms on Linux and Windows) can be missed.

Caution: missing stack bounds (pthread bounds on macOS or a readable mapping containing SP on Linux) produce a leaf-only truncated sample; system code without frame pointers can also produce incomplete stacks. Capturing any thread, including audio or a lock owner, can delay real-time output; device audio validation is still required.
