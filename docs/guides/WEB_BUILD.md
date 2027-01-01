# Web Build (WebAssembly)

## 1. Requirements

A TrussC project can be built as a Web version that runs in the browser. The same source code is compiled
to WebAssembly (WASM) with [Emscripten](https://emscripten.org/), and drawn with **WebGPU** or, as a
fallback, **WebGL**.

This guide covers what you need to install, how to build and run from TrussC Hub or the terminal, and the
caveats of each platform.

---

### Emscripten

Web builds use the pinned Emscripten SDK (emsdk). You do not need to install it beforehand.
The first `trusscli build --web` or `trusscli run --web`, or a Web build in the Hub, asks before
downloading a missing SDK. The prompt shows the download size, approximate installed size (about 2 GB), and target
folder. Choose **Download** in the Hub or approve in the terminal; progress appears during installation,
and the build continues. **Cancel** returns the Hub to its normal state. Selecting WEB alone does not
prompt or show SDK status. For automation, approve with `trusscli build --web --yes`.

The SDK is shared at `~/.trussc/emsdk/<version>` (`%USERPROFILE%/.trussc/emsdk/<version>` on Windows).
`TRUSSC_CACHE_DIR` overrides the `.trussc` cache root; the root may be a symlink to another disk.
Environment selection takes precedence: a usable `EMSDK`, then an SDK found through `emcc` on `PATH`, then the pinned, completed SDK under an explicitly set `TRUSSC_CACHE_DIR`.
If none selects an SDK, the existing toolchain recorded in `build-web/CMakeCache.txt` keeps being used. With no cache record, an existing toolchain in the saved preset is used. A saved preset or the default home cache alone does not switch an already configured project.
If the recorded toolchain is missing, normal detection checks `EMSDK`, `PATH`, and the shared cache, then asks before downloading if needed. An empty or incomplete cache root does not select an SDK; an empty `TRUSSC_CACHE_DIR` value is an error.
A different resolved toolchain path switches both the project and shared core, prints the reason, and rebuilds the core (about 5–7 minutes on a small laptop). Alternating between environments that select different SDKs pays this cost on each switch. The next unchanged build keeps its incremental state; equivalent paths through a symlink do not trigger a switch.
SDK selection is a tool setting; there is no C++ API for it. After activating the desired SDK or setting `TRUSSC_CACHE_DIR`, build normally (the same selection rule applies to `--check-web`):

```bash
trusscli build --web
```

Linux needs `python3` on `PATH`; macOS and Windows use the SDK's bundled Python.
These are tool settings; there is no C++ API for installing or selecting the SDK.

Remove one cached version, or remove unused cached entries:

```bash
trusscli cache remove --emsdk <version>
trusscli cache autoremove
```

Japanese: [Web ビルドのセットアップ](WEB_BUILD_ja.md). Korean: [Web 빌드 설정](WEB_BUILD_ko.md).

### A browser

WebGPU needs a browser that supports it, such as a recent Chrome, Edge, Firefox, or Safari,
and an available GPU adapter. If WebGPU is missing or the adapter request fails, the page
shows a message explaining the requirement. To support these devices, build the project
with WebGL (see [Choose WebGPU or WebGL](#4-choose-webgpu-or-webgl)); this is a build setting,
with no C++ API to switch backends at runtime.

### Build tools

The Web preset uses Ninja on Windows and Unix Makefiles on macOS/Linux, matching the native presets.

- **Windows:** `trusscli` finds the Ninja bundled with Visual Studio; otherwise put `ninja` on `PATH`.
- **macOS / Linux:** `make` is used; nothing extra is needed.

---

## 2. Build and run from TrussC Hub

1. Open the project in the Hub and click the wrench.
2. Turn on **WEB**. The Hub writes a `web` preset. A missing SDK is installed only when you start
   a Web build and approve the download.
3. A **RUN Web (WebGPU)** button appears next to RUN (it reads **RUN Web (WebGL)** when WebGL is
   selected). Click it. The Hub builds the Web version and serves it on localhost.
4. The status card shows **Serving on** with the address. Open that address in the browser if it does
   not open by itself. **STOP** ends the server.

Notes:

- On macOS and Linux, the Hub reads `EMSDK` and `PATH` from your login shell when they are missing from
  its own environment, so an emsdk set up in your shell profile is found even when the Hub is started
  from the Finder or a launcher. On Windows the Hub uses the environment it was started with.
- The Monitor screen's HEALTH graphs, PROFILER and live classes are for native runs. The profiler is not
  available in Web builds.
- The Hub serves on localhost only. To open the app from another device, use `trusscli run --web --host`
  (below).

---

## 3. Build and run from the terminal

### SDK setup

The first Web build installs the pinned SDK after approval. If you prefer an existing SDK, activate
its `emsdk_env.sh`, `emsdk_env.bat`, or `emsdk_env.ps1` for your shell before starting `trusscli`.
No activation is needed for the shared cache.

### Enable the Web target

```bash
# Add the Web target to an existing project
trusscli update -p path/to/myProject --web

# Create a new project with the Web target
trusscli new ./apps/myApp --web

# Drop the Web target again
trusscli update -p path/to/myProject --no-web
```

`trusscli update --web` once is enough: later `update`, `addon add` and `addon remove` runs keep the Web
target and its backend. The setting is stored in the project's `CMakePresets.json`, which is gitignored,
so after a fresh clone you pass `--web` again. See [BUILD_SYSTEM.md › CLI Mode](BUILD_SYSTEM.md#cli-mode-automation) for target options.

### Build

```bash
trusscli build --web
```

The output goes to the project's `bin/` folder as `<project>.html` with its `.js` and `.wasm` files.
Build artifacts are in `build-web/`.

### Check API availability

`TC_PLATFORMS` lists the platforms an API supports; `TC_BACKENDS` lists its graphics backends.
For an app author, calling an API whose platform list omits `web`, or whose backend list omits
the selected WebGPU/WebGL2 backend, produces a warning at the call site in a Web build.
These annotations also supply the reference badges. Native builds do not emit these warnings.
The exact diagnostic text (with the declaration's list substituted) is:

```text
not available on Web (works on: macos, windows, linux)
not available with the WebGPU backend (works with: metal, d3d11, opengl, gles, vulkan, webgl2)
not available with the WebGL2 backend (works with: metal, d3d11, opengl, gles, vulkan, webgpu)
not available on Web without pthreads (works on: macos, windows, linux, android, ios)
```

An optional hint follows the closing parenthesis. Thread APIs warn in Web builds without pthreads.
Inside `tcApp::setup()`, guard native-only calls so the browser takes a supported path:

```cpp
#ifndef __EMSCRIPTEN__
tc::setWindowDecorated(false);
#endif
```

`trusscli build --web` repeats the app's warnings at the end as a de-duplicated **Web API warnings**
list with file, line, column, API name, and diagnostic. The original compiler warnings stay visible.

To check without building or linking either a native app or Web output:

```bash
trusscli build --check-web
```

The command configures the project's `web` preset in `build-web/`, prepares shader headers, then runs the compiler from its
`compile_commands.json` with `-fsyntax-only` on the app's own sources. Includes, defines, addons,
the saved Web backend, and `__EMSCRIPTEN__` branches match the Web build. SDK selection and any
installation approval work just like `--web`. Enable the Web target first with `trusscli update --web`
as above. It prints the same final warning list, or `No Web-unavailable API is used.` when there are
no findings. A successful syntax pass exits 0 even with findings; compiler errors are shown and
return a nonzero exit code. Use `--check-web` alone: combining it with `--web`, `--android`, or `--ios`
is an error. These are CLI settings; there is no C++ API for invoking the check.

### Run locally or on the LAN

`trusscli run --web` builds the Web project and starts a server on localhost.
Use `--host` to listen on all interfaces, or `--host <addr>` to listen on a
specific address. For a native run, `--host` prints a warning and is ignored.

```bash
trusscli run --web
trusscli run --web --host
trusscli run --web --host 127.0.0.1
```

The server uses emrun when available (port 6931), otherwise Python's HTTP server (`python3 -m
http.server`, port 8000). A `Network:` URL is printed for each up, non-loopback, non-link-local address
the server listens on, so with `--host` there is one line per network adapter.

emrun listens on IPv4 only, so with emrun installed an IPv6 `--host` value such as
`::1` fails to start. Pass an IPv4 address instead:

```bash
trusscli run --web --host 192.168.1.20
```

### Helper script

When the Web target is on, `trusscli` also writes a helper script into the project folder:
`build-web.command` (macOS), `build-web.bat` (Windows) or `build-web.sh` (Linux). It runs the SDK's
`emsdk_env` script when `EMSDK` is set, then configures and builds the `web` preset.

```bash
./build-web.command
```

The script only builds. To test the result, serve `bin/` yourself (the script prints the command) or use
`trusscli run --web`. `trusscli clean --all` removes these scripts together with the build folders.

### Raw CMake

```bash
# Requires Emscripten SDK to be set up
cmake --preset web
cmake --build --preset web --parallel
```

The `web` preset carries the Emscripten toolchain file, so `emcmake` is not needed.

### Build all examples for the Web

```bash
cd examples
./build_all.sh --web    # Native + Web build
```

---

## 4. Choose WebGPU or WebGL

WebGPU is the default. WebGL (WebGL 2, GLES3) is the fallback for browsers without WebGPU.

- **Hub:** with **WEB** on, the wrench menu shows **WebGPU** and **WebGL** below it. Choose one; the Hub
  updates the project.
- **CMake:** the choice is the `TC_WEB_BACKEND` cache variable of the `web` preset: `"WGPU"` (or unset)
  is WebGPU, `"GLES3"` is WebGL. Any other value is treated as GLES3, with a warning.

A raw override such as `cmake --preset web -DTC_WEB_BACKEND=GLES3` is temporary: the next managed
configure (`trusscli update`, the Hub) restores the saved project choice.

`trusscli` has no flag for the Web backend; choose it in the Hub, or use the raw CMake override.

---

## 5. What differs from a native build

- **Assets:** if `bin/data` exists and is not empty, it is preloaded into the Web build and available
  under `/data`. Everything in it is downloaded when the page loads, so keep it small.
- **Build type:** Web uses MinSizeRel (see [BUILD_SYSTEM.md › TrussC build types](BUILD_SYSTEM.md#trussc-build-types)).
- **Profiler:** not available on the Web.
- **Hot reload:** not available. A project with `TC_HOT_RELOAD` builds as a normal static app for the Web.
- **Graphics backend:** the Graphics setting of a native build (`TC_GFX_BACKEND`) does not apply. Web
  uses `TC_WEB_BACKEND` only.
- **Page template:** the HTML page comes from `core/platform/web/shell.html`. CMake configures
  its WebGPU requirement for the selected backend; WebGL builds do not show the WebGPU message.
- **Audio:** browsers require user activation before playback. The default page resumes audio on a
  key press, pointer press, click, or touch; keyboard-only sketches need no preliminary click.
  Start sound from an input callback, for example:

  ```cpp
  void tcApp::keyPressed(int key) { if (key == '1') beep(); }
  ```

---

### Networking

Browsers cannot open raw UDP or TCP sockets. Core `UdpSocket`, `TcpClient`, `TcpServer`, and OSC over UDP (`tcxOsc`) do not provide browser networking in the default build. Emscripten socket emulation requires a WebSocket relay, and TrussC configures none. Use `tcxWebSocket` for browser networking.

Add `tcxWebSocket` to `addons.make`, include `<tcxWebSocket.h>`, and replace the URL with your WebSocket server:

```cpp
// tcApp.h
tcx::websocket::Client ws_;

// tcApp.cpp
void tcApp::setup() {
    ws_.connect("wss://your-server.example/ws");
}
```

---

## 6. User files across visits

`getUserDataPath()` uses IndexedDB on Web. Saved files are restored before `setup()`
runs, then changes are saved with a short debounce and when the page is hidden or
left. Use it for small files such as settings and scores:

```cpp
class tcApp : public tc::App {
    void setup() override { tc::saveTextFile(tc::getUserDataPath("score.txt"), "42"); }
};
```

Storage is best effort: the browser or user can clear it, private windows start
empty, and quota or blocked storage can prevent saving. Failures log a warning;
the app continues with in-memory files. There is no API to guarantee browser
storage durability or to wait for a final save when closing a page. A failed or
stalled initial load starts empty for that visit and leaves the stored database
untouched. The startup wait is limited to 15 seconds; there is no file-size cap.
Large collections make synchronization slower, so keep settings and scores here
as in the example above.

Storage is separate per origin and app ID. The app ID is the hex-encoded CMake
project name, stable across rebuilds and page-path changes. Different project
names have separate folders and databases. Apps with the same project name on
the same origin share files (including concurrent-tab conflicts); give independent
apps different CMake project names. Renaming a project selects a new, empty store.
There is no C++ API to change this storage ID. Only `/userdata/<app-id>/` persists:
`getDataPath()` (preloaded `bin/data`), `getTempPath()`, and paths outside this mount
stay in memory. Overriding the user-data root outside this mount does not make it
persistent; use the default path as in the example above.

---

## 7. Troubleshooting

- **SDK download declined** — run `trusscli build --web` in a terminal and approve the download, or use `--yes`. To use your own SDK, activate it in the terminal
  (see above), or add it to your shell profile so the Hub can find it.
- **`cmake --build --preset web` fails with "build-web is not a directory"** — the Web preset has not
  been configured. Run `trusscli update --web` (or turn on WEB in the Hub), then `trusscli build --web`.
- **The page says the app needs WebGPU** — WebGPU is missing or no adapter is available.
  Use a supported browser with WebGPU available on the device, or build the project with
  WebGL in the Hub. There is no C++ API to change the backend at runtime.
- **Opening `bin/<project>.html` directly from the file manager does not work** — serve it over HTTP
  with `trusscli run --web`.
- **`--host ::1` fails** — emrun is IPv4 only; pass an IPv4 address.
