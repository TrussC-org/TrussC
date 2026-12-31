# AI Automation & MCP Integration

## What is this?

TrussC applications natively support the **Model Context Protocol (MCP)**.
This allows AI agents (like Claude, Gemini, or IDE assistants) to directly connect to, inspect, and control your running application via standard JSON-RPC messages over HTTP.

By enabling MCP mode, your app becomes a "tool" for AI, enabling:

- **Autonomous Debugging:** AI can read logs, check app state, and fix bugs.
- **Automated Testing:** AI can simulate user input (mouse/keyboard) and verify results via screenshots.
- **Game Agents:** AI can play games against humans by reading the game state directly.

## Enabling MCP Mode

During development, run `trusscli run --mcp` to give the AI full Control access. In a shipped app, inspection and control remain closed until you select a permission level in `setup()`.

| Permission level | Access |
| --- | --- |
| `Public` (default) | Public tools only, with explicit listener opt-in; environment-opened health is limited to `tc_get_health` |
| `ReadOnly` | Inspection, screenshots, recording and status |
| `Control` | ReadOnly plus input, scene changes and quit |

For development:

```bash
trusscli run --mcp
# Use a known port if your client needs one:
TRUSSC_MCP_PORT=8080 trusscli run --mcp
```

`trusscli build --mcp` / `run --mcp` set the CMake option `TRUSSC_MCP_DEV=ON`.
A build without `--mcp` explicitly sets it OFF. Dev builds grant `Control`,
start the server automatically, show `[MCP]` in every Window title, and log a
startup warning. Code cannot lower the dev build's permission level. Use ordinary builds
for distributed apps and production installations.

A production app grants inspection in `setup()` (use `Control` for input and
scene changes):

```cpp
void tcApp::setup() {
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
}
```

This opens the HTTP listener on `127.0.0.1`, using `TRUSSC_MCP_PORT` or an
OS-assigned port. `getToolLevel()` reports the permission level; `isDebuggerEnabled()`
means the permission level is at least `Control`. The permission level belongs to the host across
hot reloads. Registering a tool or resource alone never starts the listener.
To serve only your own Public tools, call `mcp::startHttpServer()` explicitly.
Web builds have no HTTP listener.

