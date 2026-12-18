# tcxLua tests

Headless console test (no window). Lua files are written to a temp directory at
runtime.

XML bindings: empty-text serialization, escaped text and attribute round trips
through `Xml` and `parseXml` using the vendored pugixml.
JSON/XML saves check `SaveResult:ok()` for successful writes and failed writes
to an existing directory.

Error-contained entry points (`tcx::lua::Bindings::call` / `tcx::lua::Bindings::runFile`):

- a syntax error, a missing file and a top-level `error()` in `runFile`, and a
  runtime `error()`, an index of nil, a nil function, a non-function value and
  `string.char(340)` in `call`, each return `false` without throwing; the state
  stays usable afterwards;
- syntax-error messages contain the file name; missing/unreadable files log an
  error, while empty files and files under Japanese paths load successfully;
- a valid file and a valid call return `true`, and call arguments arrive;
- repeated failing calls each log an error;
- the bundled `sketch.lua` accepts ordinary keys and ignores Shift / arrow keys;
- sol2's default script error handler still throws `sol::error`.

Lua `Node` surface (`TC_LUA_SKIP`):

- `Node.callAfterAsync`, `Node.callEveryAsync`, `Node.cancelAsyncTimer` and
  `Node.cancelAllAsyncTimers` are nil;
- `Node().callAfter`, `Node().callEvery` and `Node().cancelTimer` are still
  there.

The `Node` checks read the generated bindings (`src/generated/`), so they pass
once the bindings are regenerated from a `reference-data.json` that carries
`lua_skip` (see `tools/luagen-types/README.md`).

CI (`examples/build_all.py --addon-tests-only`) builds and runs this on every
push/PR; a non-zero exit fails the job. Run it locally with:

```bash
trusscli run -p .          # from this directory
```

The harness also runs the engine-only regressions in `engine/`.
They generate their inputs locally and need no display. `luaLoadBounds`
checks large streamed text, finalizers and lint diagnostics, suggestion,
depth and failure handling. It also generates a valid dumped chunk and checks
that lint rejects it with an error naming binary input and text mode, while
accepting text. Both bundled engines are supported (`-DUSE_LUAJIT=ON` selects
LuaJIT).

The full addon harness checks `runFile` binary rejection, clear diagnostics,
stack restoration and text execution. Startup and reload share this entry
point: a same-path text → binary → text replacement must reject the binary and
recover when text is restored. It also checks that standard `load`, `loadstring`
(where present), `loadfile`, `dofile` and `require` still accept engine-produced
binary chunks in a state from `createState`.

The PUC targets `lintGlobalLifetime` and `lintScanLifetime` retain the lookup/GC
and throwing-container-move regressions. Configure with ASan flags to check
those lifetimes. Tests of the removed binary-buffer and reader patches were
removed with those patches.

The shared `bindings.lua` checks all 55 approved non-event additions and the
Mat3/Mat4 fractional setters. It runs headless here and under a GPU context in
bindcheck: EasyCam round trips and fluent returns, image/pixel transformations,
debug names, successful/failed LoadResult values, writable PCM fields,
AudioEngine setup overloads and diagnostics, and MicInput startup/cancellation.
Audio uses the Null backend; the zero-argument engine setup may fail when no
system default device is available. No assertion depends on device timing.

`data/samples.flac` is an 8-frame mono PCM16 fixture at 8 kHz, generated locally
with libsndfile: `[0, .25, .5, .75, 0, -.25, -.5, -.75]`. The tests need no
encoder or external audio files. Bindcheck additionally checks instanced shader
drawing and rebuilt image textures by reading Fbo pixels under Xvfb/Mesa.

GC regressions drop the original owner and collect twice: sample views retain
their SoundBuffer and stay mutable, all three EasyCam fluent methods return the
owning Lua self, and playing-sound entries survive collection of their snapshot
table without aliasing another snapshot. Image/Pixels also crop a 2x1 source at
INT_MAX to check clamp-to-edge behavior with a small allocation.

## Event listener regressions

The headless harness checks closure captures through GC, ignored handles,
owner cleanup, immediate and queued disconnect, disconnect during delivery,
reload, App exit, Lua state close, main-thread delivery, and retained payloads.
It runs real Image/SoundBuffer asynchronous decoders with explicit worker
completion and main-thread delivery, plus injected payloads for
MicInput/AudioEngine notifications and console input. All four Tween completion
events are exercised. Audio-thread callback registrations remain absent.

Run the suite with both the default Lua engine and `-DUSE_LUAJIT=ON` in a
separate build directory.
