# AI Automation & MCP Integration

## What is this?

TrussC applications natively support the **Model Context Protocol (MCP)**.
This allows AI agents (like Claude, Gemini, or IDE assistants) to directly connect to, inspect, and control your running application via standard JSON-RPC messages over HTTP.

By enabling MCP mode, your app becomes a "tool" for AI, enabling:

- **Autonomous Debugging:** AI can read logs, check app state, and fix bugs.
- **Automated Testing:** AI can simulate user input (mouse/keyboard) and verify results via screenshots.
- **Game Agents:** AI can play games against humans by reading the game state directly.

## Enabling MCP Mode

In v0.8, registration declares tools; code or a dev build opens access.
The grant is `mcp::ToolLevel::Public` (default), `ReadOnly`, or `Control`.
`Control` includes `ReadOnly`. Each `tools/list` and `tools/call` checks the
current grant; a hidden tool returns an error naming the required and current
levels. The grant can change at runtime. Listings preserve registration order,
with screenshot, node-tree, Window, input and node-edit tools first.

For development:

```bash
trusscli run --mcp
# Use a known port if your client needs one:
TRUSSC_MCP_PORT=8080 trusscli run --mcp
```

`trusscli build --mcp` / `run --mcp` set the CMake option `TRUSSC_MCP_DEV=ON`.
A build without `--mcp` explicitly sets it OFF. Dev builds grant `Control`,
start the server automatically, show `[MCP]` in every Window title, and log a
startup warning. Code cannot lower the dev build's grant. Use ordinary builds
for distributed apps and production installations.

A production app grants inspection in `setup()` (use `Control` for input and
scene changes):

```cpp
void tcApp::setup() {
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
}
```

This opens the HTTP listener on `127.0.0.1`, using `TRUSSC_MCP_PORT` or an
OS-assigned port. `getToolLevel()` reports the grant; `isDebuggerEnabled()`
means the grant is at least `Control`. The grant belongs to the host across
hot reloads. Registering a tool or resource alone never starts the listener.
To serve only your own Public tools, call `mcp::startHttpServer()` explicitly.
Web builds have no HTTP listener.

## Give AI agents instructions for your app

MCP instructions explain your app to AI agents when they initialize a connection.
Add app-specific meaning, such as the name of a status graph, on the main thread
before or after server start. Connected clients receive additions on their next
initialize; register in `setup()` to provide the guidance when they connect:

```cpp
void tcApp::setup() {
    mcp::addInstructions("Exhibition app. The visitor count is the 'visitors' graph in tc_get_status.");
}
```

Sections appear in call order, joined with a blank line; empty strings are ignored.
When standard inspection/control tools are exposed, TrussC's default section
comes first and explains inspection, units and API lookup; Control also explains input
and live node edits. Public and health-only
access include app sections alone. With no sections, `instructions` is omitted.
Registration copies the text, does not open HTTP, and removes App-owned sections
when that App ends, like tool registrations. The initialize response identifies
the app through `serverInfo.name` and `serverInfo.version`.

## Environment and supervisors

Environment variables configure, close, or open the loopback health endpoint;
all other access needs code or a dev build.

| Variable | v0.8 behavior |
|----------|---------------|
| `TRUSSC_MCP=1` | No longer opens inspection/control tools. In a default Public app, opens loopback health only |
| `TRUSSC_MCP_PORT` | Chooses the port (0 = OS-assigned); at Public also requests loopback health only |
| `TRUSSC_MCP=0` | Prevents the listener from starting, including in dev builds |
| `TRUSSC_MCP_HOST`, `TRUSSC_MCP_TOKEN` | Honored only by dev builds; ordinary apps choose these in code |

With neither `TRUSSC_MCP=1` nor `TRUSSC_MCP_PORT`, an ordinary Public app
listens on nothing. The environment-opened health endpoint exposes only
`tc_get_health`, including `toolLevel: "Public"` and the build kind; it exposes
no custom tools, resources, screenshots, status, or alerts. Startup logs one
Notice explaining that the supervisor gets logs, restart and hang detection,
and how to grant ReadOnly for screenshots and status. `TRUSSC_LOG_FILE` works
independently of MCP. Supervisors can collect logs and restart an app even
when there is no listener; a health reply additionally enables hang detection.
Use `tc_get_health.toolLevel` (`Public`, `ReadOnly`, `Control`) and `tools/list`
to show the access available for each run.

A loopback supervisor such as anchorbolt keeps passing `TRUSSC_MCP_PORT`.
Health monitoring needs zero code changes; screenshots and app-published status
need the one-line grant above, or `Control` for input. HOST/TOKEN are not
involved in that loopback setup.

The bound endpoint is logged as a Notice and reaches `TRUSSC_LOG_FILE` and
`onLog`. Use a configured port when the client cannot read Notice-level logs.

### Compatibility until v1.0.0

`registerInspectionTools()` is deprecated in favor of `setToolLevel(ReadOnly)`;
`registerControlTools()` and `registerDebuggerTools()` are deprecated in favor
of `setToolLevel(Control)`. `enableDebugger()` remains a deprecated no-op;
replace it with the appropriate grant. All four aliases are scheduled for
removal at v1.0.0. Until then the three `register*Tools()` aliases keep the
v0.7 rule: they set the level but do not open the server (`TRUSSC_MCP=1`,
`startHttpServer()` or a dev build does), while `setToolLevel()` opens it.
The environment change is breaking in v0.8.0.

### Related: `TRUSSC_LOG_FILE`