Use ordinary builds for shipped apps and select only the permission level they need. The server binds to loopback by default; use SSH tunnelling for remote access. Registering a tool alone does not open a listener. See [Security Model](#security-model) for the access rules.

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
- A console level of Warning or higher hides the Notice on stdout. The log file still receives it if its own level permits Notice (the default); if the app uses `setLogLevel(LogLevel::Warning)` or higher, it must call `setFileLogLevel(LogLevel::Notice)` before MCP startup to enable discovery through the file.
- To avoid log parsing, set a nonzero fixed port, for example `TRUSSC_MCP_PORT=8080`, and connect to `http://127.0.0.1:8080/mcp`. The server must still bind successfully; an occupied port is an error.
- From code: `mcp::getHttpPort()` returns the actual port number.


## Security Model

Choose a permission level for each tool category; `Control` includes `ReadOnly`. For development and shipped-app setup, see [Enabling MCP Mode](#enabling-mcp-mode).

| Category | Required permission level |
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

Native builds accept the token setting; the host setting is dev-only:

| Variable | Effect |
|----------|--------|
| `TRUSSC_MCP_HOST` | Dev builds only: bind address — e.g. `0.0.0.0` for all interfaces (default `127.0.0.1`) |
| `TRUSSC_MCP_TOKEN` | All native builds: bearer token required on every `/mcp` request (`Authorization: Bearer <token>`) |

Binding a non-loopback host **without** a token is refused
(fail-closed) — the MCP surface can inject input and mutate the scene, so it is
never silently exposed to the network.

Ordinary builds ignore `TRUSSC_MCP_HOST`. Choose an
address in code with `mcp::startHttpServer(port, host, token)` **before**
`setToolLevel()`. The first server start decides the address: a later call with
different host, port or token logs an Error and changes nothing; matching
parameters are a no-op. Selecting a permission level opens loopback automatically, so granting
first cannot be followed by silently changing the address.

A supervisor that launches the app can require a token without changing the
app's code:

```bash
TRUSSC_MCP_PORT=8080 TRUSSC_MCP_TOKEN=change-me ./myApp
# Clients then send: Authorization: Bearer change-me
```

A nonempty token passed to `mcp::startHttpServer(port, host, token)` takes
precedence over `TRUSSC_MCP_TOKEN`. An empty code token uses the environment
token in every native build. With an unset or empty environment token, access
stays unchanged. Setting a token alone does not start the listener.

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

| Variable | Behavior |
|----------|---------------|
| `TRUSSC_MCP=1` | No longer opens inspection/control tools. In a default Public app, opens loopback health only |
| `TRUSSC_MCP_PORT` | Chooses the port (0 = OS-assigned); at Public also requests loopback health only |
| `TRUSSC_MCP=0` | Prevents the listener from starting, including in dev builds |
| `TRUSSC_MCP_HOST` | Honored only by dev builds; ordinary apps choose the address in code as shown above |
| `TRUSSC_MCP_TOKEN` | Honored by all native builds; a nonempty code token takes precedence |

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

A loopback supervisor process (for example anchorbolt, TrussC's monitor) keeps passing `TRUSSC_MCP_PORT`.
Health monitoring needs zero code changes; screenshots and app-published status
need the permission setting above, or `Control` for input. HOST/TOKEN are not
involved in that loopback setup.

The bound endpoint is logged as a Notice to `onLog` and, when its threshold allows,
`TRUSSC_LOG_FILE`. Use a configured port when the client cannot read Notice-level logs.

For deprecated MCP entry points and environment changes, see [MIGRATION_0_9.md](MIGRATION_0_9.md#mcp-tools-need-a-dev-build-or-a-grant).

### Related: `TRUSSC_LOG_FILE`

Set `TRUSSC_LOG_FILE=app.log` to save logs, including startup errors, without code changes. The file threshold (Notice by default) filters lines; runtime exit protocol records reach an open file even at Silent. Relative paths resolve against the data folder. See [Debugging: read and save logs](DEBUGGING.md#1-read-and-save-trussc-logs) and the [logging reference](FOR_AI_ASSISTANT.md#logging) for path and output details.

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

### Screenshots and windows

ReadOnly screenshot requests need a visible Window. Use positive IDs from `tc_list_windows`; omit `window` only with exactly one open Window (see [Inspection Tools](#inspection-tools-readonly-except-public-health-and-control-profiler)).

| Tool | Arguments | Description |
| --- | --- | --- |
| `tc_get_screenshot` | `format`, `width`, `quality`, `window`, `crop`, `cropQuality` (all optional) | Screenshot as an MCP image content block (rendered inline by MCP clients) plus a text metadata block. Defaults to full-resolution lossless PNG; pass `width` for a downscaled monitoring thumbnail (aspect preserved, never upscales, clamped 16-4096) and `format: "jpg"` (+ `quality`, default 75) for small payloads. `window` is a positive ID from `tc_list_windows`; omit it only when exactly one Window is open. Zero is invalid. On Linux GL/GLES, Windows D3D11 and macOS Metal, GPU downscale precedes asynchronous readback; requests for one window in one frame share a capture at the largest requested width (full size if any omits `width`). Fixed-rate captures wait for the next scheduled frame; EVENT_DRIVEN draws one frame for a pending capture. Readback completion needs no further draw. A capture can still delay the frame that follows it on slow machines; no API guarantees hitch-free polling. Whole metadata contains `width`, `height`, `dpiScale`, `sourceWidth` and `sourceHeight`; source dimensions are the captured frame’s full framebuffer pixel size, including when `width` scales the image. Optional `crop: [x,y,w,h]` adds an unscaled region from the same frame after the whole image and its metadata; see [Screenshot crop](#screenshot-crop). Each Window is captured inside its own frame, so it must be visible: see [Hidden windows](#hidden-windows) |
| `tc_save_screenshot` | `path`, `window`? | Writes a full-resolution image through asynchronous desktop readback and the shared file Writer (format follows the filename). It returns the path and status after the write finishes, without image content; a write failure returns the error. File saves and image replies share the window capture queue. Optional positive `window` ID from `tc_list_windows`; omission requires exactly one open Window. The target Window must be visible, as for `tc_get_screenshot` |
| `tc_list_windows` | (none) | List open windows: `{windows: [{id, title, x, y, width, height, fullscreen, dpiScale, occluded}]}`. Width/height are logical window units (points) in all modes, including pixel-perfect mode. Position `x`/`y` are `null` when unavailable (Web, iOS, Android, headless, or a binding without a position query). Every `id` is a positive native Window ID; there is no default Window or zero alias. `occluded` is `true` while the OS reports that window hidden (`Window::isOccluded()`). Use the id as the `window` arg above |

### Fbo stencil inspection

Use ReadOnly permission for Fbo readback; see [Enabling MCP Mode](#enabling-mcp-mode).

| Tool | Arguments | Description |
| --- | --- | --- |
| `tc_get_stencil` | `fbo`, `width`? | Owned Fbo stencil as a grayscale PNG MCP image plus metadata. `fbo` is a debug name or index from `tc_list_fbos`, with the same lookup as `tc_analyze_image`. Optional positive `width` downsizes with nearest-neighbor sampling, preserving aspect ratio and never upscaling. Metadata: `{width,height,sourceWidth,sourceHeight,format:"R8",encoding:"png",origin:"top-left",interpretation:"exact"\|"preview",frame,target:{fbo:index}}`. Full resolution preserves stencil bytes; resized output is a preview. Readback runs after the frame on the render thread; encoding runs on the HTTP worker with the existing capture timeout. Window/main targets, MSAA Fbos and unsupported backend readback (including synchronous WebGPU) return errors. PNG only. |

### Audio engine diagnostics

Inspect the existing audio engine with ReadOnly permission; see [Enabling MCP Mode](#enabling-mcp-mode).

| Tool | Arguments | Description |
| --- | --- | --- |
| `tc_get_audio_state` | `devices` (optional, default `true`) | Audio engine diagnostics, read-only (never starts the engine): `running`; `output` `{device, default, backend, sampleRate, channels, requestedBufferSize, periodFrames, deviceSampleRate, deviceChannels, maxPolyphony}` (`requestedBufferSize` = `AudioSettings::bufferSize` as asked, 0 = backend default; `periodFrames` = the period the device granted); `input` `{running, device, sampleRate}` (the `getMicInput()` microphone); `playingSounds` (position and duration in seconds) `[{slot, path (resolved, the same string as `getPath()` and the logs, UTF-8), streaming, position, duration, volume, pan, speed, loop, paused, level}]` (`level` = the playback's output peak in the last callback); `master` `{peak, rms, clippedSamples}` (linear, measured before the clamp); `dropped` `{total, polyphonyLimit, streamLimit, decoderError, notRunning}` (plays refused since startup; `polyphonyLimit` = the `maxPolyphony` cap reached (0 unless a cap is set)); `thread` `{cpuUsage, cpuUsagePeak}` (fraction of audio-thread time: mix time / audio time over ~0.5 s of audio, 1.0 = a callback took as long as the audio it produced; `cpuUsagePeak` = the worst single callback, > 1 = a dropout); `devices` `{playback, capture}` lists. Meters and levels read 0 while the engine is not running. Pass `devices: false` to skip the enumeration when polling (it can be slow on some backends). Same numbers as `AudioEngine::getStats()` / `getPlayingSounds()` |

### Audio spectrum and capture

Use ReadOnly permission to inspect recent audio output; see [Enabling MCP Mode](#enabling-mcp-mode).

| Tool | Arguments | Description |
| --- | --- | --- |
| `tc_get_audio_spectrum` | `n`?, `window`?, `channels`?, `fmin`?, `fmax`?, `peaks`? | Full output FFT: `n` is a power of two from 64 up to the two-second ring length (default 1024); `window` is `hann` (default) or `blackmanharris`; `channels` is `mix` (default, all-channel average) or `each`; `peaks` defaults to 3. Returns `{sampleRate, n, binHz, framesWritten, channels: [{peak, rms, peaks: [{hz, dbfs}], spectrum}]}`. Peak/RMS are linear; spectrum is amplitude dBFS rounded to one decimal, with `null` for zero amplitude (−∞). All n/2+1 bins are returned unless inclusive `fmin`/`fmax` bounds select a range. Bin frequencies start at `ceil(fmin / binHz) * binHz`. Peaks use coherent-gain normalization and frequency interpolation. |
| `tc_save_audio_capture` | `path`, `seconds`? | Save the last `seconds` (default 1.0), ending at the call, as float32 WAV. Returns `{path, sampleRate, channels, frames, framesWritten}`. Relative paths resolve through `getDataPath()`; missing directories are created; paths without a `.wav` extension get `.wav` appended with a log warning. Duration is capped by the two-second ring and available history. Use `AudioRecorder` for longer recordings. |

### Audio history lifetime

Both ReadOnly audio tools (see [Audio spectrum and capture](#audio-spectrum-and-capture)) read the same per-channel, post-clamp output history and never
start the engine. `framesWritten` identifies the end of the snapshot and counts
frames since the latest engine initialization; reinitialization clears history.
Before any initialization, the tools return an error. After shutdown, retained
history remains readable. Spectrum analysis zero-pads missing startup frames;
capture writes only actual frames and fails if none are available. If concurrent
callbacks prevent a coherent snapshot, the tools return an error to retry. Capture does
not wait for new audio. The existing `getAudioAnalysisBuffer()` reads this same
ring while keeping its 4096-sample limit and L/R mono average.

### Health counters

The Public health exception supports supervisors; see [Environment and supervisors](#environment-and-supervisors). Use positive Window IDs from `tc_list_windows`; omission requires a sole Window, except for headless counters.

| Tool | Arguments | Description |
| --- | --- | --- |
| `tc_get_health` | `window` (optional), `threads` (optional) | Positive Window IDs apply here too; omission requires a sole open Window. Health reads counters even while that Window is hidden. A headless App may omit the target for virtual counters; an explicit ID is rejected because it has no Window. Lightweight liveness snapshot: `{buildKind, toolLevel, fps, frameCount, uptimeSec, width, height, version, pid, rssBytes, privateBytes?, mainQueuePending, memoryBytes, cpuSeconds?, diskFreeBytes?, diskTotalBytes?}`. Reads counters and one filesystem space summary (no GPU state or directory walk). See [Health counter interpretation](#health-counter-interpretation) for memory and CPU fields. |

`tc_get_health` reports `diskFreeBytes` (bytes available to this process) and `diskTotalBytes` (capacity) for the volume that holds the data folder. They describe the whole volume, so other programs change them too. A steady fall in `diskFreeBytes` over hours warns that the disk will fill. Both fields are omitted on Web or when the query fails; skip those samples.

### Health counter interpretation

In `tc_get_health` results (see [Health counters](#health-counters)), `pid` lets a supervisor confirm the reply comes from *its* child (port collisions); `privateBytes` is the number to graph for leaks; `rssBytes` also counts memory-mapped files and shared libraries. Private memory uses Windows Private Bytes (Task Manager "Commit size"), Linux/Android RssAnon, macOS/iOS footprint (Activity Monitor "Memory"). On macOS and iOS it also includes GPU memory the app owns, so it can be larger than `rssBytes`. `privateBytes` is omitted when `getMemoryUsage()` returns 0 (Web, read failure, or a zero measurement); `mainQueuePending` is how many `runOnMainThread` / `Deliver::Main` calls this frame's drain started with (each frame runs only those, so frames keep starting; a number that keeps growing means workers queue faster than the app runs them); `memoryBytes` is sokol-tracked allocations only; `cpuSeconds` is the process's user + system CPU time so far (omitted on Web or read failure): the change between two polls divided by the seconds between them is the CPU share, 1.0 per busy core; `threads: true` adds `threadCpuSeconds`, `[{id, cpuSeconds}]` for each live thread (OS thread ids), to see whether one thread holds a whole core

### Memory measurements

For `tc_get_health` leak graphs (see [Health counters](#health-counters)), skip snapshots without `privateBytes`; no private-memory measurement API is available on Web. In `tcApp.cpp`, skip a zero result; declare `void keyPressed(int key) override;` in `tcApp.h`, which includes `TrussC.h` and the usual `using namespace tc;`:
```cpp
void tcApp::keyPressed(int key) {
    if (auto bytes = getMemoryUsage()) {
        logNotice("Memory") << bytes;
    }
}
```

### Published status and alerts

Use ReadOnly permission to inspect app-published status; see [Enabling MCP Mode](#enabling-mcp-mode).

| Tool | Arguments | Description |
| --- | --- | --- |
| `tc_get_status` | (none) | App-published ops status (see [Publishing custom ops status](#publishing-custom-ops-status)): `{values: [{name, value, mode}], images: [names]}`. `mode` is `"status"` (show as-is) or `"graph"` (plot over time). Empty when the app publishes nothing |
| `tc_get_status_image` | `name`, `width`, `quality` (last two optional) | Fetch a process-wide app-published image registered via `mcp::statusImage()`, downscaled + JPEG-encoded exactly like `tc_get_screenshot`. Fetch by name without a `window` argument, including in multi-window apps; the getter runs on the main thread |
| `tc_get_alerts` | - | Consumes pending alerts (each alert is returned once); meant for a monitoring supervisor |

### Node tree inspection

Use ReadOnly permission and positive Window IDs from `tc_list_windows`; omit `window` only with exactly one open Window. See [Inspection Tools](#inspection-tools-readonly-except-public-health-and-control-profiler).

| Tool | Arguments | Description |
| --- | --- | --- |
| `tc_get_node_tree` | `window`, `id`, `depth`, `includeClasses` (all optional) | Dump the node tree (or a subtree) as JSON: per node `{type, name, id, members, derived, mods, children}`. Members are the `TC_REFLECT`ed values — rotation as Euler radians, derived rotationDeg as degrees, colors as `[r,g,b,a]` floats 0-1, Vec3 as `[x,y,z]`, enums as their label string. `mods` lists each attached Mod as `{type, members}`. `depth` defaults to 2 child levels; `0` returns only the root and `-1` removes the depth limit (~270 bytes/node — on large scenes, explore with `depth` + drill into subtrees by `id`; cut-off nodes carry a `childCount`). `includeClasses` is a boolean (default false); true adds `classes: [{type, instances, bases, inheritanceAvailable}]` for the entire selected subtree, independent of display depth. |
| `tc_get_selected_node` | `window` (optional) | The currently selected node (same shape, no children), or `null` |

### Observed runtime classes

For `tc_get_node_tree` class results (ReadOnly; see [Node tree inspection](#node-tree-inspection)):

The class list is an observed runtime view. It counts exact live dynamic types in
the selected subtree and recursively includes base types with zero instances.
Detached/deleted Nodes, Mods and other helper objects are outside this traversal.
Names match `ProfileClass.type` and tree `type`; hot reload generations merge by
full name, with the union of direct bases if a hierarchy changed. Call the C++
helper only on the main thread. Each alternative below belongs in `tcApp.cpp`; declare `void update() override;` in `tcApp.h`, which includes `TrussC.h` and the usual `using namespace tc;`:

```cpp
void tcApp::update() {
    for (const auto& c : getObservedClasses(*this)) {
        logNotice("Class") << c.type << " x" << c.instances;
    }
}
```

`bases` contains full names of direct bases, including virtual/private bases.
Itanium targets use runtime RTTI; MSVC/clang-cl and unknown RTTI kinds return
`inheritanceAvailable=false`, so an empty list then means unavailable. Check it:

```cpp
void tcApp::update() {
    for (const auto& c : getObservedClasses(*this)) {
        if (!c.inheritanceAvailable) {
            logNotice("Class") << c.type << " bases unavailable";
        }
    }
}
```

The TrussC Hub's STRUCTURE tab shows this tree together with class heat from the [sampling profiler](PROFILER.md).

### Profiler and log tools

The profiler requires Control, logs ReadOnly. See [Enabling MCP Mode](#enabling-mcp-mode).

| Tool | Arguments | Description |
| --- | --- | --- |
| `tc_get_profile` | — | Sampling profiler (Control); see [PROFILER.md](PROFILER.md). |
| `tc_get_logs` | `level`, `module`, `contains`, `context`, `last`, `since` (all optional) | Recent app logs, newest last. Minimum `level`: `error`, `warning`, `notice` (default), `verbose`; exact `module`; case-insensitive `contains` substring on module + message, without regex. `last` selects the newest matching lines (default 50, max 500); `context` adds lines before/after each match ignoring filters (default 0, max 20), merged without duplicates. `since` restricts all returned entries to `seq > since` |


### Hidden windows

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
    setWindowSizeLogical(400, 700);
    getWindow()->setFullscreen(true);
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
The permission level can be set before or after `tcx::imgui::setup()`.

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
    mcp::statusImage("entranceCam", [&] { return camPixels.clone(); });  // e.g. a webcam
}
```

- `mcp::status(name, getter)` — a string or number, displayed as-is
- `mcp::statusGraph(name, getter)` — a number that wants to be a time series
- `mcp::statusImage(name, getter)` — `Pixels` fetched on demand via
  `tc_get_status_image` (a webcam feed turns your installation's spare camera
  into a monitoring camera with this one line). `Pixels` cannot be copied, so
  a getter that keeps its own `Pixels` returns `clone()`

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

    // Register a mutating tool; exposure follows the current permission level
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
// tcApp.h
#include "TrussC.h"

using namespace tc;

class tcApp : public App {
public:
    void setup() override;
};
```

```cpp
// tcApp.cpp
#include "tcApp.h"

void tcApp::setup() {
    setLogLevel(LogLevel::Verbose);
}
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

### Screenshot crop

```json
{"width": 960, "format": "jpg", "quality": 45, "crop": [400, 300, 128, 128], "cropQuality": 80}
```

`tc_get_screenshot` accepts `crop: [x,y,w,h]` in window points with a top-left
origin, matching `tc_mouse_*` and the dimensions from `tc_list_windows`.
`dpiScale` converts points to framebuffer pixels. Fractional edges round outward
to cover the selected pixels. The region is clipped to the window; an empty
intersection returns an error, so move the region inside before retrying.
All four values must be finite numbers, and `w` and `h` must be positive.

The whole image still uses `width`. The crop always retains full framebuffer
resolution. `format` applies to both images. Optional integer `cropQuality` sets
only the crop JPEG quality (clamped to 1–100, ignored for PNG); when omitted,
the crop uses `quality`. The reply contains
four blocks in order: whole image, whole metadata, crop image, crop metadata.
Whole metadata contains `width`, `height`, `dpiScale`, `sourceWidth` and
`sourceHeight`, with or without `crop`. Source dimensions are the full framebuffer
pixel size of the captured frame, before scaling. A whole-image pixel maps to
a window point as `point = px * sourceWidth / width / dpiScale` (and likewise for y).
Crop metadata contains the clipped pixel `x`, `y`, `width`, `height`, plus
`sourceWidth`, `sourceHeight` (the full framebuffer) and `dpiScale`.
Both images come from one rendered frame.
Omitting `crop` keeps the existing two-block reply, including when alternating
between plain and cropped calls. The tool remains ReadOnly.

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
