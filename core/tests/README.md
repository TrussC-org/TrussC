# core/tests

Headless **behavioral regression tests** for the TrussC core. Each test's
entry (`TC_CORE_TEST_MAIN`, see below) returns non-zero on failure. CI builds and runs every `core/tests/*/`
here (`build_all.py --core-tests-only`), except tests marked `daily-only`;
a non-zero exit fails the job. This is
the same convention bundled addons use (`addons/*/tests/`).

This is the *behavioral* tier — it complements, and does not replace, the
**build canaries** in `examples/tests/` (e.g. `AllFeaturesExample`), which prove
the API still compiles/links/instantiates but do not assert runtime behavior.

`mcpAnalyzeImage/` also tests `tc_get_stencil`: headless tool schema and target errors,
then `allCoreTests mcpAnalyzeImage --gpu-check` checks an owned Fbo containing
all 256 stencil values, PNG bytes and orientation, nearest-neighbor preview,
name/index lookup, a moved/deleted source, and MSAA rejection. An optional final
argument names an evidence directory for the returned PNG enlarged with nearest sampling.

## What belongs here

`systemAppearance/exit-test.py` compiles the production appearance implementation
with counted native watcher seams and a mutex that destroys its pthread backing.
Run `tcbuild.sh python3 core/tests/systemAppearance/exit-test.py` on Linux to check
both exit-hook registration orders, explicit stop/restart, and query-only startup
under `std::exit` and normal return. This exposes the static-destruction bug that
Linux libstdc++'s trivial recursive-mutex destructor otherwise masks; it does not
exercise AppKit or KVO.

`windowState` also has a production-linked hidden-resize reentry probe. After
building `allCoreTests`, run `tcbuild.sh python3 core/tests/windowState/review-test`
from the repository root. It uses the build's compilation database and library;
`TC_WINDOW_REVIEW_BUILD` can select a private EGL build directory. The Linux
event bridge and all three desktop tick bodies are extracted without changing
their control flow. The same probe calls the actual addressed event/frame entries
and Linux event/tick entries for nested newer sizes, interrupted typed delivery,
one retry per tick under persistent failure, argument-edit collisions and
deduplication in both coordinate modes. Shared assertions also run in the
aggregate `windowState` test. `tcbuild.sh python3 core/tests/windowState/size-mutations`
requires runtime assertion failures when premature claiming or reentrant outer
claim overwrite is restored. Win32/macOS extraction does not imply an SDK/device run.
`.github/scripts/tests/test_window_lifecycle_regressions.py` separately exercises the
macOS rejected-binding interval and Android resume/focus frame-entry ordering.