Independent of MCP mode, setting `TRUSSC_LOG_FILE=/path/to/app.log` makes a
native app call `setLogFile()` before the window and graphics start
(`runApp()`, before `sapp_run()`), so every log line — including setup-time
output — is appended to that file with zero app code. (Web builds don't read
`TRUSSC_LOG_FILE`.) A relative value resolves against the data folder
(`getDataPath()` with the root in effect when `runApp()` starts — normally
the default; it is read before `setup()`, so a `setDataPathRoot()` in `setup()`
does not apply, while one in `main()` before `runApp()` does), and a
missing parent folder is created. If the file still cannot be opened, the app
runs on and logs a warning. sokol's own errors, warnings and panics go through the
logger too, and lines logged from worker threads land whole. A window or GPU
setup failure reaches the file where sokol reports it as text: on Linux (no X
display; GLX setup, framebuffer config, GL context or window creation; EGL
setup in GLES3 builds), Windows (D3D11 device, window and swapchain),
macOS (Metal device and window), and iOS (Metal swapchain textures). On the web,
WebGPU instance, adapter and device request failures reach the logger (the
browser console and `onLog`), not a file. On Android sokol's app messages
(lifecycle, the app thread's startup) reach the logger too, but an EGL setup
failure is not logged. This is how a supervisor process (e.g. `anchorbolt start`)
captures logs from an unmodified app.

On Windows and Linux, `runApp()` returns **1** if framework startup was not
reached; otherwise it returns the App's exit code, normally **0** or the value
passed to `exitApp(code)`. On macOS, normal quit ends the process through AppKit
after cleanup with that exit code; `runApp()` does not return. It returns only
on startup failure. `TC_RUN_APP` follows the same platform rules. A supervisor
can combine the process status with `TRUSSC_LOG_FILE` to assess how the run ended.
Fatal panics still abort the process. On Linux, no available X display causes
an abort (a nonzero process status). Android and Web have OS/browser-owned loops;
their immediate return value does not report eventual shutdown.

The audio engine reports through the logger too, so the file also receives
the plays it had to drop (`Sound::play()` returned false: the `maxPolyphony` cap reached, a
stream's `maxPolyphony`, an unreadable stream file, no output device).
Repeats are summed into at most one line per drop reason every 2 seconds,
nothing is logged from the audio thread itself, and what is still held back
is logged on exit. `tc_get_audio_state` (below) reports the same counts.

## Transport

TrussC uses **HTTP transport** for MCP. All JSON-RPC messages are sent as HTTP POST requests to the `/mcp` endpoint.

| Method | Path | Description |
|--------|------|-------------|
| POST | `/mcp` | JSON-RPC request → response; notifications receive 202 with no body. The body must be sent as `Content-Type: application/json` |
| GET / DELETE | `/mcp` | 405 after the normal Host/Origin checks |
| GET | `/` | Server info (for port discovery) |

## Standard MCP Tools

Tool names are namespaced by origin, so the framework never collides with
your own tools:

- **`tc_`** is reserved for core. `mcp::tool()` rejects these names with an
  error log and does not register them.
- Everything else is yours, including **`tcx_`**. Addons conventionally use
  `tcx_<addon>_*`, but the prefix is free for app and third-party tools too.

### Inspection Tools (ReadOnly, except Public health and Control profiler)

Window targets use the positive `id` field from `tc_list_windows`. Omit a target only when exactly one Window is open. Zero, invalid IDs and ambiguous omissions return an error with the available IDs. This rule also applies to input, node-tree and recording-start tools.

| Tool | Arguments | Description |
|------|-----------|-------------|
| `tc_get_screenshot` | `format`, `width`, `quality`, `window` (all optional) | Screenshot as an MCP image content block (rendered inline by MCP clients) plus a text metadata block. Defaults to full-resolution lossless PNG; pass `width` for a downscaled monitoring thumbnail (aspect preserved, never upscales, clamped 16-4096) and `format: "jpg"` (+ `quality`, default 75) for small payloads. `window` is a positive ID from `tc_list_windows`; omit it only when exactly one Window is open. Zero is invalid. Cheap to poll. Metadata includes `dpiScale`. Each Window is captured inside its own frame, so it must be visible: see [Hidden windows](#hidden-windows) |
| `tc_get_stencil` | `fbo`, `width`? | Owned Fbo stencil as a grayscale PNG MCP image plus metadata. `fbo` is a debug name or index from `tc_list_fbos`, with the same lookup as `tc_analyze_image`. Optional positive `width` downsizes with nearest-neighbor sampling, preserving aspect ratio and never upscaling. Metadata: `{width,height,sourceWidth,sourceHeight,format:"R8",encoding:"png",origin:"top-left",interpretation:"exact"\|"preview",frame,target:{fbo:index}}`. Full resolution preserves stencil bytes; resized output is a preview. Readback runs after the frame on the render thread; encoding runs on the HTTP worker with the existing capture timeout. Window/main targets, MSAA Fbos and unsupported backend readback (including synchronous WebGPU) return errors. PNG only. |
| `tc_save_screenshot` | `path`, `window`? | Writes an image file to disk (format follows the filename) and returns the path and status, without image content. Optional positive `window` ID from `tc_list_windows`; omission requires exactly one open Window. The target Window must be visible, as for `tc_get_screenshot` |
| `tc_list_windows` | (none) | List open windows: `{windows: [{id, title, x, y, width, height, fullscreen, dpiScale, occluded}]}`. Width/height are logical window units (points) in all modes, including pixel-perfect mode. Position `x`/`y` are `null` when unavailable (Web, iOS, Android, headless, or a binding without a position query). Every `id` is a positive native Window ID; there is no default Window or zero alias. `occluded` is `true` while the OS reports that window hidden (`Window::isOccluded()`). Use the id as the `window` arg above |
| `tc_get_audio_state` | `devices` (optional, default `true`) | Audio engine diagnostics, read-only (never starts the engine): `running`; `output` `{device, default, backend, sampleRate, channels, requestedBufferSize, periodFrames, deviceSampleRate, deviceChannels, maxPolyphony}` (`requestedBufferSize` = `AudioSettings::bufferSize` as asked, 0 = backend default; `periodFrames` = the period the device granted); `input` `{running, device, sampleRate}` (the `getMicInput()` microphone); `playingSounds` (position and duration in seconds) `[{slot, path (resolved, the same string as `getPath()` and the logs, UTF-8), streaming, position, duration, volume, pan, speed, loop, paused, level}]` (`level` = the playback's output peak in the last callback); `master` `{peak, rms, clippedSamples}` (linear, measured before the clamp); `dropped` `{total, polyphonyLimit, streamLimit, decoderError, notRunning}` (plays refused since startup; `polyphonyLimit` = the `maxPolyphony` cap reached (0 unless a cap is set)); `thread` `{cpuUsage, cpuUsagePeak}` (fraction of audio-thread time: mix time / audio time over ~0.5 s of audio, 1.0 = a callback took as long as the audio it produced; `cpuUsagePeak` = the worst single callback, > 1 = a dropout); `devices` `{playback, capture}` lists. Meters and levels read 0 while the engine is not running. Pass `devices: false` to skip the enumeration when polling (it can be slow on some backends). Same numbers as `AudioEngine::getStats()` / `getPlayingSounds()` |
| `tc_get_audio_spectrum` | `n`?, `window`?, `channels`?, `fmin`?, `fmax`?, `peaks`? | Full output FFT: `n` is a power of two from 64 up to the two-second ring length (default 1024); `window` is `hann` (default) or `blackmanharris`; `channels` is `mix` (default, all-channel average) or `each`; `peaks` defaults to 3. Returns `{sampleRate, n, binHz, framesWritten, channels: [{peak, rms, peaks: [{hz, dbfs}], spectrum}]}`. Peak/RMS are linear; spectrum is amplitude dBFS rounded to one decimal, with `null` for zero amplitude (−∞). All n/2+1 bins are returned unless inclusive `fmin`/`fmax` bounds select a range. Bin frequencies start at `ceil(fmin / binHz) * binHz`. Peaks use coherent-gain normalization and frequency interpolation. |
| `tc_save_audio_capture` | `path`, `seconds`? | Save the last `seconds` (default 1.0), ending at the call, as float32 WAV. Returns `{path, sampleRate, channels, frames, framesWritten}`. Relative paths resolve through `getDataPath()`; missing directories are created; paths without a `.wav` extension get `.wav` appended with a log warning. Duration is capped by the two-second ring and available history. Use `AudioRecorder` for longer recordings. |
| `tc_get_health` | `window` (optional), `threads` (optional) | Positive Window IDs apply here too; omission requires a sole open Window. Health reads counters even while that Window is hidden. A headless App may omit the target for virtual counters; an explicit ID is rejected because it has no Window. Lightweight liveness snapshot: `{buildKind, toolLevel, fps, frameCount, uptimeSec, width, height, version, pid, rssBytes, privateBytes?, mainQueuePending, memoryBytes, cpuSeconds?}`. Reads counters only (no GPU state), so it is cheap enough for a supervisor to poll. `pid` lets a supervisor confirm the reply comes from *its* child (port collisions); `privateBytes` is the number to graph for leaks; `rssBytes` also counts memory-mapped files and shared libraries. Private memory uses Windows Private Bytes (Task Manager "Commit size"), Linux/Android RssAnon, macOS/iOS footprint (Activity Monitor "Memory"). On macOS and iOS it also includes GPU memory the app owns, so it can be larger than `rssBytes`. `privateBytes` is omitted when `getMemoryUsage()` returns 0 (Web, read failure, or a zero measurement); `mainQueuePending` is how many `runOnMainThread` / `Deliver::Main` calls this frame's drain started with (each frame runs only those, so frames keep starting; a number that keeps growing means workers queue faster than the app runs them); `memoryBytes` is sokol-tracked allocations only; `cpuSeconds` is the process's user + system CPU time so far (omitted on Web or read failure): the change between two polls divided by the seconds between them is the CPU share, 1.0 per busy core; `threads: true` adds `threadCpuSeconds`, `[{id, cpuSeconds}]` for each live thread (OS thread ids), to see whether one thread holds a whole core |
| `tc_get_status` | (none) | App-published ops status (see [Publishing custom ops status](#publishing-custom-ops-status)): `{values: [{name, value, mode}], images: [names]}`. `mode` is `"status"` (show as-is) or `"graph"` (plot over time). Empty when the app publishes nothing |
| `tc_get_status_image` | `name`, `width`, `quality` (last two optional) | Fetch an app-published image registered via `mcp::statusImage()`, downscaled + JPEG-encoded exactly like `tc_get_screenshot` |
| `tc_get_alerts` | - | Consumes pending alerts (each alert is returned once); meant for a monitoring supervisor |
| `tc_get_node_tree` | `window`, `id`, `depth`, `includeClasses` (all optional) | Dump the node tree (or a subtree) as JSON: per node `{type, name, id, members, derived, mods, children}`. Members are the `TC_REFLECT`ed values — rotation as Euler radians, derived rotationDeg as degrees, colors as `[r,g,b,a]` floats 0-1, Vec3 as `[x,y,z]`, enums as their label string. `mods` lists each attached Mod as `{type, members}`. `depth` defaults to 2 child levels; `0` returns only the root and `-1` removes the depth limit (~270 bytes/node — on large scenes, explore with `depth` + drill into subtrees by `id`; cut-off nodes carry a `childCount`). `includeClasses` is a boolean (default false); true adds `classes: [{type, instances, bases, inheritanceAvailable}]` for the entire selected subtree, independent of display depth. |
| `tc_get_profile` | `action`, `seconds`, `thread`, `sampleHz`, `windowSeconds`, `topN`, `tree`, `lifecycle`, `treeMinSamples` (all optional) | **Control required**, including reads. `action`: read (default), start, stop, reset. `seconds`: trailing snapshot window, default 0 = retained window. Sampling intervals are randomized around 1/sampleHz so samples do not lock to the frame rate. Start-only `sampleHz`: positive, default 1000, max 1000; `windowSeconds`: positive, default 60, max 3600. `topN`: integer 1–1000, default 20 **per list**. Returns Profile fields (`running`, `seconds`, `sampleHz`, `samples`, `dropped`, `truncated`, `unattributed`, `functions`, `edges`, `nodes`, `classes`, `threads`) plus `status`, `schemaVersion:1`, `supported`. Functions sort by self then total descending; nodes/classes by samples descending. Edges sort by samples descending, then caller name, then callee name; topN limits edges after sorting. Node IDs are decimal strings, function and edge addresses hex strings, `byPhase` follows ProfilePhase. Sampling requires macOS or Linux desktop arm64/x86-64, or Windows x64 (MSVC or clang-cl builds); unsupported/failed starts return `status:"error"`, message, supported/running. Read/stop-only `lifecycle`: boolean, default false; includes `lifecycleStacks` when available and costs one extra pass over all threads’ samples. Read/stop-only `tree`: boolean, default false; `treeMinSamples`: integer ≥ 1, default 2. With `tree:true`, adds `callTree`; topN does not limit it. Read/stop-only `thread`: positive decimal string ID from `threads`; omission selects main. Numbers, names, malformed/unknown/stale IDs, and thread on start/reset are rejected before any stop side effect. Every successful read/stop includes all `threads: [{id, name, entry, samples, main, cpuSeconds, alive}]`, main first then ID, unaffected by topN; IDs are decimal strings; sample counts and `cpuSeconds` use the request window. Values are linearly interpolated between reads at the discovery interval; CPU before a thread's first read (about one discovery interval after the thread or profiling starts) is not counted. Reads occur about every 10 ms on macOS and about every 100 ms on Linux and Windows. Live threads extrapolate only the stale tail from the last two points, bounded to one CPU-second per second; Windows cpuSeconds converts thread cycle counts with a per-session TSC calibration; on CPUs without an invariant TSC the error is proportional to frequency drift. For a thread that exited, cpuSeconds can under-count by up to the last read interval (Linux and Windows reuse the existing per-tick prefilter reads). `alive` becomes false after observed exit/retirement; main stays true while the run exists. The Hub computes thread share as cpuSeconds / seconds and per-function time as cpuSeconds × (function samples / thread running samples); core does not compute per-function times. Names are OS labels; `entry` is a label from the most-sampled outermost known non-runtime symbol across that thread’s whole retained window, independent of the `seconds` sub-window (empty if no known eligible symbol, lexical tie break; CRT startup, unresolved/stub and module-offset fallback rows are skipped), and std::thread trampolines are returned with the callable in their template arguments, for Hub labels such as `(unnamed) <root function>`. Malformed UTF-8 is replaced in JSON. Non-main nodes/classes/edges (and their byPhase data) are empty; all other counts/functions/tree describe the selected thread. macOS, Linux, and Windows x64 (MSVC/clang-cl) sample all process threads by default, including audio, and exclude the sampler. Main retains elapsed-time sampling, including waits; other threads contribute best-effort running samples only. If the Windows NT thread-discovery adapter is unavailable, Windows warns and falls back to main-only capture. Reset preserves thread IDs and clears counts; start replaces IDs, and exited rows remain selectable until then. Unknown fields and action-incompatible settings are rejected. |
| `tc_get_logs` | `level`, `module`, `contains`, `context`, `last`, `since` (all optional) | Recent app logs, newest last. Minimum `level`: `error`, `warning`, `notice` (default), `verbose`; exact `module`; case-insensitive `contains` substring on module + message, without regex. `last` selects the newest matching lines (default 50, max 500); `context` adds lines before/after each match ignoring filters (default 0, max 20), merged without duplicates. `since` restricts all returned entries to `seq > since` |
| `tc_get_selected_node` | `window` (optional) | The currently selected node (same shape, no children), or `null` |

`tc_get_profile` marks OS wait functions, and functions that only run below one (such as an unnamed syscall trampoline), with `functions[].wait` and counts selected-thread samples containing any wait frame in `waitSamples`. Use `samples - waitSamples` as the denominator for shares excluding waits, guarding zero. `functions[].own` attributes each non-wait sample to its nearest calling app function (leaf toward root, skipping main/_start/CRT); it includes library, system, TrussC and addon work called by that function and is zero for non-app functions. App code must belong to the executable or a hot-reload guest and pass the shared code-source classifier. The function list retains the union of the top N by self and top N with positive own, in self order, so it can contain up to 2N rows.

GCC/Clang builds outside Release/MinSizeRel preserve frame pointers; Apple macOS builds also link with `-no_deduplicate` so identical functions keep their own names, while Release/MinSizeRel keep deduplication.

For a one-shot capture without app code, set `TRUSSC_PROFILE_CAPTURE_DURATION` to positive finite seconds, with no upper limit. `TRUSSC_PROFILE_CAPTURE_DELAY` defaults to 0. The environment and current working directory are read at app startup, before App construction and `setup()`. DELAY counts from app startup and never pauses the app. With DELAY 0, sampling starts at 1000 Hz before setup and includes setup work. Start and stop are checked on the main thread once per main-loop turn (each OS event-loop wake, or each pass of the headless loop), not at frame starts. With DELAY > 0, sampling starts at the first turn after DELAY; if setup is still running when DELAY elapses, it starts at the first turn after setup returns. DURATION counts from the actual profiling start, and stop and save happen at the first turn after DURATION, so a very slow app (for example 1 FPS) can save a capture with `frames` 0. A visible window keeps getting turns from its display refresh even in EVENT_DRIVEN mode with nothing to draw, so an idle app still stops on time; a hidden or minimized window may get no turns until its next event, which delays the stop. With DELAY 0, if setup overruns the duration, the whole capture is retained until setup returns and the next turn. No capture worker or periodic saving is used.

`TRUSSC_PROFILE_CAPTURE_PATH` selects the output. A value ending in `.json` is the exact file, overwritten if it exists. Any other value is a folder, created if missing, containing `profile-<datetime>.json`; an existing file is never replaced: the first free name with `-2`, `-3`, etc. is used, checked again at save time. Relative paths resolve against the working directory at startup. When unset, the folder is `getUserDataPath()`. PATH alone does not trigger capture. Files are written to a temporary file in the same folder and atomically renamed over the target (Windows uses `MoveFileExW`), so readers see a complete file.

The shared `tc_get_profile` serializer is used with `topN:1000`, plus a top-level `complete` flag. A finished capture has `"complete": true` and the app keeps running. Normal shutdown (window close, `exitApp()` or `std::exit`) saves the partial capture with `"complete": false` and logs that it was cut short. A crash or kill loses the capture. A notice at capture start gives duration and output path; a second notice at completion gives the path and top five non-wait functions by self count, with `shortName`, self % (of non-wait samples) and total % (of all samples), followed by one compact line of the top three app functions by own %.

Memory grows by about 2.9 MB per minute per sampled thread at 1000 Hz; the capture pins its start so an overlong setup cannot evict early samples.

Invalid values, DELAY without DURATION, an existing profiling session at capture start, and unsupported/Release builds warn and skip capture. If app code or MCP restarts profiling while the capture runs, the capture is dropped with a warning and the new session is left alone; if it only stops profiling, what was captured is saved with `"complete": false`. Unsupported/Release warnings appear on every launch with a duration/delay request; when neither is set there is no per-frame capture work.

```sh
TRUSSC_PROFILE_CAPTURE_DURATION=15 TRUSSC_PROFILE_CAPTURE_DELAY=0 TRUSSC_PROFILE_CAPTURE_PATH=./profiles ./myApp
```

`frames` counts app frame starts in the requested time span, the same for every selected thread; `seconds * 1000 / frames` gives milliseconds per frame when nonzero. Every window's frame counts, so an app with two windows at the same rate reports twice the frames; divide by the window count for the time per display refresh. Functions include `shortName`, and edges include `callerShort`/`calleeShort`, with templates and nonempty parameter lists shortened for display.

On Linux, profiling interrupts main unconditionally and other running threads with the reserved real-time signal
`SIGRTMIN + 4`, installed with `SA_RESTART`. `poll`, `select`, `epoll_wait`,
`nanosleep`/`clock_nanosleep`, and socket calls with a receive/send timeout can
still return early with `EINTR`; retry interrupted waits. Include `<poll.h>` and
`<cerrno>` on Linux for this example:

```cpp
struct tcApp : tc::App {
    void update() override { int n; do n = ::poll(nullptr, 0, 1); while (n < 0 && errno == EINTR); }
};
```

Linux start fails with a warning if the signal is initially occupied or blocked on main.
There is no API to select another signal. After the first session, keep it reserved
for the process lifetime: stop leaves an inert host-owned handler for late signals.
Concurrent handler changes are unsupported. Stop when the session ends:

```cpp
tc::stopProfiling();
```

Linux names static and local functions from the ELF symbol table, using the same
symbol for the demangled name and runtime function-start address. Stripped binaries
fall back to dynamic symbols or `module+offset`. Missing or rejected ELF files use
the same fallback. Linux GL swap waits are attributed as `Present`.

Linux PLT hits use the same `[stub]` prefix as macOS stubs: `[stub] <target>` for a recognized `.plt` or `.plt.sec` entry, or `[stub] <module>+0x<offset>` for a section fallback, including `.plt.got` and PLT headers. The row address is the entry start when named, otherwise the section start.

On Windows x64 the sampler suspends the main thread, copies its live stack, resumes it, and
then unwinds the copy with the x64 unwind tables, so frame pointers are not needed. Names come
from local PDBs through DbgHelp (no symbol server, `_NT_SYMBOL_PATH` ignored). A module without a
matching PDB, such as a system DLL, is named from its export table when an export starts the
function; other functions show `module+0xOFFSET` rows keyed by function start.
Incremental-link thunks show as `[stub] <target>`, with a decorated C++ target undecorated and an
`extern "C"` target kept as is; only a thunk name that cannot be parsed shows `[stub] <module>+0x<offset>`. Hot-reload guests link with
`/PDBALTPATH:none`, so their frames currently use offsets. DbgHelp options are process-wide: while sampling runs, the profiler's
options (local symbols only) also apply to other DbgHelp users in the process. DbgHelp is
single-threaded, so using it from elsewhere in the process (minidump writers, other stack walkers)
while profiling is unsupported. D3D11 swap waits are attributed as `Present`. Windows ARM64 is not
supported yet.
If `ResumeThread` fails, store locking and DbgHelp cleanup are skipped, but local cache destruction still frees heap memory and can block on an allocator lock held by the suspended main thread, leaving `stopProfiling()` waiting to join.

Restart after a resume-failure warning is allowed (macOS and Windows); if the app then hangs, a thread stayed suspended — restart the app.

```cpp
if (!tc::isProfiling()) tc::startProfiling();
```

Profiling can continue across hot reloads. After each guest unload/load, the sampler
refreshes symbols and executable ranges; stored samples retain their resolved names.
Each function has one row keyed by `(address, module, name)`, shared by edges and call trees.
Across reload generations, unchanged functions merge; rows at the same address stay
separate only when the name or module differs.
Caution: a sample captured before unload and resolved afterward can still encounter
missing or replacement code, including RTTI. This rare race is not synchronized with the loader.

```cpp
auto profile = tc::getProfile();
```

Caution: macOS/Linux hot-reload guests intentionally use `-O0` for faster iteration,
so user-code timings are unoptimized. MSVC guests keep configured optimization
(`/O2` in RelWithDebInfo). For real costs, disable hot reload (remove `TC_HOT_RELOAD`)
and profile a normal RelWithDebInfo build:

```sh
trusscli build --relwithdebinfo
```

The class list is an observed runtime view. It counts exact live dynamic types in
the selected subtree and recursively includes base types with zero instances.
Detached/deleted Nodes, Mods and other helper objects are outside this traversal.
Names match `ProfileClass.type` and tree `type`; hot reload generations merge by
full name, with the union of direct bases if a hierarchy changed. Call the C++
helper only on the main thread:

```cpp
void tcApp::update() { for (const auto& c : tc::getObservedClasses(*this)) tc::logNotice("Class") << c.type << " x" << c.instances; }
```

`bases` contains full names of direct bases, including virtual/private bases.
Itanium targets use runtime RTTI; MSVC/clang-cl and unknown RTTI kinds return
`inheritanceAvailable=false`, so an empty list then means unavailable. Check it:

```cpp
void tcApp::update() { for (const auto& c : tc::getObservedClasses(*this)) if (!c.inheritanceAvailable) tc::logNotice("Class") << c.type << " bases unavailable"; }
```

The TrussC Hub's STRUCTURE tab shows this tree together with class heat from `tc_get_profile`.

For `tc_get_health` leak graphs, skip snapshots without `privateBytes`; no private-memory measurement API is available on Web. In C++, skip a zero result:
```cpp
void tcApp::keyPressed(int key) {
    if (auto bytes = getMemoryUsage()) logNotice("Memory") << bytes;
}
```

Both audio tools read the same per-channel, post-clamp output history and never
start the engine. `framesWritten` identifies the end of the snapshot and counts
frames since the latest engine initialization; reinitialization clears history.
Before any initialization, the tools return an error. After shutdown, retained
history remains readable. Spectrum analysis zero-pads missing startup frames;
capture writes only actual frames and fails if none are available. If concurrent
callbacks prevent a coherent snapshot, the tools return an error to retry. Capture does
not wait for new audio. The existing `getAudioAnalysisBuffer()` reads this same
ring while keeping its 4096-sample limit and L/R mono average.


Main-thread `tc_get_profile` reads with `lifecycle:true` include `lifecycleStacks`
when phase samples are available. Only the Hub Structure poll requests this data. Each group has leaf-first `frames: [{name, module, address}]` using
the profiler's resolved symbols, and six `byPhase` counts in Structure strip order:
setup, update, draw, events, audio, threads. These groups cover the same window
across all sampled threads and are unaffected by `topN`, `tree` or `treeMinSamples`.
Audio means the engine's `audio` callback thread; other workers use threads.
The Hub credits each source-discovered app class on a stack once per sample;
multiple methods and recursion do not add extra weight. Shares use all samples in
that phase as the denominator, so inclusive class shares can overlap. A measured
slot can be filled without a declared lifecycle override. Older apps without this
field retain scope-attributed class timing.

`edges` contains `{caller, callerAddress, callee, calleeAddress, samples}` objects.
Caller and callee reuse the function rows' `(address, module, name)` keys. Adjacent captured
frames produce caller -> callee edges; each caller/callee key pair, including a recursive
self-edge, counts once per sample. Edges have no `byPhase` breakdown. These are
sample counts, not invocation counts:

```cpp
for (const auto& e : tc::getProfile().edges)
    tc::logNotice("Profile") << e.caller << " -> " << e.callee << " " << e.samples;
```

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

Profile::unattributed counts accepted samples with no active scope, including startup gaps or code outside framework entries. It should be small because OS-loop waits are tagged Idle. A large value warrants checking where main-thread work runs; these samples remain in samples and function/edge output.
```cpp
auto p = tc::getProfile();
tc::logNotice("Profile") << p.unattributed << " / " << p.samples;
```

The profiler is included in every configuration except Release and MinSizeRel on every OS; there is no user override. `trusscli build` defaults to RelWithDebInfo; `trusscli build --release` has no profiler. For CMake, use RelWithDebInfo (or Debug); with a multi-config generator, select it at build time.
```sh
trusscli build
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --config RelWithDebInfo
```

`isProfilingSupported()` is true only for a build with the profiler and a macOS/Linux desktop arm64/x86-64 sampler or Windows x64 built with MSVC or clang-cl. It is false for Release/MinSizeRel, Web, iOS, Android, Windows ARM64/ARM64EC/MinGW, and unsupported architectures.

```cpp
void tcApp::keyPressed(int key) {
    if (key != 'p') return;
    if (!isProfilingSupported()) {
        logNotice() << "Profiler is not available in this build (use RelWithDebInfo)";
        return;
    }
    if (isProfiling()) stopProfiling();
    else startProfiling();
}
```

True does not guarantee start succeeds, for example if the Linux profiler signal is already taken:
```cpp
if (!tc::startProfiling()) tc::logNotice() << "Profiler could not start";
```

In Release/MinSizeRel, start returns false with a warning to use RelWithDebInfo (or Debug), isProfiling is false, getProfile returns an empty Profile, and stop/reset do nothing. `tc_get_profile` returns its existing error shape with `supported:false` and the same build recommendation:
```json
{"action":"read"}
```

On Linux, reserve `SIGRTMIN + 4` for the process lifetime after the first profiling session. Stop disables capture but keeps the host-owned handler installed for late delivery. A live blocked thread keeps its outstanding request across restart until delivery; it reports drops and is never unmasked. Linux discovers `/proc/self/task` at start and about every 100 ms, pins each task directory, and checks incarnation liveness before publishing non-main captures. Running-state checks scale with thread count; there is no cap.

The R filter reduces but cannot eliminate EINTR, including in third-party libraries. Core waits retry interruptions; external code must do so too. For a finite wait, recompute its remaining absolute deadline after each interruption. A minimal retry (include `<poll.h>` and `<cerrno>`) is:
```cpp
int ready;
do { ready = ::poll(nullptr, 0, 1); } while (ready < 0 && errno == EINTR);
```

Select an ID returned by the current run; omit `thread` to preserve the main-thread view. macOS, Linux and Windows x64 (MSVC/clang-cl) sample all process threads by default, including audio, and exclude the sampler. Main retains elapsed-time sampling, including waits; other threads contribute best-effort running samples only. If the Windows NT thread-discovery adapter is unavailable, Windows warns and falls back to main-only capture. Threads and OS names refresh at start and about every 10 ms on macOS, and about every 100 ms on Linux and Windows; exited and zero-sample rows remain selectable until the next start. Non-main functions and quality counts describe that thread, with empty nodes/classes/edges and no Node/phase attribution.

```json
{"name":"tc_get_profile","arguments":{"action":"read","seconds":10}}
{"name":"tc_get_profile","arguments":{"action":"read","thread":"1","tree":true}}
```

Caution: after start replaces a run, refresh the list before reusing an ID; an invalid selection on stop returns an error and leaves profiling running.

```json
{"name":"tc_get_profile","arguments":{"action":"read"}}
```

Windows samples a non-main thread only when its CPU cycle time advanced since the previous check and is advancing at the check (running now). Read errors skip that thread for the tick. The NT snapshot refreshes thread enumeration/identity about every 100 ms and never supplies per-tick running state. On Windows, the sampled share of short-burst threads can be off by about ±10%; use `cpuSeconds` for a thread's CPU share. Suspending audio or a lock-owning worker can delay output; real-device audio validation remains required. A failed Windows ResumeThread stops further capture and retains the existing possible teardown wait on a suspended allocator/loader-lock owner.

If the sampler stops on an error, a warning logs the reason and isProfiling() returns false; the MCP running field also becomes false. Exception warnings include what() when available and repeat for each occurrence. After a failed target resume, the warning is deferred to a main-thread isProfiling(), control, or profile-read call, before any store lock or join. Profiler control calls made by a diagnostic log listener are ignored to prevent reentrant joins.
```cpp
if (!tc::isProfiling())
    tc::logNotice("Profile") << "Sampling stopped; check profiler warnings.";
```

On macOS the sampler runs at the main thread’s QoS (user-interactive) because it suspends running threads; other platforms keep the default priority.

Caution: macOS checks running state before suspension; Linux samples non-main threads only when their CPU clock advanced since the previous check and a retained task stat FD reports R. Time spent runnable but waiting for a CPU is not counted for non-main threads. The first observation and clock read errors fall through to the stat check. Both can race with a state change; these counts are not exact scheduled CPU time. Sleeping threads are skipped without a dropped record. Threads shorter than the discovery interval (~10 ms on macOS, ~100 ms on Linux and Windows) can be missed.
```cpp
auto p = tc::getProfile(10);
for (const auto& t : p.threads) if (!t.main) tc::logNotice("Running samples") << t.samples;
```

Caution: missing stack bounds (pthread bounds on macOS or a readable mapping containing SP on Linux) produce a leaf-only truncated sample; system code without frame pointers can also produce incomplete stacks. Capturing any thread, including audio or a lock owner, can delay real-time output; device audio validation is still required.
```json
{"name":"tc_get_profile","arguments":{"action":"read","thread":"1"}}
```

Caution: if thread_resume fails on macOS, further capture stops. Local cache destruction can still block on an allocator lock held by the suspended target, so stopProfiling can wait indefinitely. This existing exceptional failure is not recoverable here.
```cpp
tc::stopProfiling();
```

`tc_get_profile` dispatches on the main thread, so a hung main thread cannot answer it. For read/stop, when the owning App has a live Window or an unowned request has exactly one open Window, the next afterFrame safe point copies an owning snapshot under the store lock; aggregation and JSON construction/serialization run on the waiting HTTP worker. If no deferred target can be resolved (including headless use or ambiguous unowned Windows), or the target is already known to be unable to present, the tool computes synchronously. Start/reset and validation errors remain synchronous. The public C++ `getProfile()` also remains synchronous. Snapshot counting, copying, and expiry still cost main-thread time; stop also waits for the sampler and scans retained Node IDs. Enable Control before calling the tool:

```cpp
void tcApp::setup() { tc::mcp::setToolLevel(tc::mcp::ToolLevel::Control); }
```

Profile counts cover the retained window, including retired sampled IDs in class `instances`; repeated polls overlap. For a trailing ten-second snapshot:

```json
{"action":"read","seconds":10,"topN":20}
```

For a call tree, use `tree` (boolean, default false) and `treeMinSamples`
(integer, default 2, minimum 1). Both fields apply only to `read` and `stop`;
including either on `start` or `reset`, even `tree:false`, returns the existing
error shape. Unknown fields, wrong types, and values below the minimum are errors.

```json
{"action":"read","tree":true,"treeMinSamples":5}
```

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
limit the tree, and there is no extra depth limit. For example, an excerpt is:

```json
{"callTree":[{"name":"main","module":"app","address":"0x100","samples":20,"self":0,"children":[
  {"name":"update","module":"app","address":"0x200","samples":20,"self":2,"children":[
    {"name":"work","module":"app","address":"0x300","samples":18,"self":18,"children":[]}]}]}]}
```

When `tree` is false, no `callTree` field is emitted and the flat response stays
unchanged. `schemaVersion` remains 1. To fold nothing, set the threshold to 1:

```json
{"action":"stop","tree":true,"treeMinSamples":1}
```

#### Hidden windows

Every Window defaults to pausing updates and skipping draws while hidden, and the screenshot tools
capture it inside its own frame. So:

- While the OS reports the window hidden, `tc_list_windows` shows
  `"occluded": true` for it, and `tc_get_screenshot` / `tc_save_screenshot`
  fail at once with `window N is not visible (the OS reports it hidden: ...),
  so it renders no frames: make it visible and retry`. The flag is the OS
  signal that pauses the window, not a diagnosis, so raising the window does
  not always help: macOS: minimized, fully covered or on another Space
  (NSWindow occlusionState); Windows: minimized, or DXGI reports the window
  occluded (while the session is locked or the display is off; under DWM a
  window that is merely covered keeps rendering and is not flagged); Linux
  (X11): minimized, or fully obscured (only reported without a compositing
  manager; under a compositing WM such as GNOME's a covered window keeps
  rendering and is not flagged).
- Otherwise the request waits for the window's next frame. If none comes
  within 5 s (the window became hidden after the check, the platform has no
  signal for how it is hidden, or `Window::setFps()` throttles it very low),
  it fails with `the window rendered no frame within 5 s (minimized, hidden
  or closed?)`.
- These rules apply to every Window. `Window::context()` and its scheduling fields are internal; there is no public hidden-update or hidden-draw switch. App code can query the resolved Window with `isWindowOccluded()`.

### Read recent app logs through MCP

`tc_get_logs` reveals app errors that screenshots cannot show, such as shader compile errors and missing files. It is available at ReadOnly and Control, immediately after screenshot and node-tree tools in discovery. App logs enter the ring through the existing listener without changing console or file output.

Enable inspection and emit a searchable module-tagged line:

```cpp
void tcApp::setup() {
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
    logNotice("Scene") << "ready";
}
```

For example, call `tc_get_logs {"level":"warning","contains":"shader","context":2,"last":10}`. Each entry contains `seq`, `time` (`HH:MM:SS.mmm`), `level`, `module`, `message`, and `context` (true for added neighboring lines). Use the returned `lastSeq` as `since` on the next call to read new lines. `dropped` counts entries evicted from the 2000-entry ring during this server run.

The ring exists only while the MCP server runs and resets on restart. Replies keep the newest selected lines within 256 KiB of escaped JSON text and cap each message/module at 4096 UTF-8 bytes; matching uses the full stored text. Context may add lines beyond `last`. This is recent inspection, not a complete log archive: no MCP API recovers evicted lines or truncated message text. For a persistent record at the configured file threshold (Notice by default), enable file output alongside MCP:

```cpp
void tcApp::setup() {
    setLogFile("app.log");
}
```

### Recording Tools (ReadOnly)

The video counterpart of `tc_save_screenshot` — capture the window to a video file with the native encoder (no ffmpeg). Registered independently of exposure at ReadOnly level, like screenshot capture. Starting records an explicitly resolved Window; stopping operates the process recorder even after that Window closes.

| Tool | Arguments | Description |
|------|-----------|-------------|
| `tc_start_recording` | `window`, `path`, `duration`, `fps`, `codec` (all optional) | Start recording the addressed Window. `window` is a positive ID; omission requires exactly one open Window. Omit `path` for a timestamped `recording-<timestamp>.mp4` (`.mov` for ProRes) in the data dir; relative paths resolve under the data dir. `duration` (seconds) makes a fixed-length clip that **auto-stops and finalizes itself** at exactly that length (omit or `0` = unlimited). `fps` is the target frame rate (default 60; ProMotion frames are decimated to it). `codec` is `h264` (default) / `hevc` / `prores422` / `prores4444`. Returns `{status, path (resolved), fps, codec}` plus `duration` when a fixed length was set |
| `tc_stop_recording` | (none) | Stop the current recording and finalize the file. A manual stop **always wins** over a pending fixed `duration` — it finalizes immediately at the current length. Returns `{status, recording:false, path, frames, length}` (`length` = measured output seconds). Finalization or an earlier append failure returns `status:"error"` and `message`. An idle recorder retains any automatic-stop failure; otherwise it returns `{status:"ok", recording:false, message:"not recording"}` |

### Moving and resizing windows over MCP

`tc_set_window` requires Control. Enable it in your app:

```cpp
void tcApp::setup() {
    mcp::setToolLevel(mcp::ToolLevel::Control);
}
```

| Tool | Arguments | Result |
|------|-----------|--------|
| `tc_set_window` | `window`, `x`, `y`, `width`, `height`, `fullscreen` (all optional) | Move, resize, or switch fullscreen in one call. Omit `window` only with exactly one open Window. Returns `{status: "ok", window, applied: {x, y, width, height, fullscreen}}` and, when needed, `unsupported: {field: reason}` for each requested field the backend cannot apply. |

```json
{"name":"tc_set_window","arguments":{"x":100,"y":80,"width":400,"height":700}}
```

Width and height use logical window units (points) in every mode, including
pixel-perfect mode, matching `tc_list_windows`. Position uses the decorated frame's
top-left where the window manager exposes frame extents, otherwise the client
origin (including Xwayland under labwc, where decorations are outside X).
OS screen coordinates are physical pixels on Windows, points on macOS, and
pixels on X11, relative to the primary screen; negative coordinates are valid,
including (-1,-1). On Windows 10/11, x/y refer to the frame rect including the
invisible resize border (about 7–8 px at 100%), so the visible left edge starts
a few pixels right of x. When position is unavailable (Web,
iOS, Android, headless, or a binding without a position query), both
`tc_list_windows` and `tc_set_window`'s `applied` return `"x": null, "y": null`.
Numeric fields must be JSON integers: width/height in 1..32767 and x/y in
-32768..32767 as integer values in OS screen coordinates. Linux additionally
enforces X11's signed 16-bit positions and unsigned 16-bit pixel extents after
DPI conversion. Invalid input and unknown or ambiguous targets are errors;
validation happens before any changes.

The result observes the actual state after three target frames or 250 ms,
whichever comes first, measured from when the app's main loop handles the request.
This is not an end-to-end response-time bound: a main loop blocked in present
can delay request handling and the reply, including for `tc_list_windows`.
WM clamping is returned as observed, without an error.
A WM that never answers leaves the observed state unchanged. A window that
closes during the wait returns a tool error. A later WM transition can finish
after the reply; call `tc_list_windows` again to observe it. This bounded wait
also works for an occluded window that renders no frames.

Geometry is refused while fullscreen or entering/leaving fullscreen, with a
reason per field. Leave fullscreen, wait until it is windowed, then move or
resize. A combined call applies geometry before entering fullscreen. The
equivalent app-side ordering, starting with a windowed WindowSettings, is:

```cpp
void tcApp::setup() {
    tc::setWindowSizeLogical(400, 700); getWindow()->setFullscreen(true);
}
```

Web and mobile cannot move or resize an OS window through this tool; their
page layout or screen owns the size. MCP cannot provide the user gesture
needed to enter browser fullscreen (leaving it is allowed), and mobile
fullscreen is screen controlled.
These fields return `unsupported` with a reason. There is no move/resize API
for these platforms. Headless mode has no desktop window control API.

This version's Linux backend uses X11, including Xwayland. It has no native
Wayland backend or API; native Wayland positioning cannot be provided by
setting a different MCP argument. Use an X11/Xwayland session for this tool.

### MCP Control tools and text input

MCP tools that operate the app require a Control grant:

```cpp
void tcApp::setup() {
    mcp::setToolLevel(mcp::ToolLevel::Control);
}
```

Mouse coordinates share the app units of
`tc_list_windows` width/height, with origin at the top-left: points by default,
pixels in pixel-perfect mode. `dpiScale` converts full-resolution screenshot
pixels to points; a downscaled screenshot must first be scaled back to its
full-resolution dimensions. Input tools echo the resolved Window ID and applied
coordinates, button, key, scroll delta or text.

Key press/release accepts only the 120 defined, nonzero `sapp_keycode` values
(including uppercase ASCII letters); undefined values and non-integer JSON
values are rejected. Synthetic input can therefore hold at most 120 keys.
Mouse buttons must be integers 0–2 (`tc_mouse_move` also accepts -1 or omission
for a plain move). Mouse coordinates and scroll deltas must be finite floats,
and modifier flags must be JSON booleans. Invalid input returns a tool result
with `isError: true` before any input callback or state change, including modifier keys.

| Tool | Arguments | Description |
|------|-----------|-------------|
| `tc_quit` | (none) | Quit the application gracefully |
| `tc_mouse_move` | `x`, `y`, `button` (optional) | Move cursor; with `button` held, emits a drag |
| `tc_mouse_press` | `x`, `y`, `button` | Press and hold — start of a drag gesture |
| `tc_mouse_release` | `x`, `y`, `button` | Release — end of a drag gesture |
| `tc_mouse_click` | `x`, `y`, `button`, `shift`/`ctrl`/`alt`/`super` (optional) | Click mouse button (0:left, 1:right), optionally with modifier keys held — e.g. `super: true` Cmd+clicks |
| `tc_mouse_scroll` | `dx`, `dy` | Scroll mouse wheel |
| `tc_key_press` | `key`, `shift`/`ctrl`/`alt`/`super` (optional) | Press a key (sokol_app keycode; letters are uppercase ASCII, `'A'`=65). A modifier flag presses that modifier's own key first, so both `e.shift` and `isShiftPressed()` see it |
| `tc_key_release` | `key`, `shift`/`ctrl`/`alt`/`super` (optional) | Release a key; a modifier flag releases that modifier's own key afterwards |
| `tc_type_text` | `text`, `window` (optional) | Deliver UTF-8 text through `charInput`, one event per codepoint, tagged `"mcp"`; echoes the applied text and resolved Window ID |
| `tc_select_node` | `id` | Select a node by instance id (0 clears); drives the same selection an inspector shows |
| `tc_set_node_members` | `id`, `members`, `mod` (optional) | Set reflected members from a JSON object (same encoding as `tc_get_node_tree`; enums accept label string or int). Pass `mod` (a Mod's short type name, e.g. `"LayoutMod"`) to target a mod attached to the node instead of the node itself. Reports `applied` / `skipped` (type mismatch) / `readOnly` / `unknown` keys. Derived members are editable but not saved; canonical values win when both are supplied |

Injected key events go through the same two channels a real key does: the
`keyPressed` / `keyReleased` callbacks **and** the held-key set that
`isKeyPressed()` / `isShiftPressed()` read — so an app that polls in `update()`
reacts to injection just like it does to the keyboard. `tc_key_press` /
`tc_key_release` reply with the resulting `heldKeys`, which is the quickest way
to see the state an app is actually looking at.

Character input is separate from key presses: `events().charInput` and
`App::charInput(const CharEventArgs&)` receive one Unicode scalar per event.
Use `tc_type_text {"text":"日本語😀"}` for text entry. It requires Control and
accepts up to 4096 Unicode codepoints per call. Send longer text in successive
calls of at most 4096 codepoints.
It sends character events without synthesizing key presses or releases.
A windowed tcApp receives the same character events:

```cpp
void tcApp::charInput(const CharEventArgs& e) {
    logNotice() << e.codepoint;
}
```

A windowed tcApp can also send a character directly:

```cpp
void tcApp::setup() {
    getWindow()->injectInput(InputEvent::charInput(U'é'), "test");
}
```

The modifier flags are shorthand for pressing that modifier's **own key**
(`shift` → keycode 340, `ctrl` → 341, `alt` → 342, `super` → 343), the way a
real keyboard does it — pair the same flag on press and release. To hold a
modifier across several keys, press and release its keycode explicitly; the
presses in between inherit it:

```
tc_key_press   {"key": 340}          # Shift down
tc_key_press   {"key": 65}           # 'A' arrives with shift = true
tc_key_release {"key": 65}
tc_key_release {"key": 340}          # Shift up
```

The node tools make a scene **round-trippable for agents**: arrange things in a
GUI (e.g. with the `tcxNodeInspector` addon's gizmo), then `tc_get_node_tree` to
read the exact values back and bake them into code — or drive the scene the
other way with `tc_set_node_members`.

To enable these tools in a default build, call
`mcp::setToolLevel(mcp::ToolLevel::Control)` in `setup()`.
Dev builds already grant Control.

### ImGui Tools (requires tcxImGui addon)

Add `tcxImGui` via `trusscli addon add tcxImGui` or `addons.make`, and call
`tcx::imgui::setup()`. It always registers the tools: widget/touched queries require
ReadOnly; click/input/checkbox and resetting the touched record require Control.
The grant can be set before or after `tcx::imgui::setup()`.

| Tool | Arguments | Description |
|------|-----------|-------------|
| `tcx_imgui_get_widgets` | `window`, `windowId` (optional) | Widgets drawn in the last frame, in every window running imgui: label, `window` (ImGui panel), `windowId` (OS Window, positive IDs from `tc_list_windows`), type, rect, and for value widgets `widget` / `valueType` / `value` — floats at full precision, N-component widgets (`DragFloat3`) as one array under their own label, colors as the variable holds them (0-1, `colorSpace` `rgb`/`hsv`), `SliderAngle` in radians, a `RadioButton(int*)` with `buttonValue` (the value that button sets). `touched` = changed by hand |
| `tcx_imgui_get_touched` | (none) | What the user changed by hand since startup or the last reset, with current values. `widgets`: the ImGui value widgets changed — sliders, drags, inputs, colors, combos, text, `Checkbox`, `MenuItem` / `Selectable` with a `bool*`, `RadioButton` with an `int*`, `ListBox` (under its own label, with the index) — each with the value of its variable (not drawn right now = last known value, `visible: false`). Items that change no variable are not recorded: buttons, menu headers, action menu items, `MenuItem(label, shortcut, bool selected)` even as a toggle, plain `Selectable`s, `RadioButton(label, bool)`; `inspector`: tcxNodeInspector edits per node (node type / name / id, mod, member path, value in the `tc_get_node_tree` encoding). Code assignments, `tc_set_node_members` writes and values set by `tcx_imgui_input` on a value widget are not recorded |
| `tcx_imgui_reset_touched` | (none) | Clear that record (both lists). No value changes |
| `tcx_imgui_click` / `tcx_imgui_input` / `tcx_imgui_checkbox` | `label` + tool args, `window` / `windowId` (optional) | Drive a widget by label. `tcx_imgui_input` is for widgets that hold a value (and text fields); buttons and other items without a variable are pressed with `tcx_imgui_click`. `tcx_imgui_input` on a value widget takes the value as JSON in the units `tcx_imgui_get_widgets` reports (`[x, y, z]`, colors 0-1, radians, `true`, an index; for a `RadioButton(int*)` target the button whose value you want: another button's value is refused), writes it into the variable on the next frame (the widget returns true in that frame, so `if (DragFloat(...)) apply();` code runs, unless the variable already held the value) and reads it back, then checks it again in the frame after; text fields are typed into, items with no variable (buttons, `RadioButton(label, bool)`) are refused with a pointer to `tcx_imgui_click`. A composite widget (`DragFloat3`, `ColorEdit4`) cannot be clicked |

`windowId` selects a positive native Window ID; zero is invalid. Widget actions may omit it only when exactly one Window is open. Read-only widget listing may list all Windows. Invalid or ambiguous targets include the available IDs in their error.

`tcx_imgui_input` takes the form reported by `tcx_imgui_get_widgets` and
`tcx_imgui_get_touched`: the variable's form. For `SliderAngle`, send radians
(e.g. `"1.5707964"` for 90 degrees), even though the widget displays degrees.
The input response includes `"unit": "rad"` and the value read back in radians.
Non-numeric or non-finite angle text returns `{"status": "error", "message": "..."}`
and leaves the variable unchanged.

The "tweak by hand, then bake" loop: the user adjusts sliders / the inspector in
the running app → `tcx_imgui_get_touched` → write the values into the source →
`tcx_imgui_reset_touched`.

See [addons/tcxImGui/README.md](../../addons/tcxImGui/README.md) for full details on available tools and setup.

## Publishing Custom Ops Status

Apps can publish their own monitoring data — one line per value, no
supervisor-side configuration. A supervisor (e.g. `anchorbolt start`)
discovers the `tc_get_status` tool via `tools/list` and forwards the
payload to its monitoring server, where numbers registered with
`statusGraph` are plotted over time and images become live streams in the
dashboard.

```cpp
void tcApp::setup() {
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly); // publish status to the supervisor
    mcp::status("scene",         [&] { return sceneName; });     // shown as-is
    mcp::statusGraph("visitors", [&] { return visitorCount; });  // plotted over time
    mcp::statusImage("entranceCam", [&] { return camPixels; });  // e.g. a webcam
}
```

- `mcp::status(name, getter)` — a string or number, displayed as-is
- `mcp::statusGraph(name, getter)` — a number that wants to be a time series
- `mcp::statusImage(name, getter)` — `Pixels` fetched on demand via
  `tc_get_status_image` (a webcam feed turns your installation's spare camera
  into a monitoring camera with this one line)

Getters run on the main loop inside tool handlers, so they can safely read
app state. Registering the same name again replaces the entry.

### Operator Alerts

For events a human should hear about — a sensor disconnected, a help button
pressed — the app can raise an alert:

```cpp
mcp::alert("IR camera disconnected!");
```

The message is written to the log (WARNING level) and queued; a supervisor
drains the ReadOnly `tc_get_alerts` tool on its health cadence and forwards
each entry to its notification sinks (Slack / Discord / ntfy...), so an
alert can literally end up on someone's phone. It is deliberately named
**alert**, not notify: raise them for exceptional, human-relevant events,
not as a message bus. Thread-safe (callable from sensor callbacks and async
timers); the queue is bounded at 100 pending, oldest dropped first.

## Creating Custom Tools

You can easily expose your own application logic to AI using the `mcp::tool` builder in `setup()`.

```cpp
#include <TrussC.h>

void tcApp::setup() {
    mcp::setToolLevel(mcp::ToolLevel::Control);

    // Register a mutating tool; exposure follows the current grant
    mcp::tool("place_stone", "Place a stone on the board")
        .level(mcp::ToolLevel::Control)
        .arg<int>("x", "X coordinate (0-7)")
        .arg<int>("y", "Y coordinate (0-7)")
        .bind(std::function<json(int, int)>([this](int x, int y) {
            bool success = board.place(x, y);
            return json{
                {"status", success ? "ok" : "error"},
                {"turn", (int)board.currentTurn}
            };
        }));

    // Expose state as an MCP resource
    mcp::resource("app://board", "Current Board State")
        .mime("application/json")
        .bind([this]() {
            return board.toJSON();
        });
}
```

Tools default to Public when `.level()` is omitted. Mark mutating tools
Control and inspection tools ReadOnly (or exclude development-only tools with
a preprocessor guard). Core and official addons declare every tool's level.
Third-party addons choose their own levels: review their Verbose MCP tool list
or `tools/list`. The Notice exposure line reports only the level and tool count
(`ToolLevel Control: 34 tools`, for example). Enable the full name list in `tcApp::setup()`:

```cpp
void setup() override { setLogLevel(LogLevel::Verbose); }
```

In ordinary builds without a code grant, core and official
addons expose only the loopback health exception described above.

## Protocol Details

TrussC implements a subset of the **MCP (Model Context Protocol)** specification over HTTP.

### Request (AI -> App)
```bash
curl -X POST http://127.0.0.1:8080/mcp \
  -H "Content-Type: application/json" \
  -d '{
    "jsonrpc": "2.0",
    "id": 1,
    "method": "tools/call",
    "params": {
        "name": "place_stone",
        "arguments": { "x": 3, "y": 4 }
    }
  }'
```

### Response (App -> AI)
```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "content": [{ "type": "text", "text": "{\"status\":\"ok\"}" }]
  }
}
```

Tool failures produced by the framework use a JSON-RPC `result` with
`isError: true`. This includes exceptions thrown inline or in either deferred
stage, cancellation during server shutdown or hot-reload unload, and a timeout
waiting for a targeted window to render. The request's `id` is preserved and the
message is plain text in `content`:

```json
{
  "jsonrpc": "2.0",
  "id": 1,
  "result": {
    "content": [{ "type": "text", "text": "Tool execution error: example failure" }],
    "isError": true
  }
}
```

Unknown methods return JSON-RPC error `-32601`; unknown tools return `-32602`.
Invalid tool arguments return `isError: true` with a message so a client can correct
the call. A tool's own `{"status":"error",...}` result also sets `isError: true`
and retains the JSON text in its content.

Image tools (`tc_get_screenshot`, `tc_get_stencil`, `tc_get_status_image`) return an
MCP-standard **image content block** — clients like Claude Code render it
inline instead of receiving a Base64 wall — followed by a text block with
the metadata:

```json
{
  "result": {
    "content": [
      { "type": "image", "data": "<base64>", "mimeType": "image/png" },
      { "type": "text", "text": "{\"width\":1920,\"height\":1200,\"dpiScale\":1}" }
    ]
  }
}
```

## Testing with curl

```bash
# Build and start with Control for this development session
TRUSSC_MCP_PORT=8080 trusscli run --mcp &

# Initialize
curl -X POST http://127.0.0.1:8080/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","method":"initialize","id":1,"params":{}}'

# Take screenshot
curl -X POST http://127.0.0.1:8080/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","method":"tools/call","id":2,"params":{"name":"tc_save_screenshot","arguments":{"path":"/tmp/test.png"}}}'

# Mouse click (requires Control)
curl -X POST http://127.0.0.1:8080/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","method":"tools/call","id":3,"params":{"name":"tc_mouse_click","arguments":{"x":100,"y":200}}}'

# Record a fixed 3-second clip (auto-stops & finalizes itself); omit "duration"
# for an unlimited recording you end with tc_stop_recording. Omit "path" for a
# timestamped file in the data dir; the response carries the resolved path.
curl -X POST http://127.0.0.1:8080/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","method":"tools/call","id":4,"params":{"name":"tc_start_recording","arguments":{"path":"/tmp/clip.mp4","duration":3}}}'

# Stop early (a manual stop always wins — valid shorter file); no-op if idle
curl -X POST http://127.0.0.1:8080/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","method":"tools/call","id":5,"params":{"name":"tc_stop_recording","arguments":{}}}'
```

### Taking Screenshots from Shell

**IMPORTANT for AI agents**: Do NOT use macOS `screencapture`, OS screen recorders (QuickTime, `ffmpeg`-avfoundation, OBS, etc.), or similar OS commands. TrussC apps may render with Metal/OpenGL and the OS cannot capture the screen correctly. Always use the MCP tools — `tc_save_screenshot` for a still, `tc_start_recording` / `tc_stop_recording` for video.

```bash
# Start app, wait, take screenshot, then kill
# myApp was built with trusscli build --mcp
TRUSSC_MCP_PORT=8080 ./bin/myApp.app/Contents/MacOS/myApp &
sleep 2
curl -s -X POST http://127.0.0.1:8080/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","method":"initialize","id":1,"params":{}}'
curl -s -X POST http://127.0.0.1:8080/mcp \
  -H "Content-Type: application/json" \
  -d '{"jsonrpc":"2.0","method":"tools/call","id":2,"params":{"name":"tc_save_screenshot","arguments":{"path":"/tmp/screenshot.png"}}}'
kill %1
# Screenshot is now at /tmp/screenshot.png
```

## Connecting with AI Agents

### Via MCP Clients (Claude Desktop, etc.)

Configure your MCP client with the HTTP URL:

```json
{
  "mcpServers": {
    "trussc-app": {
      "url": "http://127.0.0.1:8080/mcp"
    }
  }
}
```

### Port Discovery

- If `TRUSSC_MCP_PORT` is set, the app uses that port.
- If not set (or set to `0`), the OS assigns an available port.
- After binding, the server logs `[MCP] HTTP server listening on http://127.0.0.1:PORT/mcp` as a Logger Notice. On desktop, read this message from stdout or the file selected by `TRUSSC_LOG_FILE`; Logger output includes a timestamp and `[NOTICE]` prefix. `onLog` listeners also receive the message.
- **Breaking in v0.8.0:** the raw stderr copy has been removed. Tools that previously parsed stderr must read the Logger line from stdout or the log file, or set a fixed port with `TRUSSC_MCP_PORT`.
- A console level of Warning or higher hides the Notice on stdout. The log file still receives it if its own level permits Notice (the default); if the app uses `setLogLevel(LogLevel::Warning)` or higher, it must call `setFileLogLevel(LogLevel::Notice)` before MCP startup to enable discovery through the file.
- To avoid log parsing, set a nonzero fixed port, for example `TRUSSC_MCP_PORT=8080`, and connect to `http://127.0.0.1:8080/mcp`. The server must still bind successfully; an occupied port is an error.
- From code: `mcp::getHttpPort()` returns the actual port number.

## Security Model

| Category | Required grant |
|----------|----------------|
| `tc_get_health` | Public; also the sole tool on the environment-opened health endpoint |
| Inspection, screenshots, recording, audio capture, status and alerts | ReadOnly |
| Input, scene mutation and quit | Control |
| ImGui widget/touched queries | ReadOnly |
| ImGui interaction and touched-record reset | Control |
| Custom tools | Declared `.level()`, default Public; explicit listener opt-in still required |

### Network exposure

By default the MCP server binds to **127.0.0.1 only** (loopback) and sends no
CORS headers, so it is reachable only by native MCP clients on the same machine
(a wildcard CORS origin would otherwise let any web page in your browser drive
it). The default is the address `127.0.0.1` rather than the name `localhost`,
because what `localhost` resolves to differs between OSes; one address keeps it
the same everywhere. The server is for native MCP clients: a web page cannot
call it, neither directly nor through a dev-server proxy that forwards the
page's `Origin`. For remote access, SSH tunnelling is the simplest safe option.

A web page can still *send* requests to a loopback server without CORS, so
every request is also checked before anything runs (as the MCP HTTP transport
spec requires):

| Check | Refused with |
|-------|--------------|
| When bound to loopback, `Host` must be `localhost`, `127.0.0.1` or `[::1]` (any port) — a DNS-rebinding page arrives under its own name | 403 |
| An `Origin` header, if present, must be the server's own (`http://localhost:PORT`, `http://127.0.0.1:PORT`, `http://[::1]:PORT`) — a browser page on any other origin, including another localhost port, is refused. Native MCP clients send none | 403 |
| `POST /mcp` must be `Content-Type: application/json` (parameters such as `; charset=utf-8` are fine) | 415 |

In a dev build, direct exposure can be configured with both:

| Variable | Effect |
|----------|--------|
| `TRUSSC_MCP_HOST` | Bind address — e.g. `0.0.0.0` for all interfaces (default `127.0.0.1`) |
| `TRUSSC_MCP_TOKEN` | Bearer token required on every `/mcp` request (`Authorization: Bearer <token>`) |

Binding a non-loopback host **without** a token is refused
(fail-closed) — the MCP surface can inject input and mutate the scene, so it is
never silently exposed to the network.

In ordinary builds HOST/TOKEN environment variables are ignored. Choose an
address in code with `mcp::startHttpServer(port, host, token)` **before**
`setToolLevel()`. The first opener decides the address: a later call with
different host, port or token logs an Error and changes nothing; matching
parameters are a no-op. A grant opens loopback automatically, so granting
first cannot be followed by silently changing the address.