- A test guards **one invariant or one fixed bug** — a contract a future refactor
  could silently break while still compiling. Not "exercise the API for coverage"
  (that's what `AllFeaturesExample` is for).
- **Fast and headless** — no window/GPU. Use plain `main()` for pure-logic checks,
  or `runHeadlessApp<App>()` when you need a realistic `setup()`/`update()` runtime
  (it runs the per-frame `internal::drainMainThreadQueue()`, so `runOnMainThread` works).
- **Assertion-based**, clear names, exit code = pass/fail.

## Two test shapes

1. **trusscli project tests** (default) — a `src/` dir; built via `trusscli` and
   linked against libTrussC. `threadSafety/` is one. In CI they are compiled
   into **one app**, `allCoreTests/` (see below), unless the dir has an
   `own-binary` marker.
2. **Standalone CMake unit tests** — a committed `CMakeLists.txt` with source at
   the dir root (no `src/`); built with plain `cmake`, **not** linked against
   libTrussC. Use this when a test must compile a library directly with options
   that would clash with the copy already baked into libTrussC — e.g. driving
   `sokol_gl` on `SOKOL_DUMMY_BACKEND` (no GPU) to assert GPU-resource
   accounting. `build_all.py` tells the two apart by the committed `CMakeLists.txt`
   + absence of `src/`, and runs both under `--core-tests-only`.

## Reading the output

`build_all.py --core-tests-only` prints a short screen by default: a dot line
while it builds and runs, `FAIL` lines with their details, and a count per set
(`allCoreTests: 141/141 passed`). The last line starts with `Done:` or `Failed:`.
`ERROR:`, `WARNING:` and `FAIL:` lines with counts follow it, only when they are
not zero. `PASS` lines are not printed; tests print what they print, and
`build_all.py` does the filtering.

The full output of each test (and of each build) is in `build-logs/` at the
repository root, one file per test (`build-logs/core/tests/<name>.log`),
overwritten on each run. A test that crashes, times out or exits non-zero
without a `FAIL` line prints the last lines of its output and the path of its
log. `--verbose` prints every line on screen; CI uses it, so CI logs stay full.

## One app for all tests (`allCoreTests/`)

Building every test as its own project took most of the CI time, so
`build_all.py --core-tests-only` builds `core/tests/allCoreTests/` **once**:
its `local.cmake` compiles every `core/tests/<name>/src` that has a
`main.cpp` and no `own-binary` marker into it. Each test still **runs in its
own process** (`allCoreTests <name>`, cwd = the test's own dir), so
process-wide state (Logger, AudioEngine, MCP server, signal handlers, atexit,
the app runtime) is never shared between tests. Every test also still builds
alone, exactly as before.

### Adding a test

1. Make `core/tests/<name>/src/main.cpp` (copy a small one such as
   `clipSpace/`, with its `addons.make` and `.gitignore`).
2. Include the entry header and keep everything after the includes and
   `using`s in an anonymous namespace, so names like `Probe` or `HeadlessApp`
   never collide with another test's in the one app:

   ```cpp
   #include <TrussC.h>
   #include "../../common/tcCoreTest.h"

   using namespace std;
   using namespace tc;

   namespace {
   // helpers, globals, App classes ...
   } // namespace

   TC_CORE_TEST_MAIN() {          // or TC_CORE_TEST_MAIN(int argc, char** argv)
       ...
       return g_fail ? 1 : 0;
   }
   ```

   Built alone, `TC_CORE_TEST_MAIN(...)` is `int main(...)`. In
   `allCoreTests` it registers the entry under the dir name; argv[0] is kept
   and the test name removed, so `argc`/`argv` are the same either way.
3. Keep namespace-scope objects inert: their constructors and destructors run
   in **every** test's process of `allCoreTests`. No TrussC calls (Logger,
   clock, Window, MCP, sockets, threads) at static init or exit; put such an
   object in the entry as a function-local `static` (see `onceGate/`).
4. Helpers shared through `core/tests/common/` headers go in namespace `tcCoreTest`.

Use an **`own-binary`** marker file (one line saying why) instead when the
test cannot share an executable: it replaces or interposes a library
function for the whole binary (`operator new`, `fclose`, `write`, `ioctl`,
`pthread_create`), needs a special project shape (hot reload host/guest),
or needs an addon. Such a test is built and run alone, as before. Today:
`audioDiagnostics`, `dataPathLoads`, `headlessConsole`, `hotReloadLifecycle`,
`serialBaudRate`, `serialHangup`, `tcpServerClients`.

### Running tests locally

```sh
tools/trusscli/bin/trusscli update -p core/tests/allCoreTests --tc-root "$PWD" --ide cmake
cd core/tests/allCoreTests
cmake -S . -B build-linux -DCMAKE_BUILD_TYPE=Release && cmake --build build-linux -j
./bin/allCoreTests --list                 # registered tests, one per line
cd ../clipSpace && ../allCoreTests/bin/allCoreTests clipSpace   # run one
```

(On macOS the binary is `bin/allCoreTests.app/Contents/MacOS/allCoreTests`.)
Arguments after the name go to the test, e.g. `allCoreTests fontSfntCheck
--dump font.ttf`. An unknown name prints the usage and exits 2. Build it in
Release: `entryStacks` and `scopedStack` skip in a debug build.

The batch runner prints each test process's wall time and a summary sorted
from slowest to fastest, across combined, own-binary and standalone unit
tests. Build time is excluded; timing is informational, never a pass/fail
threshold.

A `daily-only` marker file in `core/tests/<name>/` skips that test's run on
PRs. `build_all.py --core-tests-only --include-daily` includes it in the
daily workflow. This applies to both test shapes and web runs. Combined
daily-only tests remain compiled into `allCoreTests`; its full `--list` is
checked against every combined test directory before runs are selected, so
an unregistered test still fails the sweep. Do not comment out or delete
tests to reduce run time. Which tests move to daily-only requires an owner
Decision after reviewing measured times.

### AddressSanitizer sweep (Linux)

The **Weekly ASan + LSan** workflow (`.github/workflows/weekly-asan-lsan.yml`)
runs this sweep on Linux with gcc every Sunday at 06:23 UTC, independently of
PR CI. To run it by hand, open **Actions → Weekly ASan + LSan → Run workflow**
and select the branch. Sanitizer errors fail the run; failed runs retain the
full sweep and per-test logs in the `weekly-asan-lsan-logs` artifact for 14 days.

From the repository root, with fresh build directories (CMake caches these
flags on its first configure):

```sh
CC=gcc CXX=g++ \
CFLAGS='-fsanitize=address -fno-omit-frame-pointer -g' \
CXXFLAGS='-fsanitize=address -fno-omit-frame-pointer -g' \
LDFLAGS='-fsanitize=address' \
LSAN_OPTIONS="suppressions=$PWD/core/tests/lsan.supp" \
  python3 examples/build_all.py --core-tests-only --include-daily
```

Keep symbolization enabled and a symbolizer available so the named LSan
suppression can match. `lsan.supp` covers fontconfig's retained cache and
the deliberately retained reconnect clients; other leaks remain errors.
Use fresh build directories or explicitly reset the cached compiler and
linker flags when switching back to a normal build.

### Also on web (`web-test` marker)

A core test that also has a `web-test` file in its dir is built for
WebAssembly too and run under **node** (`build_all.py --web-only
--core-tests-only`; in CI, the daily run's `sweep-web` job, not the per-PR
lane). Use it when the invariant lives in
web-only code (`#ifdef __EMSCRIPTEN__`), which the web example builds only ever
compile. The test is the regular web app build (Emscripten's default
environment includes node), so it must not touch the canvas / GPU: plain
`main()` and no drawing. The web run builds each marked test alone (not
through `allCoreTests`). It still runs natively under `--core-tests-only`, so
give the native side something real to check (or an explicit skip).
Locally: source `emsdk_env.sh` first (for `emcmake` and `EMSDK_NODE`).
Standalone CMake tests use their own CMake project and run
`build-web/<name>.js` under Node, without linking libTrussC.

### Display modes (`display-test` marker, daily Linux only)

After the normal core build, daily CI runs every `core/tests/*/display-test`
under Xvfb with Mesa software GL. PR CI does not run these modes. Each marker
line is one process invocation, with shell-style quoting and `#` comments,
but no shell expansion. The token `{test}` expands to the test executable
(plus its name for `allCoreTests`); the working directory is the test's own
directory. For example:

```text
{test} --gpu-check
```

Use multiple lines for multiple modes. A line may prefix `{test}` with a
launcher or test-local fixture helper (see `startupExit` and
`videoPlayerError`). Keep arguments and any Mesa-specific skip reason next
to the test, never in the workflow. To hold a mode back, prefix its line
with `skip "<reason>"` (for example `skip "#707: no audio device on the
runner" {test} --gpu-check`): it is not run, but it is listed as `SKIP` with
the reason and counted in the summary, and it never fails the sweep. Interactive modes must have an automated
equivalent that exits (`hotReloadLifecycle --reload-check`, for example).
Missing binaries, nonzero exits and hangs fail the sweep; later modes still
run. The 600-second per-process timeout only stops hangs. Printed wall times
are informational.

After building the core tests, run the same step locally on Linux with:

```sh
LIBGL_ALWAYS_SOFTWARE=1 \
  __EGL_VENDOR_LIBRARY_FILENAMES=/usr/share/glvnd/egl_vendor.d/50_mesa.json \
  xvfb-run -a -s '-screen 0 1280x1024x24' \
  python3 .github/scripts/run_core_display_tests.py
```

`windowCreationSize --display [pixels|logical] [width height]` defaults to
pixels and 1001×667. Device runners should choose a size whose native pixels
fit the usable desktop area (logical sizes are multiplied by the DPI scale).
On Linux X11, fit is decided from the requested native size, independently of
creation snapshots. Oversized requests skip the App creation-size and fullscreen
size-preservation checks because a window manager may constrain the first map.
Main's request-to-creation and agreement checks also skip a positive, non-growing
shrink already present before App setup; secondary's pre-tick creation check stays
strict. Growth fails. Later explicit-resize checks still run, with resize-back
compared against the requested size rather than a constrained main snapshot.
Fitting requests run every check strictly, without SKIPs.
On X11 without a window manager, fullscreen requests remain unconfirmed. The
probe requires `isFullscreen() == false`, no fullscreen Notices, and successful
geometry changes on both windows. With a window manager, fullscreen geometry
checks wait for confirmed entry, and size-restoration checks wait for exit.

## Keep it curated (avoid rot)

- Default workflow: **when you fix a bug, add the regression test that would have
  caught it.**
- **Delete a test when its invariant becomes obsolete** (feature removed, contract
  intentionally changed). A stale suite is worse than a small one.

## Tests

- `msaaResolveScissor/` — #861: whole-attachment resolve after a 1x1-scissored
  final draw, at samples 1/4 with and without mips. Checks every RGBA pixel,
  copyTo under a parent scissor, an empty clipped CLEAR pass, and clipping in
  the following pass. Run with `--gpu-check` on GLCORE and GLES3.
- `mcpAdmissionConstruction/` — large screenshot save/image analysis and allocation-error reply checks, including numeric/string request IDs, PNG roundtrips, deferred payload lifetime and bounded HTTP framing reads. The GPU-free framebuffer seam uses an addressed Window.
- `asyncLoads/` — small resource-load smoke test and worker-to-main exit request.
- `captureSubmission/` — five asynchronous screenshots of a presented frame, writer queue and shutdown disposition.
- `asyncScreenshotMic/` — microphone startup, permission and owning-worker teardown checks, and the `MicInput` device lifecycle (#415: a stop the backend reports clears `isConnected()` and fires `onDisconnect` once on the main thread; `close()`, `setup()`, the destructor and a loss that was reopened first do not); Web screenshot smoke coverage lives in `asyncScreenshotMicWeb/`.

- `webDropSize/` — Web dropped-file size and reader limits. The Web build
  exercises the complete application header with mock FileReaders under Node;
  native builds compile the unchanged Web C entry points with a browser-size
  stub for sanitizer coverage. Metadata-only files cover sizes above 4 GiB,
  the 256 MiB content bound, and four concurrent readers without allocating
  large buffers. Checks successful reads, error/abort/exception slot release,
  single completion, warning counts, and both size getters. The Web lifecycle
  case quits with four reads pending, verifies cancellation before cleanup,
  reinitializes, and completes a new fetch while retained old handlers remain
  inert and cannot change the new run's count. Run the Web build
  with `emcmake cmake -S core/tests/webDropSize -B /tmp/webDropSize`,
  `cmake --build /tmp/webDropSize`, then `node /tmp/webDropSize/webDropSize.js`.
- `hotReloadDiagnostics/` — Windows-only stdout/stderr build capture and failed exit code. Failed Windows guest builds emit one fixed visibility reminder; there is no diagnostic classifier.
- `shaderBindingSlots/` — headless Shader/FullscreenShader slot limits (#362):
  rejected view/image slots leave pending bindings and the image cache unchanged;
  every valid view slot binds, but only supported sampler slots are written.
  Checks the entire bindings object and surrounding guards
  with zero and nonzero sentinels. Uniform slots retain their bytes or
  are rejected before copying; repeated invalid calls warn only once.
- `shaderStreamOverflow/` — dummy-backend custom Shader stream accounting and
  replay (#271): in-frame vertex/index buffer growth,
  32-bit relative indices, multiple passes, and captured-resource lifetime.
  Standalone CMake unit test with a plain `int main()`; run in Debug and Release.
- `shaderStreamDraws/` — custom Shader and FullscreenShader index formats.
  `allCoreTests shaderStreamDraws --gpu-check` (native display required)
  also reads FBO pixels for a 70002-vertex draw and 12000 rectangles over two
  passes, checks the growth notice, and exercises Shader moves/clear with
  a pending swapchain draw. It also checks that an invalid binding skips the
  draw and a corrected binding recovers without reapplying the pipeline (#1644).
  `--sampler-slots-check` draws 14 distinct solid textures with separate samplers
  at slots 0–13 and checks each stripe's RGBA pixels. `--samplerless-check`
  uses `setTexture(0, view, sg_sampler{})` and verifies texelFetch output on
  Metal, D3D11 and WebGPU; GL/GLES prints `SKIP samplerless: GL requires a sampler`.
  Both new modes are in `display-test`. WebGPU uses a test-local asynchronous
  readback; the older stream `--gpu-check` still skips there. Browser builds
  accept `?mode=--sampler-slots-check` or `?mode=--samplerless-check`.
  Android NativeActivity has no argv route, so the standalone app runs the
  slot check by default and logs the samplerless SKIP to logcat's TrussC tag.
  On Linux, run with an explicitly numbered private Xvfb display.
- `indexBufferDraw/` — `IndexBuffer` and `Shader::drawVertices(IndexBuffer, n)` (#1884).
  Headless: an empty buffer, allocation refused without a GPU (one warning),
  empty vectors refused, moves, and an unallocated draw that warns once and does
  nothing. `allCoreTests indexBufferDraw --gpu-check` (in `display-test`) allocates
  UInt16/UInt32 buffers, checks counts, clear, re-allocation and moves, then draws
  an instanced 8x6-quad grid into an Fbo through the default, own-blend, scoped and
  FullscreenShader paths. Each indexed draw must record the matching pipeline index
  type and read back exactly the pixels of the equivalent non-indexed draw (UInt32
  indices carry +65536). A buffer cleared after recording still draws.
- `stringPatterns/` — empty substring patterns count as zero or leave the
  input unchanged (#405); replacements are left-to-right and nonoverlapping,
  including the internal timestamp helper. Covers deletion, growth, and many
  CRLF replacements without timing thresholds.
- `threadSafety/` — main-thread affinity: `runOnMainThread` defers + delivers on
  the main thread, `Event` `Deliver::Main` marshals worker-fired notifies onto the
  main thread, and `Node::destroy()` is safe from any thread. Each frame's drain
  runs only what was queued when it started, in order and nothing dropped, so
  frames keep starting while a worker keeps the queue non-empty (#397); the
  count is the one `tc_get_health` reports (`ThreadChannel::receiveAll`).
- `threadChannelClosed/` — `ThreadChannel::isClosed()` synchronizes with
  concurrent `close()` calls (#565); closed state is permanent. Also run this
  focused test under ThreadSanitizer to detect races that values alone cannot
  reveal.
- `threadLifecycle/` — destroying a `tc::Thread` never calls `std::terminate`
  (#257): not after its worker returned on its own, not after only
  `stopThread()`, not right after `startThread()` (the worker skips
  `threadedFunction()` instead of calling the pure virtual), not after a
  restart, and, for a subclass that does not wait, not on its own worker:
  from its `threadedFunction()` (the base destructor detaches instead of
  joining itself, and the worker writes nothing to the freed object) or at
  worker exit when a `thread_local` `shared_ptr` on the worker was its last
  owner. A subclass that
  calls `waitForThread()` in its own destructor never has `threadedFunction()`
  running after its members are gone, and the base destructor logs exactly one
  warning when the subclass did not wait, including after only `stopThread()`
  and right after `startThread()` (also when the worker skipped
  `threadedFunction()`). Not covered: a waiting subclass destroyed on its own worker,
  from its `threadedFunction()` or by a `thread_local` owner at thread exit (it
  still terminates, see the "Destruction" notes in `tcThread.h`), and a
  destruction at the very moment the worker calls `threadedFunction()`.
- `loggerThreadSafety/` — the Logger is safe to call from any thread, and
  sokol's messages go through it (#265). Threads logging at once while
  another thread switches the file (`setLogFile()`) and toggles the levels
  leave every line whole and exactly once, in the file and on the console;
  `setLogFile()` / `closeFile()` toggled under load tear or duplicate
  nothing, and nothing is written after `closeFile()` returns; an `onLog`
  listener that logs again, itself or through a thread it waits for, does
  not deadlock. The sokol bridge (`internal::sokolLog`) maps panic / error /
  warning / info to Fatal / Error / Warning / Verbose, with the tag as the
  module and `id:<item> line:<line>` when sokol passes no message. Each
  output has its own level (#311): console, file and system default to
  Notice, `setLogLevel()` overwrites all three and a later per-output call
  wins; the file and the console filter by their own level while `onLog`
  listeners get every line. POSIX
  only, each in a forked child: a panic reaches the log file and still
  aborts through `slog_func`; a panic while another thread holds the
  Logger's lock does not wait for it (the line goes to stderr); and on
  Linux, with no X display and `TRUSSC_LOG_FILE` set, `runApp()`'s
  `XOpenDisplay()` failure lands in that file.
- `onceGate/` — the warn-once gate `OnceGate` (#308): `isFirstTime()` is
  true the first time and false afterwards, per gate object (a `static` per
  call site, a member per object); with an interval it is true again once the
  interval has passed since the last true, not before (0, below 0 or NaN
  means once); many threads calling one gate get exactly one true between
  them; and a `static` gate works from a static destructor at exit. It is
  checked at compile time to be trivially destructible, not copyable or
  movable, and `constinit`-constructible.
- `pbrLightLimits/` — the PBR light limits (#333): `addLight()` registers up
  to 8 lights per window and logs one warning for lights past that, however
  many; re-adding a registered light on a full list is silent. The pure
  `internal::selectPbrSpecialLightSlots()` gives the single projector slot to
  the first Spot light with a projection texture and the single IES slot to
  the first light with a profile (among the first 8), and flags a further
  projector or IES light that gets no slot (the PBR draw warns once from it).
- `meshGpuDirty/` — the `Mesh` data revision that decides GPU re-uploads
  (#267): every mutator (`clear()` / `clearXxx()`, `add*`, `setNormal`,
  `translate` / `rotateX/Y/Z` / `scale` / `transform`, `append`, `setMode`),
  every non-const getter and `markGpuDirty()` change `getDataRevision()`,
  also for a `clear()` followed by re-adding the same vertex count; const
  getters and other const reads leave it unchanged. Uses `TC_CORE_TEST_MAIN`
  in allCoreTests; the default run is headless. With `--gpu-check`, FBO
  readback checks Points rebuilds/colors/translations and PBR rotations and
  vertex edits, plus independent buffer caching and move assignment.
- `xml/` — XML serialization and query behavior across pugixml updates:
  empty text uses an empty element tag, explicit paired-tag formatting works,
  text and attributes round-trip, XPath selects numeric attributes, and invalid
  or empty documents report failure. Headless, in `allCoreTests`.
- `dataPathWrites/` — the core file writers share one path rule (#356):
  `setLogFile`, `FileWriter::open` (also in append mode), `saveTextFile`,
  `appendToFile`, `saveJsonFile`, `Xml::save` and `Pixels::save` resolve a
  relative path against `getDataPath()` (not the working directory, which the
  test moves elsewhere), use an absolute path as given, create a missing
  parent folder, and log an Error and return false when that folder cannot be
  created (a regular file in the way; on POSIX, unless root, a read-only
  folder). UTF-8 folder and file names land on disk by their real names. For
  `setLogFile`, `getLogFilePath()` is the resolved absolute path, and a failed
  call (folder or open failure) keeps the current log file open, with the
  error line and later lines in it.
- `userDataPath/` — where the app writes (#433): `getUserDataPath()` and
  `getTempPath()` are the OS per-user folders, created on first use (Linux:
  `$XDG_DATA_HOME` / `$HOME` and `$TMPDIR` overrides; Windows:
  `%LOCALAPPDATA%` / `%TMP%`; macOS: the parent folders);
  `setUserDataPathRoot()` fixes the folder (absolute or relative to the
  executable); with a simulated app bundle every core writer refuses a path
  inside it (relative, absolute, or a user data root inside it) with one Error
  naming the file and `getUserDataPath()`, and creates nothing; on macOS the
  first relative write into the data folder outside a bundle logs one Notice.
- `dataPathLoads/` — the loaders share the same path rule (#273):
  `Pixels::load` / `loadHDR`, `Sound::load` / `loadStream` and tcxLut's
  `tcx::lut::Lut3D::load` resolve a relative path against `getDataPath()` with no
  working-directory fallback (the test moves the CWD elsewhere; a file only
  there is not found), `Pixels::save("a.png")` then `Pixels::load("a.png")`
  round-trips, and a UTF-8 WAV name loads. `getDataPath()` called from two
  threads at once, before anything else, agrees with the main thread. `tcx::lut::Lut3D`
  is checked up to its `.cube` parse; `Font::load` needs a GPU and is not run.
  The data-root base is normalized without changing filename components
  (including `symlink/..`), and absolute inputs pass through unchanged (#365 P2).
- `fboWindowContext/` — Fbo::end() in a secondary window returns sokol_gl to
  that window's own context (#653). Draws 2D, an Fbo pass, then 2D in both
  windows and reads each back: both shapes are present and nothing leaks into
  the main window. The default run is a skip; `allCoreTests fboWindowContext
  --gpu-check` needs a display (Linux/Xvfb, macOS Debug).
- `fileSave/` — the save helpers report write errors (#274): `saveJsonFile`
  serializes before it opens the file, so a string that is not valid UTF-8
  returns false, logs an error and leaves the saved `{"a":1}` loadable, and it
  writes `dump()`'s bytes as they are (no CR). On Linux, `saveTextFile`,
  `appendToFile`, `saveJsonFile` and `Pixels::save` to `/dev/full` return false
  and log an error; the normal saves (PNG / JPEG / BMP included) still return
  true with the expected bytes.
- `audioHealth/` — audio health diagnostics (#302) on miniaudio's null
  backend: counts silent output frames after a stream starts, excludes startup,
  pauses, pending seeks, refill waits after applied seeks and normal ends; reports stalled callbacks with zero
  meters and voice levels; counts stream decoder reopen failures on live re-init
  separately from dropped plays. Checks MCP fields, main-thread underrun/stall
  warnings, and immediate per-voice migration warnings with no pump/exit duplicates.
  Uses callback gates and condition-based waits.
- `audioDefaultDevice/` — default-device reporting (#303), the init failure state (#476), and the `AudioEngine` device lifecycle (#415) on the Null backend: a device stopped behind the engine's back (the backend's own stop notification, from another thread) clears `isConnected()` at once and fires `onDisconnect` once, on the main thread; `setup()` is `init()` (default device, last rate and channels) and `setup(settings)` is `init(settings)`; `close()`, `shutdown()`, a live re-init and a failed `setup()` fire nothing; a loss reopened or closed before its delivery is dropped.
- `micInput/` — Sound playback advances across repeated MicInput start/stop
  cycles on the Null backend (#696). Capture works without initializing
  playback and its callbacks continue through engine sample-rate re-init,
  shutdown/restart, and backend replacement. iOS session behavior and passive
  system-volume reads still require the iPhone checks.
- `audioDiagnostics/` — a play the AudioEngine refuses is never silent (#231):
  `Sound::play()` returns false for every drop reason, drops are counted and
  reach the TrussC logger (rate limited, and only from the main thread — an
  off-main drop is counted and reported by `runHeadlessApp`'s own frame pump;
  its exit flush and `AudioEngine::shutdown()` log what the rate limit held
  back), the audio thread's meters (peak / RMS / clipped samples / each
  playing sound's level / CPU usage) work and shutdown clears them, a reused `SoundBuffer`'s
  `getPath()` follows its last fill (memory / PCM / generated fills clear it),
  and `tc_get_audio_state` reports it all, the microphone included. Runs on
  miniaudio's null backend (`AudioSettings::backend = AudioBackend::Null`), so no
  sound card is needed. A `.ogg` file that is not Ogg Vorbis fails with
  `DecodeFailed` and is closed once (counted on Linux by `src/fcloseProbe.cpp`).
  A missing `.wav` / `.ogg` / stream / image, and on Linux, macOS and
  Windows a missing `.m4a` / video (`VideoPlayer::load()`), fails with
  `FileNotFound` and logs one Error naming the path (#359).
  `SoundBuffer::mixFrom()` counts its offset in frames and refuses (logs)
  channel mismatches and ends past what a buffer holds. Decoders size buffers
  from what decodes: a FLAC or Ogg Vorbis stream (`src/vorbisTone.cpp`) whose
  stated length is larger than its data, or unknown for Vorbis, loads what it
  holds with no allocation sized from the stated length (the largest request
  is recorded by `src/allocProbe.cpp`), and growth past the first reservation
  lands on a correctly stated length. A voice on a buffer with no frames
  stops at its first mix. A file reached through `<dir>/..` is reported as
  given, the same string in `getPath()`, the drop warning, `getPlayingSounds()`
  and the tool (#365); `getBufferSize()` and the tool's `requestedBufferSize`
  are the requested size, while `AudioDeviceChangedArgs::bufferSize` is the
  period the device runs with (also with the default request 0).
- `soundVoiceLifetime/` — a `Sound` plays only while it, or a copy of it, is
  alive (#281), on the real `AudioEngine` over miniaudio's null backend:
  `maxPolyphony + 8` scoped looping Sounds each play and a new Sound plays
  afterwards, a scoped copy does not stop the original, a scoped one-shot
  stops when its scope ends, copy / move assignment release the old voice (a
  move keeps the moved voice playing), a paused voice is released too, and a
  streamed voice closes its file on `stop()` and when its last handle goes
  away (checked through `/proc/self/fd` on Linux).
  With no cap (`maxPolyphony` 0, the default) 100, then 200, `Sound`s play at
  once and all are mixed, nothing is dropped, and released slots are reused;
  a cap set again by re-init (also lower than the voices already playing) is enforced, and released slots are reused.
- `streamSeekRepeat/` — daily-only repetition of the exhausted non-looping
  stream's pending seek to frame 0 (#582), 50 times on the null audio backend.
  It checks that target audio returns after the worker stall is released.
  Failures here and in `streamSeek/` report the voice's playing state and
  position, seek request/served/published/applied sequences, end-of-stream
  and decoder-end flags, and worker pass count.
- `streamSeek/` — a streamed `Sound` seeks for real and a stream it cannot
  read ends (#280), on the real `AudioEngine` over miniaudio's null backend,
  measured on `audioOut` with files of DC levels: `setPosition()` moves the
  audio (the level ~200 ms later is the target's), `getPosition()` reports
  the target from the call on and never the old position, a paused stream
  reports the target at once while the voice itself does not move, and
  resumes from it, and of several seeks the last wins (also while paused).
  While a seek is pending (the worker held back by
  `internal::setStreamFaultForTests(Stalls)`) no block after the call holds
  the old position's audio, and a non-looping stream does not end at the old
  data's end; a seek after an underrun at speed 10 keeps the ring bounded, so
  another stream is still refilled; after a re-init at another rate
  `getPosition()` carries over and `setPosition()` lands at the target; eager
  sounds seek at once. `loadStream()` rejects a file with no frames
  (`DecodeFailed`) and accepts a FLAC whose length is unknown (STREAMINFO
  total 0), which plays to its end and ignores `setPosition()` with one
  warning. A looping stream whose file was emptied after loading ends with
  one error log while another stream keeps being refilled; a decoder read
  error, a failed loop seek and a failed seek request each end the stream
  with one error log: a non-looping voice ends, a looping one stays playing
  but silent (#448) and `setPosition()` makes it play again. The frames a
  failing read still returned are played before the voice ends. An MP3
  stream's decoder gets a seek table (one point per second, at most 1024),
  also after a re-init; `setPosition(getDuration())` on an ~18 minute MP3,
  whose float duration is past the last frame, loops instead of failing. An
  ended voice's position (and pending seek) carries over a re-init. A
  watchdog turns a StreamWorker that never comes back into a FAIL.
  An `AudioEngine::init()` that can't open the output device (forced with
  more channels than miniaudio accepts) returns false, logs one error through
  the logger that names the requested device, and a later `init()` succeeds
  (#279). An `init()` on the null backend the test requested logs no
  "no usable audio backend" warning (that warning is for a fallback to it).
- `streamWorkerIdle/` — the StreamWorker sleeps while no stream needs it
  (#447), on the real `AudioEngine` over miniaudio's null backend: with a
  stream that has played to its end (its voice still held), and with one
  stream playing, the process CPU time over ~1 s (`getrusage` /
  `GetProcessTimes`, the main thread asleep) stays under a quarter of one
  core (the worker used to spin a whole core); while it plays, every
  `audioOut` block holds the file's full DC level (no gap), also at speed 10;
  and every seek on a playing stream reaches the output callback (mean and
  maximum latency are printed, with no latency threshold assertion).
  With no stream playing the worker polls every 50 ms, not 5 ms (#550): its
  passes over ~1 s (`internal::streamWorkerPassesForTests()`) stay under 60,
  and a stream resumed after such an idle pause plays without a gap.
- `eventRemovalDuringNotify/` — a `notify()` pass whose listener list changes
  (#256, #107), for `Event<T>` and `Event<void>`: a listener that an earlier
  one disconnects or destroys is not called in that pass, `clear()` stops the
  rest of the pass, a listener that removes itself does not stop the later
  ones, and a listener added during a pass starts from the next one. Includes
  the `Tween` shape: objects in a vector listen with `[this]` and re-listen in
  their move constructor; growing the vector inside the pass sends no call to
  a moved-from object.
- `audioListenerTeardown/` — nothing on the audio thread reaches an object
  after its owner let it go (#256), on the real `AudioEngine` over miniaudio's
  null backend: `AudioEngine::waitForAudioCallbacks()` waits for an `audioOut`
  pass in flight, returns at once with no audio running and from inside a
  listener, and gives up (warning, `false`) on a listener stuck for a second;
  an App torn down by `runHeadlessApp` while its `audioOut()` runs keeps the
  hook through `cleanup()`, then its destructor neither starts during
  `audioOut()` nor sees it called afterwards (the windowed exit, hot reload
  and closing a secondary window use the same `internal::detachAppAudio()`);
  that teardown waits for a stuck `audioOut()` past one second without
  destroying the App (one error logged; the public barrier still gives up
  after a second meanwhile) and goes on once it returns; an App runs once:
  `Window::setApp()` refuses an App whose window closed (one error, the
  window keeps its App, no hook comes back, no second `setup()`) and any App
  on a window that is not open, and `destroyApp()` removes the window
  App's hook;
  `AudioRecorder::stop()` waits for the pass in flight, and a capture held in
  flight by a test hook (`internal::setAudioRecorderCaptureHookForTests()`)
  while another thread calls `stop()` still ends up in the WAV and in
  `getRecordedSeconds()`. A watchdog turns a barrier that never returns into
  a FAIL.
- `audioRecorderWav/` — the WAV header `AudioRecorder` writes never wraps past
  4 GiB of samples (#336). Every file reserves a 36-byte `JUNK` chunk after
  `WAVE` (samples start at byte 80 for S16, 92 for F32; the data chunk
  header is at 72 / 84). The header sizes are 64-bit:
  a take stays plain RIFF up to the last frame whose RIFF size fits 32 bits
  and is RF64 from the next frame on, including the gap where only the RIFF
  size overflows; the RF64 patch turns `JUNK` into `ds64` with the 64-bit
  sizes and sets the 32-bit fields to `0xFFFFFFFF`. Checked on the header
  alone (`internal::wavSizeFields()` / `writeWavHeader()` /
  `patchWavHeader()` on a memory stream), so no 4 GiB file is written. A
  short S16 and F32 take on the null backend is plain RIFF with the `JUNK`
  chunk and loads through `SoundBuffer` with `numSamples` equal to
  `getRecordedSeconds()` times the sample rate. On Linux, a take whose file
  writes fail (recorded into `/dev/full`) makes `stop()` log one error and
  neither the RF64 notice nor the "stopped" notice. Not covered: `stop()`'s
  RF64 notice and the seek of a real file past 4 GiB (they need a 4 GiB take).
- `appAudioAttach/` — an App's `audioOut()` / `audioIn()` are subscribed
  right after its first `setup()` returns (#426), on the real `AudioEngine`
  over miniaudio's null backend: for the main App (`runHeadlessApp`) and a
  secondary window's App (setup on the window's first tick), whose `setup()`
  allocates what `audioOut()` reads, no `audioOut()` runs before `setup()`
  has returned and no hook is subscribed while it runs; afterwards there is
  exactly one hook each, also after more ticks, and `destroyApp()` removes
  them;
  an App that is constructed but never run gets no callbacks; the App's
  `audioOut()` still runs before the default-priority listeners its `setup()`
  subscribed (the order the constructor subscription gave); the attach is
  idempotent and subscribes nothing once `internal::detachAppAudio()` ended
  the App. The hot reload generation's path is in `hotReloadLifecycle/`.
- `mediaDecode/` — *(also on web)* the bundled decoders read every image
  format and Ogg Vorbis through the TrussC entry points:
  `Pixels::loadFromMemory()` / `load()` / `loadHDR()` for PNG (8 and 16-bit),
  JPEG, BMP (24-bit and 8-bit paletted), TGA (raw and RLE), HDR, GIF (first
  frame of a two-frame file) and PNM, checking size and pixels;
  `SoundBuffer::loadOgg()` / `loadOggFromMemory()` for channels, rate, length
  and levels. Also guards the two TrussC patches in `stb_image.h`: BMP pixels
  that index past the stored palette read as black (the stack is painted
  first, so the check cannot pass on a zeroed stack), and a GIF with the
  longest LZW prefix chains decodes on a 64 KB thread stack (native POSIX
  only; elsewhere only its output is checked). Image fixtures are made at
  runtime; the Ogg clip is embedded (`src/toneOgg.h`).
- `scopedStack/` — `scopedMatrix()` / `scopedStyle()` (#492): the guard
  pushes when it is made and pops when it goes out of scope, read from the
  matrix and style stack depth before, inside and after the scope, on an
  early return, a return from a loop, an exception, nested guards and a
  guard inside a `pushMatrix()` / `pushStyle()` pair (pops only its own
  entry); the matrix and color set inside are undone after it. Checks run in
  a release build only (headless `pushMatrix()` reaches sokol_gl).
- `sglLayerUpload/` — *(standalone, dummy backend)* the sokol_gl `_sgl_draw()`
  vertex upload is done **once per frame** and shared across layer draws, instead
  of re-appending the whole vertex set per layer. Guards against the O(N layers ×
  V vertices) GPU-buffer blow-up that grew the buffer until allocation failed
  (Metal `id:52`), the root cause of disappearing deferred 2D/PBR content.
- `sglPoolLimits/` — *(standalone, dummy backend)* sokol_gl pool handling
  in the fork (#317): `sgl_context_make_pipeline()` returns id 0 when the sg
  pipeline pool cannot hold all of its sg pipelines, and the ones it made are
  destroyed again (their slots are usable afterwards); `sgl_draw()` skips a
  command recorded while a destroyed sgl pipeline was loaded and draws the
  rest; the sgl context pool grows when full, and the current context keeps
  its vertices, drawing and commit rewind across the grow. Backend pipeline
  failures with nonzero FAILED handles also roll back; failure of any growth
  allocation leaves the old pool usable and frees temporary allocations.
  TrussC's `RenderTarget::release()` on window close and the one-time
  warnings require separate windowed checks.
- `hotReloadLifecycle/` — *(hot reload host/guest build)* the real
  `GuestLibrary` loads, runs and unloads the guest several times (see the
  header of `src/main.cpp` for every check). `events().hotReloadUnload` fires
  once per unload, while the guest's App is still the main window's root, and
  a guest singleton's listeners on the host's events (tcxNodeInspector's
  toggle key) are gone after each unload (#416). `--reload-check` (needs a
  display and cmake, not run in CI) reloads the windowed host twice with
  tcxNodeInspector attached: the host's listener counts stay those of the
  first generation (the Hierarchy is drawn once), and a press away from the
  panels is not taken by a previous generation's tcxImGui. The default run
  and `--lifetime-checks [recursive|late|retained|replacement|startup|reload]`
  (headless, in-process guest factories) pin the App lifetime / registration
  ownership rules of the main Window (#239): registration retirement survives
  captures that re-enter it (tools, resources, status) or register again during it (refused with a Warning, so nothing outlives the App); registrations belong
  to the generation, so a guest's replacement App keeps its own across the
  swap and unload removes them all; startup and reload resize delivery runs
  inside the dispatch scope with the receiver retained, so a `setApp()` /
  `reload()` requested from `windowResized()` waits for the boundary. Run it
  under `-fsanitize=address` to catch the memory errors these cases guard.
- `hotReloadScan/` — *(standalone, plain CMake)* the configure step and the
  pre-build check decide "does this project use hot reload" the same way:
  `tc_hot_reload_scan()` finds `TC_HOT_RELOAD` in any `.cpp` under `src/` and
  ignores commented-out forms (#234), and `tc_hot_reload_decide()` is OFF on
  platforms without hot reload (web / Android / iOS) even with the macro in
  source (#329). The end-to-end build of a macro app as a normal app is
  `examples/tests/HotReloadFallback`, built by the daily sweeps.
- `screenshotExtension/` — unknown or missing screenshot extensions append
  `.png`, warn with the actual path and supported formats, and report that
  path in the queue and MCP reply (#455). Supported formats preserve the
  requested spelling. `--screen` (needs a display, e.g. Xvfb) also checks the
  deferred PNG/JPEG/BMP files, direct file capture and absence of duplicate
  suffixes. The default run needs no GPU.
- `screenshotContract/` — a pending screenshot receives one main-thread failure completion when the addressed Window ends.
- `mcpHttpGuard/` — a web page in the user's browser cannot drive the
  loopback MCP server (#238): a foreign Host (DNS rebinding) or Origin gets
  403, a non-JSON POST 415, and a missing or wrong bearer token 401, while
  native clients keep working. Also the port line (#311, #414): after bind, the
  server logs `[MCP] HTTP server listening on http://HOST:PORT/mcp` through
  the Logger at Notice, exactly once and with the actual port, and the line
  lands in stdout and the log file, with no raw stderr copy. At console level
  Warning, the Notice is hidden on stdout but remains available in a log file
  whose level permits Notice.
- `winsockLifetime/` — creating and destroying TcpClient / TcpServer any
  number of times leaves networking working (#254): after 200 of each, a raw
  `socket()` still succeeds and a UdpSocket that was already receiving still
  gets a loopback packet. The per-class counts used to call `WSACleanup()` on
  every 0 -> 1 -> 0 cycle and tear Winsock down for the whole process. Only
  Windows can fail it; elsewhere the same steps run and pass.
- `tcpClientSend/` — non-reading loopback peers: idle timeout, one error and
  disconnect with and without threads; owned async payloads, queue back-pressure,
  disabled-timeout cancellation and sync/async FIFO ordering.
- `tcpClientConnect/` — immediate async destruction; on Linux, a full accept
  queue verifies same-target no-op, target replacement, configurable timeout and
  cancellation by disconnect/destruction. Harness deadlines catch hangs without
  elapsed-time assertions.
- `tcpClientSigpipe/` — *(POSIX)* `TcpClient::send()` to a peer that reset
  the connection returns false instead of raising SIGPIPE, which killed the
  process without a trace (#254). One part keeps `connected_` set (no receive
  thread) so every send reaches the dead socket; one races the receive thread.
- `tcpClientIsolation/` — each TcpClient's `onReceive` gets only its own
  bytes (#254): two clients with different receive buffer sizes take 8 MB each
  from two loopback peers. The receive buffer used to be one function-local
  static shared by every client's receive thread.
- `tcpClientReconnect/` — `TcpClient::connect()` after the peer closed the
  connection reconnects (#254); it used to assign the new receive thread over
  the old, still-joinable one (`std::terminate`). Also checks that 20
  reconnects leak no descriptors and that a reconnect from an inline
  `onDisconnect` or `onReceive` listener leaves exactly one receive thread
  (both counted on Linux), that reconnecting through `connectAsync()` works,
  and that refused attempts release the old socket (counted on Linux) before
  a later `connect()` succeeds. With an auto-reconnect `onDisconnect`
  listener attached, `disconnect()` from another thread reports exactly one
  "Disconnected by client" and leaves no connection: the receive thread
  used to report the EOF of `disconnect()`'s own shutdown as a remote close,
  and the listener reconnected while `disconnect()` was joining that thread.
  Destroying a client whose listener reconnects on every `onDisconnect`
  finishes without any `onDisconnect` and without reconnecting: the
  destructor does not notify. When an `onError` listener reconnects, the
  replaced attempt reports no `onConnect(false)` (#393), through
  `connectAsync()` and without threads; a refused `connectAsync()` with no
  reconnect reports `onConnect(false)` exactly once.
- `tcpClientSelfDestroy/` — a `TcpClient` destroyed by a listener on its own
  receive thread (#262): an owner replaces the `unique_ptr<TcpClient>` that
  holds the client from an inline `onDisconnect` listener (peer closed, peer
  reset) and from an inline `onReceive` listener, 50 times each, and connects
  the new client every round; the destroyed clients' receive threads end
  (counted on Linux). The receive thread must not read the client after
  such a notification, which a plain build rarely shows: build it with
  AddressSanitizer (`-DCMAKE_CXX_FLAGS=-fsanitize=address`) to check that.
- `mcpInputValidation/` — synthetic key and mouse input is validated before
  callbacks or state changes. Checks all 120 defined key codes, undefined
  codes and numeric types, transactional modifier validation, 1,024 sequential
  rejections with a full held set, bounded replies, mouse buttons and finite
  coordinates/scroll deltas.
- `mcpHttpGuard/` — the MCP HTTP server refuses browser-driven requests
  (#238): a non-loopback `Host`, a foreign `Origin` (403) and a non-JSON
  `Content-Type` (415), and checks the bearer token on `/mcp` (401). It also
  reports a port that is already in use: on a fixed port another server
  listens on, `mcp::startHttpServer()` fails to bind, logs exactly one
  "Failed to bind" error through the Logger, and the other server keeps
  answering every request. And the default host: `mcp::startHttpServer()`
  with no host argument logs `http://127.0.0.1:PORT/mcp` and answers a client
  that connects to 127.0.0.1. The startup Notice runs on the caller thread.
  First-opener cases cover grants, explicit starts, environment and dev startup:
  a later host, port or token mismatch logs one Error and preserves the listener,
  authentication and exposure; matching starts reuse the listener.
- `mcpOccludedWindow/` — the MCP screenshot tools and hidden secondary
  windows (#347): `tc_list_windows` reports `Window::isOccluded()` as
  `occluded` on each secondary entry (none on the main one), and
  `tc_get_screenshot` / `tc_save_screenshot` fail at once with a specific
  error for a window whose flag is set, instead of waiting 5 s for a frame
  it will not render. A window whose flag is not set is unchanged: the
  request is deferred to its tick and, with no tick, answered by the 5 s
  timeout. Headless: the flag is driven through the test seam
  `internal::publishWindowMetadata()`; the native flags (macOS
  occlusionState, Win32 `WM_SIZE` / `DXGI_STATUS_OCCLUDED`, X11 `WM_STATE` /
  `VisibilityNotify`) are checked by hand.
- `videoGrabberDisconnect/` — `VideoGrabber` follows the device lifecycle
  (#415, #276), headless and without a camera: the test plays the backend
  through `VideoGrabberTestAccess::reportLost()` (the call a capture thread or
  an OS notification makes). `isConnected()` turns false as soon as the loss is
  recorded; `update()` reports it once, on the main thread, with the grabber
  already closed (a `Deliver::Main` listener too, for a loss recorded on
  another thread) and a listener may call `setup()`; `close()`, `setup()` on
  an open grabber, the destructor and a move never fire `onDisconnect`; a loss
  reported for a run that was already closed is ignored. `setup()` with no
  arguments tries the same device again at the last size (device 99, which no
  platform has, plays the missing camera). The physical unplug of each
  backend stays on the device checklist.
- `serialHangup/` — a lost serial device is reported (#260): when the device
  behind a `Serial` goes away, `available()` / `readBytes()` / `readByte()` /
  `writeBytes()` each notice it on their own, close the port, log one warning,
  and `isConnected()` turns false so `setup()` can reconnect; a quiet but
  present device is not a loss. `onDisconnect` (#415) fires once per open connection, only for the loss (the
  warning's text as `reason`, `isConnected()` already false), never from
  `close()`, `setup()` on an open port, the destructor or a move assignment;
  `setup()` with no arguments reopens the last port at the last baud rate, and
  a loss found on a worker thread reaches a `Deliver::Main` listener once, on
  the main thread. A listener may call `setup()` from inside the
  notification, and the call that found the loss must leave that new
  connection alone. Only the I/O calls find a loss: `close()` or `setup()`
  after an unplug nobody noticed close silently and leak no descriptor. Several threads may share one `Serial` (it has its own
  reader-writer lock): when they race an unplug, the loss is reported once,
  the fd is closed once, and the descriptors the kernel hands out right after
  (recognized by inode) are neither closed nor written to. The I/O calls never
  wait for each other, even for a write that takes 200 ms; `close()` waits for
  the writes in progress, is not starved by writes that keep coming, and no
  write reaches the closed fd; a loss found on one connection never closes the
  next one. `isConnected()` / `getDevicePath()` answer even from a thread that
  `close()` is waiting for, and a Logger listener may call back into the
  `Serial` whose `setup()` / `close()` logged (both would deadlock otherwise;
  a watchdog turns that into a failure). The Android backend's guard against
  joining its USB worker from the worker itself (`internal::isThisThread()`)
  is checked on its own; the backend itself needs Android. `src/slowWrite.cpp`
  plays the slow write by defining `write()` (Linux only). A pseudo-terminal plays the device, and closing its master
  stands in for the USB unplug. POSIX only (SKIP on Windows).
- `serialBaudRate/` — `Serial::setup()` does not report success after opening
  at a speed other than the one asked for (#260): rates without a termios
  B-constant used to open at 9600 and report success. Linux must apply any rate
  exactly (termios2); on macOS a pty rejects `IOSSIOSPEED`, so there such rates
  must fail cleanly. A real Linux driver that cannot generate a rate writes
  another one back instead of failing, B-constant rates included, and
  `setup()` must then fail rather than report the requested rate, also when
  the rate it writes back is the one the tty had. A driver that applies no
  rate at all (a USB gadget's `/dev/ttyGS*`) keeps its old rate whatever is
  asked, and there `setup()` must succeed with a warning. A pty does neither,
  so on Linux the test defines its own `ioctl()` that makes `TCGETS2` report
  both (`src/fakeDriver.cpp`). POSIX only, except the Windows write timeout
  `setup()` derives from the rate (at least 4 times the wire time plus 5 s),
  which is checked on every platform.
- `touchAsMouse/` — touch-as-mouse mapping (#295), through
  `internal::TouchMouseMapper`: the first finger down is the only touch that
  drives the mouse (one press, drags, one release on ENDED or CANCELLED); it is
  found by its full `uintptr_t` identifier, not its index in the touch array;
  no drag after it lifts; an event with no touches clears it; a primary whose
  end event was lost (not among the touches at the next BEGAN) is dropped so
  the next finger down presses.
- `headlessExit/` — headless exit protocol (#378, #383): pending-signal
  retention and second-signal escalation (POSIX child processes), immediate signal/App-flag stops and cancellable process
  exits, cleanup and exit codes, main-thread dispatch, signal reasons, clean
  consecutive runs, and deterministic 100-step catch-up passes that stop only
  for immediate signal/App-flag stops. Runtime-first headless quit and fresh per-listener false preserve a veto against later false. No display or timing-dependent assertions.
- `secondaryTimerCreation/`: native pre-creation delta regression with deterministic timestamps. Use `--display`.
- `windowTick`: common-tick scheduling, listener timers, frame samples, read-only FPS, real draw counts, headless zero draws and fractional DPI conversion. `--display` checks native presentation and main clear color/visibility, hidden-main updates while a visible secondary draws, upload-only GPU boundaries, and non-throwing invalid-swapchain retry. Hidden drawing is skipped in idle EVENT_DRIVEN mode or retains configured/native pacing when hidden updates are enabled.
  `tcbuild.sh env python3 core/tests/windowTick/host-entry-test` links the production common entry/coordinator and exercises addressed Window and process entries without a display. Add `TC_HOST_ENTRY_MUTATIONS=1 TC_HOST_ENTRY_EXTRA_MUTATIONS=1` after `env` to run compiled host, launch-client and scheduler mutations. `tcbuild.sh env TC_HOST_TURN_MUTATIONS=1 python3 .github/scripts/tests/test_host_turn_hooks.py` executes native event guards, no-draw X11 turns and nested AppKit turn arbitration with stubs; it does not claim Windows/macOS SDK compilation.
  Bootstrap tests preserve base native admission: construction and queued-before-first-tick notifications are dropped; desktop init-time notifications reach host listeners synchronously, including constructor resize and the Windows QUERYENDSESSION exitRequested veto. The host probe extracts production sends, predicates, init helpers and complete Win32/X11 loops (GLX and EGL), plus the macOS observer/callback boundary. Mutations initialize before the first drain or drop during init. Post-init input arrives before the first draw in order exactly once with each drop’s own paths. Tests check the authoritative hidden snapshot at setup and preserve per-Window last-delivered visibility. `tcbuild.sh env TC_BOOTSTRAP_MUTATIONS=1 python3 .github/scripts/tests/test_host_bootstrap_readiness.py` checks construction and init-in-progress admission on all three desktop ports and the base flag-after-init ordering on Web/iOS/Android. `tcbuild.sh env TC_SINGLE_WINDOW_MUTATIONS=1 python3 .github/scripts/tests/test_single_window_host_bridge.py` checks real 120 Hz source timing, native single-window skip endpoints and Android's pre-swap suppression, and links production Web sokol with the common tick body using Emscripten (`EMXX` or the installed SDK). These checks use native stubs and make no mobile device claim.
  Its deterministic tests also cover capture retry/expiry during persistent admission failure without afterFrame. `sh core/tests/windowTick/egl-wait-test` extracts the production EGL frame function and checks readable-fd wake-up, Xlib-buffered input, work/deadline accounting, EINTR and no catch-up without sleep-duration assertions.
- `frameTiming/` — time handling (#228, #229): one steady elapsed clock with its
  origin at program start, `resetElapsedTimeCounter()` as a display offset only,
  `getFrameElapsedTime()` constant within a frame (through the main loop's frame
  start); fixed-Hz update steps report the nominal `1/updateFps`, catch-up is
  capped at `setMaxUpdateSteps()` steps per frame (default 10, `<= 0` runs
  every step; also per `runHeadlessApp` pass at any rate: the pass sleeps
  only until the next step is due, on a timer that doesn't round up to a
  ~15.6 ms Windows tick, so 1 kHz keeps up), each loop warning once, without
  starving `runOnMainThread` work; runtime mode switches
  don't replay old time and re-applying the current rates every frame changes
  nothing; `getFrameRate()` is the measured rate (steady at non-integer ratios;
  also in the default draw-synced mode, the independent VSYNC update and
  headless); the fixed-fps draw skip doesn't drop frames at the display rate;
  Node timers are countdowns that keep their phase and are not charged for
  time before they were created, and `callEveryCatchUp` fires once per due
  interval up to its limit (a cancel from the callback stops it); the
  `ScreenRecorder` pacer (its `start()`/`tick()` are all the timing
  `ScreenRecorder` reads) stays exact after long uptime and, like the
  `tc_get_health` uptime, ignores `resetElapsedTimeCounter()`.
- `entryStacks/` — push/pop containment per entry point (#349): a push that
  the prelude (`runOnMainThread` work), `update()` (synced, independent VSYNC
  and every fixed-Hz step, headless), the App's `setup()` or `exit()` leaves
  open is popped when it returns, back to the depth it was entered at (not
  0), with a warning naming it (`update() ended with 1 pushMatrix() ...`),
  rate-limited per entry point; values set outside a push carry on. Checks
  run in a release build only (headless `pushMatrix()` reaches sokol_gl).
- `nodeTransform/` — Node global transform and picking (#264): `addChild()` /
  `insertChild()` / `removeChild()` / `removeAllChildren()` /
  `sweepDeadChildren()` refresh the moved node's global matrix, so
  `getGlobalPos()`, `globalToLocal()` and the press `e.pos` use the new parent
  right away (also with `keepGlobalPosition`); picking uses
  `Mat4::tryInvert()`, so a node with an axis scaled to 0 and its subtree
  (including a clipping RectNode's children) are not hit, while a tiny valid
  scale still inverts; `tryInvert()` fails on singular matrices and leaves
  `out` unchanged, `inverted()` still returns identity.
- `nodeRemoval/` — node lifetime in mouse dispatch (#255): the window context
  holds the hovered / grabbed / selected node weakly and dispatch holds a
  strong reference while handlers run, so a node freed by `removeChild()` /
  `removeAllChildren()` is never touched by the next hover update, drag or
  release and `getSelectedNode()` returns null; a handler or `Event` listener
  that removes its own node or an ancestor (grab release and drag, the
  press / release / move / scroll bubbling, mouseEnter / mouseLeave) runs on
  a live node, its mods still get the event (checked for the grab release),
  and the node is freed when dispatch returns;
  `isMouseOver()` / `getSelectedNode()` never match a new node at a freed
  node's address, and `setSelectedNode()` with a node no `shared_ptr` owns
  clears the selection. Working code is unchanged: a removed node the app
  still holds gets its Leave, reparenting fires no extra Enter / Leave,
  `destroy()` drops hover / grab / selection at once. Runs in a secondary
  window's context and in the main one. A freed probe's memory holds a
  sentinel node that counts any call reaching it, so a stale pointer fails
  the test instead of depending on heap reuse.
- `windowAppSwap/` — typed App replacement and close requests land at a safe
  Window frame boundary. Calls from App or child callbacks preserve the outgoing
  App through the rest of that entry. The last pending constructor candidate wins;
  close cancels pending candidates without inventing setup, exit or cleanup.
  Stable framework event slots remain while an App is replaced or destroyed.
  Attachment rollback, lifecycle reentry, event ordering and native teardown use
  the common `internal::WindowEntryScope`; build with AddressSanitizer for the
  memory side. The same test also has real-window pipeline lifetime checks:
  `allCoreTests windowAppSwap --pipeline-cycles self 100` closes from the
  secondary App's third update; replace `self` with `main` to close from the
  main App, or `early` to request close before the first secondary tick.
  Each cycle checks `sg_query_stats().total.pipelines.alive` against the
  warmed main-window baseline, retains the closed Window for three main
  updates to catch late recreation, and checks debug pipeline ownership.
  These modes require a desktop backend; on Linux/X11 run, for example,
  `LIBGL_ALWAYS_SOFTWARE=1 xvfb-run -a core/tests/allCoreTests/bin/allCoreTests
  windowAppSwap --pipeline-cycles self 100` from the repository root. They
  are compiled into the normal core runner, but must be invoked explicitly
  with a display; the default invocation retains the headless checks.
- `tcpServerClients/` — `TcpServer` client bookkeeping: the threads of a
  client that leaves (closes or resets) are joined while the server runs,
  not held until `stop()` (on Linux the address space stays flat over 200
  clients; an unjoined thread leaves `/proc/self/task` but keeps its stack
  mapped), and joined by an idle server too, with no later connection to
  prompt it; `start(port, N)` closes connections beyond N, logs one warning per
  burst and hands a freed slot to the next client; `start(port)` has no limit.
  Listeners that tear down from their own thread: `disconnectClient()` of its
  own client in `onReceive` (destroying the server then waits for that
  thread), `stop()` in `onReceive`, and `stop()` in `onClientConnect` on the
  accept thread, which closes the listening socket before it returns (the old
  port refuses connections; on Linux, where `shutdown()` alone already does
  that, the socket's descriptor must be gone too), where `start()` is
  refused, and after which the accept thread disconnects the client once the
  listener returns. A listener's teardown waits for none of the server's
  threads, and the server's destruction waits for all of them: `stop()` in
  `onError` after a send timed out mid-payload (the receive thread removes
  the client meanwhile) returns and a later `start()` works (SKIP where the
  send is not cut mid-payload, as Winsock may take the whole payload in one
  `send()`);
  `disconnectClient()` of its own client, or `stop()`, in `onSendComplete`,
  with the server destroyed while that listener still runs (the destruction
  waits for the writer); two `onReceive` listeners disconnecting each
  other's client both return; two `onReceive`, or two `onSendComplete`,
  listeners each calling `disconnectAllClients()` both return and the
  server keeps running; and `disconnectAllClients()` on another
  thread, while a client connects, returns and leaves that client
  connected. `stop()` on several threads at once returns on all of
  them: from `onClientConnect` on the accept thread while another client's
  thread is parked in `onReceive` or `onSendComplete` and calls it too
  (either one first); from two clients' `onReceive`, or two `onSendComplete`;
  from a plain thread together with `onSendComplete` (the listener calls it
  while the stop hook holds the plain one after its accept-thread join, and
  the plain one returns only once that listener is done); from
  `onClientConnect` once a plain thread's `stop()` has taken the accept
  thread and waits for it (ordered by
  `internal::setTcpServerAcceptTakenHookForTests()`; the listener's `stop()`
  still closes the listening socket before it returns); and from two plain threads while the
  accept thread is held in a listener (neither throws). Every client ends up
  disconnected. `start()` while another thread's `stop()` is still waiting
  for the accept thread waits for it too, and the restarted server accepts
  clients; so does `start()` while that `stop()` has joined the accept thread
  but not yet disconnected the clients (held there by
  `internal::setTcpServerStopHookForTests()`), and a client of the restarted
  server stays connected with no `onClientDisconnect`. `start()` from
  `onReceive` is refused and the server keeps running. A watchdog turns a
  hang there into a FAIL line and a non-zero exit.
  Linux only, in forked children: failing `accept()` calls (descriptors
  exhausted under a low `RLIMIT_NOFILE`) back off instead of spinning, log
  once and reach `onError` again after the 5 s interval if they persist; a
  thread that cannot start closes that connection and reports it through
  `onError` instead of ending the process — the writer under `RLIMIT_NPROC`,
  the receive thread through a `pthread_create` wrapper in the test binary
  that fails one chosen call (the client is announced, then disconnected, and
  that is reported even right after a different failure; the accept thread
  does not wait for that client's writer, whose listener waits for the
  disconnect); and when the
  accept thread cannot start, `start()` returns false, reports it once and
  leaves nothing listening, and a later `start()` on that port works. Each
  server binds a port the OS just handed out, not a fixed one.
- `appRoot/` — typed construction publishes the App as a weak scene root only
  after its constructor finishes. Constructor-only registrations belong to its
  token; constructor sizing changes its own RectNode until attachment. Setup
  resolves the App's Window. Ending clears the root and `getWindow()` before
  exit and cleanup. Headless execution keeps the virtual root and providers
  without executing the scene tree or owning a native Window.
- `pixelsIndex/` — `Pixels` indexes with `size_t`, so images past `INT_MAX`
  bytes work: the offset of the far corner of a 23171x23171 RGBA image, and
  an `allocate()` byte count that is checked before it can wrap (against a
  32-bit limit too, standing in for wasm32). A size that would wrap, a
  negative one, or a channel count other than 1-4 logs an error and leaves the
  buffer empty, and `crop()` / `Image::allocate()` stop there. With 64-bit
  `size_t` and at least 4 GiB of memory available (on Linux, the lower of
  `MemAvailable` and the cgroup v2 `memory.max` headroom), it also allocates real buffers just past 2 GiB and checks
  `getColor()` / `setColor()` at the far corner and `halve()` reading pixels
  past `INT_MAX` (about 6 s, 2.6 GB peak); otherwise that part prints SKIP.
- `pcmByteOrder/` — `SoundBuffer::loadPcmFromMemory()` decodes both byte
  orders (#419). Known 16-bit byte pairs, little- and big-endian, with bytes
  of 0x80 and above in either position, give exactly `value / 32768` (the old
  big-endian swap sign-extended, so `01 80` came out as -128 instead of 384);
  big-endian stereo keeps its channel order. Known 32-bit float byte quads in
  both orders, with bytes of 0x80 and above in every position, keep their
  exact bits. Both also from a data pointer that is not aligned to the
  sample size. The tcxHap side (`twos` / `fl32` files) is in
  `addons/tcxHap/tests/`.
- `fontSfntCheck/` — font data is checked before it is given to stb_truetype:
  `FontAtlasManager::setupFromMemory()` returns false with a warning for 0
  bytes, a `.ttc` header whose font count or offset points outside the data,
  a table directory or a table past the end of the data (offset + length is
  checked in 64 bits), a missing required table (a directory entry at
  offset 0 counts as missing, as in stb), head / hhea / maxp /
  cmap shorter than the fields stb reads, cmap encoding records or a used
  subtable offset past cmap, `numberOfHMetrics` outside 1..numGlyphs, a short
  hmtx or loca, an unknown loca format, a loca entry past glyf or below the
  one before it, and a CFF CharStrings INDEX whose count or offset array
  cannot be read within the CFF table; returns false for a CFF table of 0 to
  3 bytes, a CFF INDEX with an offset size outside 1..4 and an empty Top
  DICT, in Debug and Release builds alike; and for
  copies of a TrueType, a CFF and a collection font cut short in the header,
  the table directory and each table. A glyph index from the cmap past
  numGlyphs (for CFF, past the number of CharStrings) and a codepoint above
  U+10FFFF draw as .notdef. Valid fonts load, including
  `numberOfHMetrics == numGlyphs`, a cmap format 12 subtable, a table of
  length 0 and tables that share bytes. Also guards the TrussC patches in
  `stb_truetype.h`: CFF data is read within the CFF table's length; CFF
  vertex counting (a glyph over the vertex limit, one whose closing vertex
  is the one over it, one far over any limit through nested subroutines,
  and one whose vertex array cannot be allocated come back empty); and the
  flattened point count (a glyph with more points than the limit is not
  drawn, one at the limit is). The test lowers these limits through
  `internal::setStbttLimitsForTests()`. A glyph with a one-point contour
  loads and rasterizes. Run the core tests under AddressSanitizer after
  changing stb_truetype or `stb_impl.cpp`; CI does not build with ASan.
  For this test, from the repository root:

  ```sh
  tools/trusscli/bin/trusscli update -p core/tests/fontSfntCheck --tc-root "$PWD" --ide cmake
  cd core/tests/fontSfntCheck
  cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_CXX_FLAGS="-fsanitize=address -fno-omit-frame-pointer -g" \
    -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=address
  cmake --build build-asan -j4
  ./bin/fontSfntCheck
  ```

  (Prefix the last line with `setarch -R` where ASan fails to start because
  of the kernel's address randomization.)
  The fonts are built at runtime; fonts installed at
  the usual system paths are also loaded and cut short when present.
  `fontSfntCheck --dump <files>` prints glyph metrics to compare two builds.
- `fontFaceIndex/` — the face index picks the face inside a font collection
  (#294). With a two-face `.ttc` built at runtime, face 0 and face 1 give
  their own glyph metrics through `FontAtlasManager::setupFromMemory()`,
  `setup()` from a file and `SharedFontCache` (the face index is part of
  `FontCacheKey`, so each face gets its own atlas); the default is face 0; a
  face index below 0 or at or past the number of faces fails with an error
  log. `internal::findFaceByPostScriptName()` (the macOS / iOS face lookup)
  finds a face by its PostScript name in Windows and Mac name records and
  reads within the data. The file matcher seeks to the collection header,
  face directories and name tables; the generated fixture checks both faces
  and rejects corrupt offsets/lengths, including 32-bit overflow. On Linux,
  `"Noto Sans CJK SC"` / `"Noto Sans CJK JP"` resolve to the faces fontconfig
  reports, whose PostScript names are
  `NotoSansCJKsc-Regular` / `NotoSansCJKjp-Regular`, and their outlines of
  U+9AA8 differ (SKIP when Noto Sans CJK is not installed). The system-name
  check on Windows (`MS PGothic`) and macOS is manual. `fontFaceIndex
  --gpu-check` also exercises the public `Font::load()` with a display:
  default and explicit face 0 agree, face 1 has different metrics and
  rendered glyphs, invalid indices fail with an error, and changing raster
  options preserves the face. On Linux, Noto CJK SC renders differently from
  JP and identically to the same face loaded by file and index; the Mono face
  has equal widths for `iiii` and `WWWW` (SKIP if the fonts are absent).
- `fontAtlasLimit/` — glyphs larger than an atlas page (#404). A glyph whose
  box does not fit the largest page is rasterized at a lower resolution that
  fits (a lower integer oversampling, or a raster scale below 1) and keeps
  its size and offset in final pixels; a glyph that fits keeps its
  oversampling. A font whose bounding box at the loaded size and oversampling
  exceeds the page logs exactly one warning, naming the size, oversampling
  and page limit, and no further warning over many lookups; the atlas page
  count and memory stay the same over many simulated frames, and
  `clearAtlas()` rasterizes the glyph again. Headless (page limit 4096); the
  font is built at runtime.
- `fontAtlasR8/` — TrueType glyph atlas pages are R8, one byte of coverage
  per texel (#293): `getMemoryUsage()` is the sum of width × height over the
  pages, and after 300 glyphs grow a page through several doubling steps
  every glyph still has full coverage at its UV center and nothing lies
  outside the glyph rectangles. `fontAtlasR8 --gpu-check` (needs a display)
  draws 150 new glyphs into an Fbo in one frame, one
  `drawString()` each, and checks that the page texture is
  `SG_PIXELFORMAT_R8`, every glyph is in the Fbo in the `setColor()` color,
  and a minified draw builds and samples the R8 mip chain. The font is
  built at runtime. `--burst-check` renders 500 distinct glyphs at 128px with
  oversampling 3 into a 3680² mipmapped Fbo. It checks one image upload/mip
  rebuild per page per flush, bounded live image bytes, and every glyph’s
  coverage. It prints first-pass timing and image counts. `--midpass-check`
  (#1439) requests mips while a swapchain
  pass is suspended by a one-shot mipmapped Fbo. It checks the first draw's
  mip chain, glyph stroke color and transparent counter, empty pixels, and
  retirement without another draw of that Font. Four frames check the preserved
  Fbo and swapchain/overlay pixels. An independent Font makes a 500-call burst
  and exercises allocation retry after the one-shot draw. All three modes are listed
  in `display-test` for every display backend.
- `extensionCase/` — loaders and savers match the file extension
  case-insensitively; file names keep their case as written (#305). `Sound::load()` picks
  its decoder for `.Wav` / `.Mp3` / `.OgG` / `.Flac` / `.M4a` as
  `SoundBuffer::load()` and `loadStream()` do (garbage under such a name
  reaches the decoder instead of failing as an unsupported extension), and
  `Pixels::save()` writes JPEG / BMP / PNG for `.Jpg` / `.jPeG` / `.Bmp` /
  `.PnG` (checked by magic bytes) under exactly the name given. On a
  case-sensitive file system `a.wav` and `a.WAV` load as two files; otherwise
  that part prints SKIP. The hot reload watcher's side is in
  `hotReloadLifecycle/`; the per-platform screenshot savers are not covered
  (they need a framebuffer).
- `trusscliPresets/` — trusscli's project files (#350): `update`, `addon add`
  and `addon remove` keep the project's IDE, web / android / ios targets and
  web backend. Its `local.cmake` compiles trusscli's own sources
  (`tools/trusscli/src`, without trusscli's `main.cpp` and GUI) into the test. The IDE
  written by `ProjectGenerator` as `"vendor": {"trussc": {"ide": ...}}` reads
  back for every IDE, and so do the targets and the web backend; the presets
  fill the settings and explicit flags win (`--ide`, `--no-web` /
  `--no-android` / `--no-ios`, `--web` with `--no-web` is an error); without a
  `CMakePresets.json` the old defaults stay (vscode, native only, WebGPU).
  Saved settings that cannot be used are reported as warnings: a file that
  does not parse or cannot be read, wrongly typed entries, an unknown IDE id,
  and an IDE this OS cannot generate (xcode off macOS, vs off Windows).
  `TC_WEB_BACKEND` is read the way CMake builds it, as a string or as
  `{"type": ..., "value": ...}`: `"WGPU"` (or unset / null) is WebGPU, every
  other value GLES3, with a warning unless it is `"GLES3"`.
  `prepareRegeneration()`, the settings setup that `update`, `addon add` and
  `addon remove` all call, is checked directly (presets kept, flags win,
  defaults without a file, warnings and summary line). The toolchainFile of a
  kept web / android preset survives a regeneration from a shell without
  emsdk / the NDK when the saved file still exists (the test sets `EMSDK`,
  `PATH`, `ANDROID_NDK_HOME` / `ANDROID_HOME` per case), and a kept target
  whose configure fails (a toolchain that fails on purpose; needs `cmake` in
  `PATH`) is a warning naming `trusscli update --no-android`, while the same
  target passed as a flag fails the update.
  For `trusscli build` / `clean` (#357): one preset-to-build-folder mapping
  (`ios` -> `xcode-ios`) that the written presets, `build` and `clean` follow;
  a build folder without a CMake cache, or with only the cache of a failed
  configure, is configured first with one message, and a cache that already
  holds what was asked for is not; a Visual Studio update that removed a
  pinned MSVC / Windows SDK / ninja path is found (fake filesystem, and on
  Windows through the real writer), only a native Windows build refreshes the
  presets, and the refresh replaces only the `windows` preset's pins (the
  no-VS fallback entry pins nothing).
  Not covered: the argument parsing and output of the commands in
  `tools/trusscli/src/main.cpp` (including the ones that call the build / clean
  helpers), the IDE files, the native CMake configure, and Visual Studio
  detection on a real toolchain change (manual Windows check).
- `windowSetApp/` — constructor-only App ownership, nested constructor attribution,
  canceled candidates, stable event slots, per-App MCP and async retirement,
  retained handles across epochs and reverse shutdown despite callback throws.
  `appAudioTeardown/` separately exercises the real null AudioEngine barrier.
- `nodeReflectRoundTrip/` — derived values in reflection (#287), with Node's
  `globalPos` (`TC_DERIVED`, derived from `pos`): `reflectToJson()` writes
  `pos` and no `globalPos` (`reflectToJson(obj, true)` writes both), and a
  restore gives the exact saved `pos` after the parent moved, into a node with
  no parent yet (then `addChild()`), and under a parent scaled to 0; an edited
  `pos` is applied; `globalPos` alone moves the node in world space; when both
  are written, `globalPos` is applied first and `pos` wins, also for JSON
  saved with `globalPos`. `Reflector::isDerived()` marks only the derived
  value, and `JsonWriteReflector::derived` lists derived paths, nested ones
  too (`span.end`, a derived member in a `TC_REFLECT_FREE` type). Through the
  MCP tools on a headless App: `tc_get_node_tree` shows `globalPos` and names
  it under `derived`, writing the read object back with an edited `pos` via
  `tc_set_node_members` applies the edit, and `globalPos` alone moves the node.
  Node's `rotation` (#236) is canonical radians; `rotationDeg` is derived:
  only `rotation` is saved, both keys round-trip, `rotation` wins when both
  are written, and the MCP tools read and write both.
- `angleUnits/` — every angle API is radians, with `Deg` companions (#236):
  elliptical `Path::ellipseArc()` in radians matches `ellipseArcDeg()` for all overloads;
  #2032 also checks legacy ellipse vertex lists and unambiguous integer circle calls;
  `setDefaultScreenFov()` / `getDefaultScreenFovDeg()` convert; invalid FOVs
  (60 radians, negative, TAU/2 or greater, infinity, NaN) warn once and leave
  the projection unchanged. Zero is valid and selects orthographic projection.
  With `--gpu-check` (display mode): radian and `Deg` setups give the same
  projection and camera, an Fbo applies and restores the radian default,
  and zero at every public FOV entry point
  (including `Deg`) matches `setupScreenOrtho()`. `setDefaultScreenOrtho()`
  matches `setDefaultScreenFov(0)` and leaves `getDefaultScreenFov() == 0`.

- `recorderFrameSize/` — recorder frames must match the take dimensions and
  supported format. Injected readbacks exercise taller/wider captures, source
  row and byte counts, locked destination dimensions, stride, format and real
  capacity; refused frames are counted with one Warning per take, and matching
  frames continue encoding. The completion seam also checks that layout
  diagnostics run after the writer mutex is released. Checked row/total and
  NV12 byte arithmetic includes a 1080x1920 image with stride 1088: capacity
  3,133,432 is accepted and one byte less is refused. Arithmetic is exercised
  without allocating large buffers. Runs headless with a native
  H.264 encoder.
  `--gpu-check` on Linux also resizes a recording window taller and wider,
  returns it to its take size, and checks Fbo/screen readback with a padded
  pixel pack layout and a bound pack buffer (caller GL state is restored).

- `appSetSize/` — pins #344 S6 only: an unattached App's `setSize()` updates
  its own RectNode size. S5 and the cross-window cases (R1/R2, S1-S5, S7/S8)
  remain manual in `repro/appSetSizeTest` on `test/app-setsize-own-window`
  (see its `repro/README.md`). Headless S6 does not prove that another window
  is not resized.
- `runtimeSettings/` — process-wide uniform reservation forwarding/reset, default settings, fixed clipboard capacity and the two `runApp` overloads. `.github/scripts/tests/test_window_runtime_settings.py` also replays the five D-min smokes against `TC_DMIN_REVISION=HEAD` and syntax-checks the macOS drop/cursor methods against native API seams.
- `windowState/` — deterministic equal Window ownership, positive native
  binding IDs, per-window native operations, framebuffer/DPI before initial
  App sizing, trusted effective-hidden snapshots, size deduplication and
  headless fallback/reference lifetime through the common production path.
- `mainWindowAttach/` — equal Window ownership and explicit close. Its display
  mode closes the earlier Window while a surviving Window uploads textures/Fbos
  and continues drawing. Dropping all external handles leaves a Window live.
- `windowTick/guest-storage-test.py` — real Linux dynamic-library retirement,
  persistent OOM disconnects, queued callbacks, retained App handles and weak
  control blocks. Physical unloading waits for the last defining-code holder;
  released storage can be rebuilt and notified after unloading.
- `mainWindowRouting/` — standalone recording unit for the addressed Window
  title/size/fullscreen dispatcher and own-window DPI conversion. Its plain
  `main()` uses recording sapp entry points; native support limits remain
  device checks.

OOM recovery tests support Release builds, or iterator debugging off. Under MSVC iterator debugging, persistent cases that construct or move string/container storage while failure is armed SKIP with a reason; allocation-free recovery and targeted one-shot payload failure cases still run. Exhaustive one-shot STL sweeps also skip if they target allocating noexcept proxy construction/moves. `common/tcTestFailure.h` redirects MSVC Debug CRT reports and GUI assertions to stderr and suppresses CRT abort and OS fault dialogs at static initialization. This setup is Debug-only; default invalid-parameter termination remains in place. Core test entries include it through `tcCoreTest.h`; standalone unit tests keep their plain `main()`.

For #239 render-boundary regressions, after building the core archive and combined
runner, run `tcbuild.sh sh core/tests/windowTick/render-boundary-test` (surfaceless
EGL/Mesa, no X display required) and `tcbuild.sh sh core/tests/windowTick/native-gates-test`.
These exercise independent draws without updates on two secondaries at different
rates, hidden captures, a synchronized control, foreign-window isolation of FBO
reuse and shadow aging, update-only ticks and repeated rejected admissions with
resource-bearing listeners, the atlas same-key upload deferral, shadow consumer
replay before a referenced slot is overwritten, and native secondary policy
routing. Resource lifetimes keep base's rules (see #995); these tests do not
check FBO consumers carried across idle commits.

Process and close coverage:

- `mainWindowAttach/src/c2ProcessChecks.h` checks Runtime-first/reverse-attachment
  lifecycle delivery, unsaved A/clean B in both orders, later false, first veto
  reason, throwing listeners, subscriber stack restoration, sibling close/swap,
  generation-filtered unload, unchanged device-loss mutation, both-window OS
  close veto/allow, code-close bypass, quitOnClose, last close, Window0 services,
  the manual Window-exit quit listener, and inert exitApp in App::exit. The
  surface-only close fixture verifies deferred retirement at the host boundary.
- `secondaryEventDelivery --display` also checks Runtime/local quit ordering and
  OS-close veto with later false on a live secondary native Window.
- `headlessConsole --windowed` uses the real native host and deterministic queued
  commands: before first draw, after the initial Window closes, then Window0
  after vetoing last-window process quit. It checks subscriber owner scope,
  registration retirement and exactly-once Runtime console delivery. The normal
  headless stdin subprocess cases remain part of the own-binary suite.
- `windowTick/event-converter-test` classifies quit/device loss as process events;
  they have no Window raw-event fan-out. Native input keeps raw-before-typed order.
- `trusscliDist/` — the packaging logic of `trusscli pack` (#1272), compiled in
  from `tools/trusscli/src/Dist.cpp`: `pack.json` keys, warnings for unknown and
  later-phase keys, version and file-name rules, `exclude` globs, the PE /
  ELF / Mach-O header reader (on this test's own executable), license
  collection with its gaps reported, and a package written from a fake
  project whose executable is this test binary: `exclude`, `include`, `.pdb`
  to the `-symbols` folder and only the imported VC++ runtime DLLs (Windows;
  a debug CRT import is refused), `bin/data` into the bundle and its version
  (macOS), the launcher (Linux), `licenses/` and `THIRD_PARTY_NOTICES.txt`.
- `process/` — running external programs (#1271). `runProcess()` returns the
  exit code and the stdout and stderr lines (`\r\n` and a lone `\r` end a
  line, an unterminated last line is kept); arguments with spaces, quotes,
  trailing backslashes and empty ones arrive unchanged; `workingDir` is used;
  a missing program reports `started == false`; 1 MiB on both streams does
  not deadlock. `Process` fires `onLine` per line and one `onExit`, refuses a
  second `startAsync()` while running, restarts after exit, `kill()` and the
  destructor end a sleeping child. Listeners run on the worker by default;
  `Deliver::Main` listeners run on the main-thread drain and honor the optional
  per-event pending-copy limit. Inline and Main callbacks may destroy Process. The children are the test binary itself (`--child`).
  Desktop only; elsewhere it checks that nothing starts.

### Session authority and OS-only exit deadline

`sessionEndBusy` covers idle veto/cancel/dedupe, reverse exact-once ending and
one shared deadline. Busy main-stack commits call no App exit and arm no watchdog;
workers alone retain idle veto behavior. `native-test.py` compiles the mac busy
probe through `_exit` on Linux. The explicit `--mac-device` probe covers idle and
busy-no-exit Apple events; real logout remains a supervised device pass.

### Requested window visibility (#1262)

`windowVisible` is an own-binary probe because it intercepts X11 map requests.
Its console mode checks settings defaults/chaining, closed-handle visibility,
and a Notice on every unsupported visibility call without X11.
Run `windowVisible --display` on a desktop (Xvfb on Linux) to check hidden launch,
hidden secondary creation, requested state, occlusion, continuing updates, stopped
drawing, no quit when every window is hidden, and repeated show/hide. It starts
borderless, changes decoration while hidden, and checks hidden bringToFront,
including a Notice on every call directing the caller to setVisible(true).
It hides from App::draw with synchronized updates, and from draw and onRender
listeners with independent updates, checking that none of those frames completes. On X11 it also
counts native swaps, including a hide from afterFrame immediately before native
presentation, and checks that no map request occurs before first show or
from hidden bringToFront. X11 map/unmap assertions poll for up to two seconds
to allow WM processing. An EVENT_DRIVEN case requests one redraw before hiding,
then checks that showing presents without another app redraw request. X11 also
reads the shown window's new blue pixels, allows one post-map redraw after an
early present, and accounts for two coalesced frames per visible size change. Its
final-size check requires a matching completed present after the last
ConfigureNotify, including same-size notifications, so a pre-hide frame cannot
satisfy it. A same-update show/hide must converge to unmapped within 500 ms;
the map completes before the queued withdrawal. The X11 visSeq cases run
`H SH S H S`, `H S/H S H S` (hide on the next update), and ten consecutive-update
toggles ending both visible and hidden. Each sequence polls through normal updates
for up to two seconds and checks stable native map state against `isVisible()`
and absence of IconicState in WM_STATE when present. UnmapNotify logging records
whether withdrawal completion came from the real client event or a synthetic one.
The native-gates seam also delivers MapNotify after the 500 ms operation timeout
and requires convergence to hidden, including a repeated hide; its mutation
removes late-map reconciliation. The nativeWindow probe checks requested hiding
immediately, then allows two seconds of normal dispatch for native convergence.
`--start-visible`
checks visible launch followed by hiding; `--fullscreen` checks hidden fullscreen
creation and repeated showing. Without an X11 window manager, it requires the
shown window to remain windowed and still complete every visibility phase.
Each display mode prints `windowVisible verdict:
PASS` or `FAIL`, including from macOS cleanup before process termination.

Device checks: run these modes on macOS, Windows, GNOME/XWayland and Pi X11/EGL.
On macOS also check the last window's close button with quitOnClose on and off,
Cmd+Q / app-menu Quit, and supervised logout. Hiding during a native fullscreen
transition or a modal loop is outside this probe's ordinary-use coverage.


`nativeWindow --display --fullscreen` exercises #1268 on X11 with an EWMH
window manager: borderless secondary creation with hidden fullscreen intent,
app-requested entry/exit, external EWMH entry/exit for main and secondary windows,
and hide/show replay of the latest WM state. It checks native query, mapped
geometry, and replay intent after normal property dispatch. Run both GLX and
`-DTC_NATIVE_EGL=ON` builds. Bare Xvfb cannot fullscreen; this mode needs a WM
and is deliberately omitted from the default display-test modes. Use a private
Xvfb for any local WM, with the display specified explicitly; never replace the
owner's desktop WM. macOS/Windows fullscreen and decoration appearance remain
device-round checks.
