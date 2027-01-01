# TrussC Addons

## Using Addons

An addon is a library folder named `tcxXxx`. Use one by writing its name in `addons.make` and running `trusscli update`. This guide covers using addons, writing one and publishing it to the registry.

For example, add OSC support:

```make
# addons.make
tcxOsc
```

```sh
trusscli update
```

List one addon per line; `#` starts a comment. For physics addons, Box2D v2 and v3 cannot be used together (see [Bundled Addon Details](#bundled-addon-details)).

### CMakeLists.txt (Reference)

CMakeLists.txt is shared across all projects. No editing required.

The generated file uses `../../../core` as a fallback and checks that
`cmake/trussc_app.cmake` exists before including it. Configure with
`cmake --preset <host>` (`macos`, `linux`, or `windows`). For a manual configure
outside the repository, pass `-DTRUSSC_DIR=<TrussC-root>/core`. If the core cannot
be found, the error also suggests `trusscli update` to regenerate the presets.

`trussc_app()` automatically:

- Gets project name from folder name
- Collects and builds `src/*.cpp`
- Links TrussC
- Adds addons from `addons.make`
- Configures macOS bundle, icons, etc.

---

## Design Philosophy

TrussC project structure is based on **"CMakeLists.txt is shared across all projects, users only edit addons.make"**.

### Why This Design

- **Simple**: Only one project-specific file to edit: `addons.make`
- **Easy maintenance**: No need to modify CMakeLists.txt
- **Hard to get wrong**: Clear what file to edit

### Files Users Edit

| File | Purpose | When to Edit |
|------|---------|--------------|
| `addons.make` | Specify addons to use | When adding/removing addons |
| `local.cmake` | Project-specific CMake config (optional) | When linking system libraries or adding project-specific build settings |
| `src/*.cpp` | Application code | Always |

### Files Users Don't Edit

| File | Reason |
|------|--------|
| `CMakeLists.txt` | Shared across all projects. `trussc_app()` handles everything automatically |

### Addons vs `local.cmake`

Not every dependency needs to be an addon. If a library is only used by one project, use `local.cmake` instead:

```cmake
# local.cmake - project-specific dependencies
find_package(PkgConfig REQUIRED)
pkg_check_modules(EXIV2 REQUIRED exiv2)
target_include_directories(${PROJECT_NAME} PRIVATE ${EXIV2_INCLUDE_DIRS})
target_link_directories(${PROJECT_NAME} PRIVATE ${EXIV2_LIBRARY_DIRS})
target_link_libraries(${PROJECT_NAME} PRIVATE ${EXIV2_LIBRARIES})
```

**Make it an addon** when the library needs a reusable wrapper (classes, helper functions) or when multiple projects will use it. **Use `local.cmake`** when you just need to link a system library with no wrapper code.

See [BUILD_SYSTEM.md](BUILD_SYSTEM.md#6-project-local-cmake-config-localcmake) for details.

---

## Installing Existing Addons

### Bundled Addons

Addons included with TrussC:

| Addon | Description |
|-------|-------------|
| tcxBox2d | Box2D v2.4, frozen; existing projects |
| tcxBox2d3 | Box2D v3.2, experimental |
| tcxCurl | HTTPS client (libcurl) |
| tcxGltf | glTF 2.0 / GLB model loader (cgltf) |
| tcxHap | Hap video codec for fast GPU playback |
| tcxImGui | Dear ImGui integration |
| tcxInputReplay | Input recording and replay with a Node toolbar, ring capture and scene marks (experimental) |
| tcxLut | 3D LUT color grading |
| tcxObj | Wavefront OBJ model import/export |
| tcxOsc | OSC (Open Sound Control) protocol |
| tcxQuadWarp | Quad warp / projection mapping |
| tcxTls | TLS/SSL communication (mbedTLS) |
| tcxWebSocket | WebSocket client and server |

### Third-Party Addons

1. Place addon in `addons/` folder
2. Add to `addons.make`

```
tc_v0.0.1/
└── addons/
    ├── tcxBox2d/        # Box2D v2.4, frozen
    ├── tcxBox2d3/       # Box2D v3.2, experimental
    ├── tcxOsc/          # Official
    └── tcxSomeAddon/    # Third-party
```

---

## Creating Addons

### Folder Structure

```
addons/tcxMyAddon/
├── src/                     # Addon code (.h + .cpp together)
│   ├── tcxMyAddon.h         # Main header (includes everything)
│   ├── tcxMyClass.h
│   └── tcxMyClass.cpp
├── libs/                    # External libraries (git submodule, etc.)
│   └── somelib/
├── example-basic/           # Example (same level as src, example-xxx format)
│   ├── src/
│   │   ├── main.cpp
│   │   └── tcApp.cpp
│   ├── addons.make          # Addons used by this example
│   └── CMakeLists.txt       # Shared template
├── tests/                   # Optional console test harness (run by CI)
├── tests-<name>/            # Optional extra harness, e.g. one needing a heavy dependency
└── CMakeLists.txt           # Optional (only for FetchContent, etc.)
```

**Key Points:**
- `src/`: Addon's own code. Keep `.h` and `.cpp` in the same place
- `libs/`: External source code, git submodules, etc.
- `example-xxx/`: Examples at same level as `src/`. CMakeLists.txt uses shared template
- `CMakeLists.txt`: Usually not needed. Create only for special processing like FetchContent
- `tests/`: Console test harness (`src/main.cpp`, non-zero exit fails). CI builds and runs it on every pull request; a `daily-only` marker file in the folder moves it to the daily run instead
- `tests-<name>/`: An extra harness next to `tests/`, for tests that need a heavy dependency the per-PR `tests/` avoids (e.g. tcxCurl: `tests/` is curl-free, `tests-curl/` links libcurl). Put a `daily-only` marker in it. This applies to addons inside this repository; CI for an external addon repository runs only its `tests/`

### When CMakeLists.txt Is Not Needed

Addons meeting these conditions don't need CMakeLists.txt:

- Complete with just `src/` sources
- No external libraries, or sources included in `libs/`
- No dependencies other than TrussC

### When CMakeLists.txt Is Needed

Box2D addons each fetch their own upstream version. The frozen v2 addon
`tcxBox2d/CMakeLists.txt` declares:

```cmake
include(FetchContent)
FetchContent_Declare(box2d
    GIT_REPOSITORY https://github.com/erincatto/box2d.git
    GIT_TAG v2.4.2)
```

The experimental v3 addon `tcxBox2d3/CMakeLists.txt` instead declares:

```cmake
cmake_minimum_required(VERSION 3.22)
include(FetchContent)
FetchContent_Declare(box2d3
    GIT_REPOSITORY https://github.com/erincatto/box2d.git
    GIT_TAG v3.2.0)
```

Both upstream versions export a `box2d` target. Each addon disables upstream
samples and tests, fetches its dependency, then links its own library to
`box2d` and `TrussC`. v3 requires C17. See the addon CMakeLists.txt files for
the complete configuration and [Bundled Addon Details](#bundled-addon-details) for version compatibility.

### Shipping a runtime file with the app (`tc_addon_bundle_file`)

When an addon needs a file beside the final executable at **runtime** — a
Windows sensor-SDK `.dll`, a macOS `.dylib`/framework or `.metallib`, a data
blob — register it from the addon's `CMakeLists.txt`:

```cmake
# tc_addon_bundle_file(<path> [MACOS_DEST <subdir>])

# Windows DLL beside the .exe:
if(WIN32)
    tc_addon_bundle_file("${CMAKE_CURRENT_SOURCE_DIR}/libs/sensor/sensor.dll")
endif()

# Generated Metal library into the app bundle's Resources (see tcxSyphon):
tc_addon_bundle_file("${CMAKE_CURRENT_BINARY_DIR}/default.metallib" MACOS_DEST Resources)
```

TrussC copies the file into whatever app consumes the addon — `.app/Contents/<MACOS_DEST>`
(default `Resources`) on macOS, next to the executable on Windows/Linux — with
no need to know the app target's name. For generated files, `add_dependencies()`
your addon target on the generator so the file exists before the copy runs.

### Shaders (`trussc_compile_shaders`)

An addon with its own shaders keeps the `.glsl` sources in the addon (for
example `src/shaders/`) and compiles them from its `CMakeLists.txt` with the
same function apps and TrussC core use:

```cmake
# trussc_compile_shaders(<target> <source dir> [OUTPUT_DIR <dir>])
trussc_compile_shaders(${ADDON_NAME} "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders")
target_link_libraries(${ADDON_NAME} PUBLIC ${ADDON_NAME}_shaders) # INTERFACE for header-only addons
```

Every `*.glsl` under the source dir becomes `<name>.glsl.h` next to it (or in
`OUTPUT_DIR`), compiled with sokol-shdc for every backend TrussC targets
(Metal for macOS / iOS / the iOS simulator, HLSL, GLSL 4.30, GLSL ES 3, WGSL).
The shader target carries the include directory and generation dependency,
so the addon and every target that links it wait for the headers. Use
`INTERFACE` instead of `PUBLIC` for a header-only addon. Include the header
from your code (`#include "shaders/myShader.glsl.h"`, relative to the
including file, or `#include "myShader.glsl.h"` via the shader target). The
headers are build output: don't commit them (the repository ignores `*.glsl.h`)
and don't ship a pre-generated copy.
An addon with shaders therefore needs a `CMakeLists.txt`.

### Main Header (tcxMyAddon.h)

```cpp
// =============================================================================
// tcxMyAddon - Addon description
// =============================================================================

#pragma once

// Include all headers
#include "tcxMyClass.h"
#include "tcxAnotherClass.h"
```

### Class Implementation Example

```cpp
// tcxMyClass.h
#pragma once

#include <TrussC.h>

namespace tcx::myaddon {

class MyClass {
public:
    void setup();
    void update();
    void draw();

private:
    // ...
};

} // namespace tcx::myaddon
```

### Events, Threads and Teardown

If your addon owns a thread or fires events from one, a callback can touch an object the app already destroyed. Keep worker state in a `shared_ptr<State>` captured by the worker, and stop and wait in the destructor. See [Audio listener lifetime example](#audio-listener-lifetime-example) for the lifetime pattern.

- Put asynchronously used buffers, mutexes, queues, rings, OS handles and devices in one heap `State`, held by the public handle's `shared_ptr<State>`. Workers capture only that state, never `this`; use a `weak_ptr` for a delivery target.
- `stop()` and destruction request stop and wait for completion from another thread. On the worker's own thread they return without waiting, and the worker retains the state until it finishes. Restart creates a new `State`; the old worker finishes with the old state.
- Guard queued callbacks against a destroyed receiver: `Deliver::Main` drops queued calls when the listener has died; `runOnMainThread(fn, weakToken)` accepts a `weak_ptr<atomic<bool>>` and drops delivery if it is expired or false. These tokens do not wait for callbacks already running. Workers enqueue and return; they must never wait for the main thread.
- C callbacks receive the `State` as `user_data`; keep it alive until the API's unregister/stop has returned. On Web without pthreads, nothing waits: callbacks resolving after stop inspect the state's stopped flag and drop their work.
- Add no teardown timeout. Where an existing bounded wait expires, log and return while the worker keeps the state; never free it underneath a callback.

### Process and Thread lifetime

For addon workers, retain shared state until work ends (see [Events, Threads and Teardown](#events-threads-and-teardown)).

Process-wide owners (audio engine, stream worker, MCP state, console channel, global recorder and main-thread queue) must remain usable during exit: allocate them once and retain them through a static pointer without deleting them. A hot reload guest still stops its workers before unloading.

`Thread` retains its ofThread-compatible subclass contract: call `waitForThread()` in the subclass destructor. It joins from another thread; on itself it requests stop by default and returns, and the base destructor detaches. A self-destroyed worker must then access no members.

### Event delivery and teardown barriers

Disconnecting a listener does not wait for callbacks on another thread. Keep worker state alive as described in [Events, Threads and Teardown](#events-threads-and-teardown).

Addons often fire an `Event<T>` from a thread they own (a receive thread, a device callback), or listen to one that fires off the main thread (`AudioEngine::audioOut`). `Event` guarantees the first point below; the component that owns the thread takes care of the rest:

1. **Same thread:** a listener removed during `notify()` on the notifying thread is not called again, also not later in the same pass. A listener added during a pass starts from the next `notify()`.
2. **Across threads, `Event` does not wait.** `disconnect()` (or destroying the `EventListener`) returns while the callback may still be running on the other thread. Two safe patterns:
   - The receiver listens with `Deliver::Main`: the callback runs on the main thread, and a queued call is dropped if the listener has died.
   - For latency-critical sources such as audio, **the component that owns the thread provides a "stop and wait for in-flight callbacks" barrier and calls it during teardown**: `AudioEngine::waitForAudioCallbacks()` for `audioOut` / `audioIn`, the async timer scheduler for `callAfterAsync` / `callEveryAsync` (`cancelAllAsyncTimers()`, also run from `~Node`), and `TcpClient::disconnect()`, which joins the receive thread. If your addon owns a thread that fires events, give it such a stop-and-wait, and let it return at once when it is called from that thread itself.

### Barrier order and callback completion

For cross-thread event teardown (see [Event delivery and teardown barriers](#event-delivery-and-teardown-barriers)):

1. **Order:** the barrier runs before the state the callback touches is destroyed. Call it from the most-derived class's destructor (or from an explicit `close()` / `stop()`), not from a base-class destructor: by the time a base-class destructor runs, the derived members are already gone.
2. **A listener must return.** The framework's own teardown (an App's `audioOut()` / `audioIn()` on exit, hot reload or window close) waits for a listener in flight without a time limit: one that never returns hangs the app, with an error in the log after one second, rather than letting the App be destroyed under it. The public `AudioEngine::waitForAudioCallbacks()` gives up after one second and returns `false` instead. Either way, a listener on the audio thread (or any thread you stop this way) must not wait on the main thread or on a lock the tearing-down thread may hold.

### Audio listener lifetime example

An addon listener retains its state through any callback still in flight. The barrier must run before callback state is destroyed; see [Event delivery and teardown barriers](#event-delivery-and-teardown-barriers). This standalone example uses TrussC's usual `using namespace tc;` setup:

```cpp
// tcApp.h
#include "TrussC.h"

using namespace tc;

class Scope {
    struct State {
        std::vector<float> ring;
        void push(const AudioOutBuffer& b) {
            // Consume b here; publish analysis through a synchronized buffer.
        }
    };
public:
    Scope() {
        // Audio thread (Inline): no Nodes/GPU; share via atomics/lock/ring; visualize in update() via getAnalysisBuffer().
        listener_ = AudioEngine::getInstance().audioOut.listen(
            [state = state_](AudioOutBuffer& b) { state->push(b); },
            audio::priority::Monitor);
    }
    ~Scope() {
        listener_.disconnect();
        if (!AudioEngine::getInstance().waitForAudioCallbacks()) {
            logError("Scope") << "Audio callback still running; it retains its state";
        }
    }
private:
    std::shared_ptr<State> state_ = std::make_shared<State>();
    EventListener listener_;
};

class tcApp : public App {
    Scope scope;
};
```

### Warning Once

To log a warning only the first time (an unsupported format, a missing device), gate it with a `OnceGate` instead of a `static bool warned` flag. `isFirstTime()` is true the first time; give the constructor an interval in seconds to make it true again once that much time has passed since the last true. It is thread-safe and lock-free, so audio and worker threads can use it too:

```cpp
// tcApp.h
#include "TrussC.h"

using namespace tc;

class tcApp : public App {
public:
    void update() override;
};
```

```cpp
// tcApp.cpp
#include "tcApp.h"

void tcApp::update() {
    static OnceGate unsupportedWarned;
    if (unsupportedWarned.isFirstTime()) {
        logWarning("tcxMyAddon") << "format not supported; skipping";
    }

    static OnceGate queueFull{5.0};               // at most once per 5 s
    if (queueFull.isFirstTime()) {
        logWarning("tcxMyAddon") << "queue full, dropping frames";
    }
}
```

For a warning that should fire once per object (once per connection, say), make the gate a member of that object: `OnceGate timeoutWarned_;`.

### Holding on to Nodes

An addon that keeps a `Node` beyond a single call (a target to follow, a selection, a root to draw) stores it as `std::weak_ptr<Node>`, or as `Node::Ptr` when the addon means to own it, never as a raw `Node*`. The app can remove and free the node at any time, and a raw pointer then dangles. Call `lock()` for each use and keep the returned `shared_ptr` while you work with the node. `tcxNodeInspector` keeps its attached root, drag target and selection this way.

---

## Naming Conventions

### Addon Names

| Item | Convention | Example |
|------|------------|---------|
| Folder name | `tcx` + PascalCase | `tcxBox2d`, `tcxGui` |
| Library name | Same as folder name | `tcxBox2d` |
| Main header | `AddonName.h` (Box2D v3 keeps the v2 header name) | `tcxBox2d.h` |

### Namespaces

```cpp
namespace tcx::addonname {
    // ...
}
```

| Addon | Namespace |
|-------|-----------|
| tcxBox2d (v2, frozen) | `tcx::box2d` |
| tcxBox2d3 (v3.2, experimental) | `tcx::box2d` |
| tcxGui | `tcx::gui` |
| tcxOsc | `tcx::osc` |

Each addon gets its **own sub-namespace** `tcx::<addonname>`, so two addons can each define a `World` / `Client` / `Message` without clashing. Users opt in either way:

```cpp
using namespace tcx;        // then qualify by addon:  osc::Receiver
using namespace tcx::osc;   // then bare:              Receiver
```

**Note:** TrussC core uses `tc::`; addons use `tcx::<addonname>`. Addons still shipping in flat `tcx::` or legacy `trussc::` keep temporary silent compat aliases until v1.0.0 — see `tcxOsc` for the migration pattern.

### File Names

| Type | Convention | Example |
|------|------------|---------|
| Header | `tcx` + PascalCase + `.h` | `tcxBox2dWorld.h` |
| Implementation | `tcx` + PascalCase + `.cpp` | `tcxBox2dWorld.cpp` |

### Class Names

No prefix within namespace:

```cpp
namespace tcx::box2d {
    class World { ... };    // OK: tcx::box2d::World
    class CircleBody { ... }; // OK: tcx::box2d::CircleBody
}
```

---

### Bundled addon API names

Use each addon's namespace and current headers; renamed types and deprecated aliases are listed in [MIGRATION_0_9.md](MIGRATION_0_9.md#bundled-addon-api-names-for-v10).

## Dependencies

### Depending on Other Addons

Use `use_addon()` in the addon's CMakeLists.txt:

```cmake
# tcxMyAddon depends on tcxBox2d
add_library(${ADDON_NAME} STATIC ...)

use_addon(${ADDON_NAME} tcxBox2d)

target_link_libraries(${ADDON_NAME} PUBLIC TrussC)
```

When users add `tcxMyAddon` to `addons.make`, tcxBox2d is automatically included too.

### Depending on External Libraries

Use FetchContent:

```cmake
include(FetchContent)

FetchContent_Declare(
    somelib
    GIT_REPOSITORY https://github.com/example/somelib.git
    GIT_TAG v1.0.0
)

FetchContent_MakeAvailable(somelib)

target_link_libraries(${ADDON_NAME} PUBLIC somelib)
```

---

## addon.json Specification

Every addon repository should contain an `addon.json` file at the root. The file declares metadata used by the registry crawler, the TrussC website, and `trusscli`.

All fields are optional — an empty `{}` is valid and signals "this is a TrussC addon". Filling in fields like `license` and `description` improves how the addon appears in listings.

### Example

```jsonc
{
  "schemaVersion":  1,
  "name":           "tcxFoo",
  "description":    "Short one-line summary",
  "version":        "0.1.0",
  "author":         "Your Name <you@example.com>",
  "license":        "MIT",
  "trussc_version": ">=0.5.0",
  "category":       "physics",
  "screenshot":     "docs/preview.png",
  "demo_url":       "https://trussc.org/sketch/?example=tcxFoo",
  "platforms":      ["macos", "windows", "linux", "web"],
  "keywords":       ["2d", "collision"],

  "dependencies": [
    "tcxCurl",
    { "name": "tcxBox2d", "tag":    "v0.2.0" },
    { "name": "tcxOsc",   "branch": "main" },
    { "name": "tcxBaz",   "commit": "a1b2c3d" },
    { "name": "tcxBar",   "url":    "https://github.com/user/tcxBar" }
  ]
}
```

### Fields

| Field | Type | Description |
|-------|------|-------------|
| `schemaVersion` | integer | Manifest schema version. Write `1`; omitted versions are treated as `1`. Newer versions produce a warning and known fields are still read. |
| `name` | string | Addon name. Should match the repository name. If omitted, the registry uses the repo name. |
| `description` | string | One-line summary. Used in registry listings and `trusscli addon list`. |
| `version` | string | Self-reported version (e.g., `"0.1.0"`). If empty, the crawler falls back to the latest git tag. |
| `author` | string | Author name, optionally with email (`"Name <email>"`). |
| `license` | string | SPDX identifier (e.g., `"MIT"`, `"GPL-3.0"`). Missing values display as `"Unknown"`. |
| `trussc_version` | string | TrussC version range this addon targets (e.g., `">=0.5.0"`). |
| `category` | string | Top-level grouping. See [Categories](#categories). Unknown or omitted values fall back to `"misc"`. |
| `screenshot` | string | Relative path or absolute URL to a preview image. Relative paths are resolved against the repo's default branch. |
| `demo_url` | string | Link to a live demo (e.g., a TrussSketch page or a web build). |
| `platforms` | string[] | Supported platforms. Canonical names: `"macos"`, `"windows"`, `"linux"`, `"web"`, `"ios"`, `"android"`. An empty array or an omitted field means supported everywhere. Raspberry Pi uses `"linux"`. |
| `keywords` | string[] | Free-form tags for fine-grained filtering inside a category (e.g., a `graphics` addon may use `"shader"`, `"glitch"`, `"color-grading"`). |
| `dependencies` | (string \| object)[] | Other addons this addon depends on. See below. |

### Categories

`category` is a single string from the fixed set below. The set is intentionally small so addons stay easy to browse; use `keywords` for sub-classification within a category (e.g., `category: "graphics"` + `keywords: ["shader", "post-fx"]`).

| Value | Covers |
|-------|--------|
| `3d` | 3D models, geometry, mesh utilities, scene graph |
| `ai` | LLM clients, generative AI, prompt tooling |
| `algorithms` | General algorithms (sorting, graph, search, etc.) |
| `animation` | Keyframes, tweening, easing, motion |
| `bridges` | Other-language/runtime interop (Lua, Julia, Python) |
| `computer-vision` | OpenCV wrappers, marker / face / pose detection |
| `game` | Game-specific systems (ECS, entity AI) |
| `graphics` | Drawing, shaders, post-effects, color grading, image filters / format I/O |
| `gui` | UI widgets, IME, ImGui-style integration |
| `hardware` | Arduino, MIDI, sensors, IMU, embedded I/O |
| `machine-learning` | Classical ML, on-device inference engines |
| `network` | TCP/UDP/OSC/MQTT/NDI and other transport-layer protocols |
| `physics` | Rigid body, soft body, fluid simulation |
| `sound` | Audio synthesis, playback, DSP |
| `typography` | Font loading, text shaping/rendering |
| `utilities` | File I/O, settings, logging, generic helpers |
| `video` | Video playback, capture, codecs |
| `web` | HTTP, WebView, JS bridge (Emscripten), OAuth flows |
| `misc` | Fallback only — the crawler maps unknown / omitted categories here. Do not declare `"misc"` explicitly. |

Pick the single best fit. If two seem equally valid, prefer the category that matches the addon's primary functionality (what users would search for first).

### Dependencies

Each entry is either a plain string (addon name only, resolved through the registry at its default branch) or an object with optional pinning:

```jsonc
{ "name": "tcxBox2d", "tag":    "v0.2.0" }   // pinned to a tag
{ "name": "tcxOsc",   "branch": "main"   }   // pinned to a branch
{ "name": "tcxFoo",   "commit": "a1b2c3d" }  // pinned to a commit
{ "name": "tcxBar",   "url":    "https://github.com/user/tcxBar" }  // off-registry
```

Rules:

- `tag`, `branch`, and `commit` are mutually exclusive. If more than one is set, `commit` wins (with a warning).
- `url` is optional; it lets you depend on addons that are not in the registry (including non-GitHub hosts).
- When `trusscli addon clone` resolves dependencies, it walks the graph recursively. Circular dependencies are detected and aborted.

### Notes on Optional Fields

- An addon.json with only `{}` is enough to be picked up by the crawler. Filling in `license`, `description`, and `screenshot` is strongly recommended for discoverability.
- `name` is informational only — the registry always uses the repository name as the canonical identifier.

---

## Registry & Distribution

Addons are discovered automatically through GitHub topics. The official registry lives at:

**Repository:** [`TrussC-org/trussc-addons`](https://github.com/TrussC-org/trussc-addons)
**Registry JSON:** Published on the `gh-pages` branch via GitHub Pages.

### Discovery Conditions

A repository is included in the registry when **all** of the following are true:

1. It has the GitHub topic `trussc-addon`.
2. Its name matches `tcx[A-Z]...` (e.g., `tcxFoo`).
3. It contains an `addon.json` file at the root (empty `{}` is acceptable).
4. It is not `private` and not `archive`d.

GitHub topics are **not** inherited by forks, so forks only appear in the registry if the forker explicitly adds the topic. This means the upstream original is referenced by default, and intentional forks can coexist.

### Registry Entry Schema

Each addon entry in `registry.json` looks like:

```jsonc
{
  "name": "tcxLua",
  "owner": "ffunatsu",                 // GitHub user/org. Empty for bundled.
  "url": "https://github.com/ffunatsu/tcxLua.git",
  "bundled": false,                    // true if shipped inside TrussC core
  "version": "0.1.0",
  "latest_tag": "v0.1.0",
  "description": "...",
  "author": "...",
  "license": "MIT",
  "trussc_version": ">=0.5.0",
  "screenshot": "https://github.com/.../raw/HEAD/docs/preview.png",
  "demo_url": "https://...",
  "platforms": ["macos", "windows", "linux", "web"],
  "keywords": ["..."],
  "dependencies": [...]
}
```

### Display Convention for Name Collisions

Two different repos can produce addons with the same `name` (for example, a bundled `tcxLua` and a community `ffunatsu/tcxLua`). The registry intentionally keeps both. Consumers (trusscli, the website) should display them as:

- `bundled: true` → plain `tcxLua`
- `bundled: false` → `owner/name` (e.g. `ffunatsu/tcxLua`)

`trusscli addon clone <name>` should accept both forms; a bare `<name>` that maps to multiple entries should prompt the user to disambiguate with `<owner>/<name>`.

### Addon Author Checklist

To make your addon discoverable:

1. Name it `tcxXxx` (camelCase after `tcx`).
2. Add `addon.json` at the repo root (even `{}` works to opt in).
3. Add the `trussc-addon` topic on the GitHub repo settings page.
4. Make sure the repo is public and not archived.

---

## Bundled Addon Details

Choose one Box2D version per project: v2 and v3 share `tcx::box2d` and `<tcxBox2d.h>`, so they cannot be linked together. There is no API for combining them. New projects use `tcxBox2d3`; existing v2 projects keep `tcxBox2d`.

### tcxBox2d — frozen Box2D v2

`tcxBox2d` provides frozen Box2D v2.4 physics for existing projects; use
`tcxBox2d3` for new projects. Its World steps automatically, with body nodes
or RigidBody2D and ColliderRenderer2D Mods. Select `tcxBox2d` in `addons.make` for v2. Box2D v2 and v3 cannot be used together (see [Bundled Addon Details](#bundled-addon-details)).

Set up a v2 World inside `tcApp`:

```cpp
// tcApp.h
box2d::World world;
// tcApp.cpp
void tcApp::setup() {
    world.setup(Vec2(0, 300));
}
```

Include `<tcxBox2d.h>` and use namespaces `tc` and `tcx`.
See the [v2 README](../../addons/tcxBox2d/README.md) for bodies and events.

### tcxBox2d3 — experimental Box2D v3.2

`tcxBox2d3` provides experimental Box2D v3.2 physics for new projects, using
namespace `tcx::box2d` and header `<tcxBox2d.h>`. Select only `tcxBox2d3` in
`addons.make` (see the compatibility note in [Bundled Addon Details](#bundled-addon-details)).

Step the v3 World explicitly inside `tcApp` (namespaces `tc` and `tcx`):

```cpp
// tcApp.h
box2d::World world;
// tcApp.cpp
void tcApp::setup() {
    world.setup();
}
void tcApp::update() {
    world.update();
}
```

RigidBody2D Mods own bodies and expose post-step contact, sensor and hit
events. Shapes use v3 ids; World supplies mouse drag helpers. See the
[v3 README](../../addons/tcxBox2d3/README.md) and
[falling bodies example](../../addons/tcxBox2d3/example-basic/src/tcApp.cpp).

### tcxCurl

HTTPS client using libcurl on desktop and JavaScript fetch with Asyncify on Web.

**Features:**
- HTTP/HTTPS GET, POST, PUT, DELETE
- Header and body handling
- Synchronous requests (Web suspends through Asyncify)

### tcxGltf

glTF 2.0 / GLB model loader using cgltf.

**Features:**
- Load glTF 2.0 and GLB files
- Embedded textures, materials (PBR)
- Mesh, skeleton, animation support

### tcxHap

Hap video codec for fast GPU-accelerated playback.

`tcx::hap::Player::getPixels()` is always empty. For pixels, draw the video into an
Fbo and check the return value of `fbo.readPixels(pixels)`; see
[tcxHap README › Read Hap frames as pixels](../../addons/tcxHap/README.md#read-hap-frames-as-pixels).

```cpp
// tcApp.h
// Allocate fbo to the movie dimensions after loading in setup().
tcx::hap::Player player;
Fbo fbo;
Pixels pixels;
// tcApp.cpp
void tcApp::draw() {
    fbo.begin();
    player.draw(0, 0);
    fbo.end();
    if (fbo.readPixels(pixels)) {
        logNotice() << pixels.getWidth();
    }
}
```

Playback requires GPU support for the movie's BC-compressed texture format.
On iOS, TrussC's Metal backend enables BC texture formats when the GPU reports
BC support. Where BC is not supported, for example on the Simulator, loading
fails cleanly with `Compressed texture format not supported on this GPU`,
without a crash. See
[tcxHap GPU requirements](../../addons/tcxHap/README.md#gpu-requirements).
There is no API that enables BC formats on unsupported hardware; check load success:

```cpp
// tcApp.h: tcx::hap::Player player;
void tcApp::setup() {
    if (!player.load("movie.mov")) logError() << "Movie load failed";
}
```

`tcx::hap::Player::load()` resolves relative paths against the data folder via
`getDataPath()`, like `VideoPlayer::load()`. Absolute paths pass through;
there is no working-directory fallback.

```cpp
// tcApp.h: tcx::hap::Player player;
void tcApp::setup() {
    player.load("movies/clip.mov");
}
```

**Features:**
- Hap, Hap Alpha, Hap Q codecs
- GPU-side decompression (S3TC/DXT)
- Audio track: PCM (`sowt`, `twos`, `fl32`, `lpcm`; 16-bit integer or 32-bit
  float, sound description v0/v1/v2), AAC, MP3. Other PCM formats load
  without audio and log a warning.
- A/V sync: video time advances by wall-clock `dt * speed`. While audio is
  playing and speed is positive, it slews toward the audio position with a
  0.25 s time constant, smoothing the mixer's device-period position steps.
  Drift above `getResyncThreshold()` triggers hard re-sync; a threshold of
  0 or less disables hard re-sync while keeping the slew. After shorter
  audio ends, wall time carries video to its duration. The video drives the
  loop and restarts/resyncs audio at wraps. Absent audio, reverse and
  zero-speed playback use wall time alone.

### tcxImGui

Dear ImGui integration.

**Features:**
- Full Dear ImGui API
- Integrated with TrussC rendering pipeline

### tcxInputReplay

tcxInputReplay records one window's mouse, keyboard, touch and file-drop input to JSON Lines and replays it on its recorded schedule, for debugging interactive apps. Scene marks align playback when app timing changes. The addon is experimental, and the JSONL format may change in future versions.

```cpp
void tcApp::setup() {
    // F9 shows and hides the record/play toolbar
    addChild(make_shared<tcx::inputreplay::Toolbar>(KEY_F9));
}
```

See [tcxInputReplay README](../../addons/tcxInputReplay/README.md) for the toolbar, file and ring recording, playback scaling and MCP controls.

### tcxLut

3D LUT (Look-Up Table) color grading.

`tcx::lut::Lut3D::load()` resolves relative paths against the data folder via
`getDataPath()`, like `Image::load()`. Absolute paths pass through;
there is no working-directory fallback.

```cpp
// tcApp.h: tcx::lut::Lut3D lut;
void tcApp::setup() {
    lut.load("luts/grade.cube");
}
```

For allocation failure behavior, see the [tcxLut README](../../addons/tcxLut/README.md).

**Features:**
- Load .cube LUT files
- Apply color grading to Texture/Fbo

### tcxObj

Wavefront OBJ model import/export.

**Features:**
- Load .obj + .mtl files
- Phong-to-PBR material conversion
- Export meshes to OBJ format

Shapes with several materials load as several groups in first-use order;
`name` keeps the shape name and `materialName` identifies the MTL material.
MTL `d` / `Tr` controls alpha. Colorless OBJ files keep no vertex colors, so
`setColor()` works without a material. Group indices can shift as groups split;
`toMesh()` merges geometry and warns every call when material assignments differ.
Keep materials by drawing groups (`loader` is a `tcx::obj::Loader` member):

```cpp
void tcApp::setup() {
    loader.load("chair.obj");
}

void tcApp::draw() {
    for (auto& g : loader.getGroups()) {
        g.material.begin();
        g.mesh.draw();
        g.material.end();
    }
}
```

### tcxOsc

OSC (Open Sound Control) protocol send/receive.

**Features:**
- tcx::osc::Sender (send OSC messages)
- tcx::osc::Receiver (receive OSC messages)
- tcx::osc::Message, tcx::osc::Bundle (message construction)

### tcxQuadWarp

Quad warp / projection mapping.

**Features:**
- 4-corner perspective warping
- Interactive corner editing
- Save/load warp configuration

### tcxTls

TLS/SSL communication support (mbedTLS).

**Features:**
- Secure TCP communication
- Server certificate verification **required by default** (see [SECURITY_NOTES.md](../architecture/SECURITY_NOTES.md))
- Custom CA bundle via `setCACertificate()` / `setCACertificateFile()`
- Dev-only opt-out via `setVerifyNone()` (don't ship)
- TCP connect deadline: `setConnectTimeout(seconds)`, inherited from
  `TcpClient` (default `0` = the OS deadline; applies from the next connect)
- Handshake deadline: `setHandshakeTimeout(seconds)` (default 15 s, counted
  from the TCP connect; `0` = none). On expiry: `onError`, then
  `onConnect(false)` with "TLS handshake timeout"

### tcxWebSocket

WebSocket client and server.

**Features:**
- WebSocket client (ws:// and wss://)
- WebSocket server (`ws://`, native only) for browsers and native apps: see
  `tcWebSocketServer.h` and `example-webSocketServer`. For `wss://`, put a TLS
  reverse proxy in front
- Text and binary messages
- For `wss://`: TLS cert verification **on by default**. Use
  `setTlsVerifyNone()` or `setTlsCACertificate(pem)` on the client if needed
  (see [SECURITY_NOTES.md](../architecture/SECURITY_NOTES.md))
- TCP connect deadline: `setConnectTimeout(seconds)` (default `0` = the OS
  deadline; applies from the next connect), passed to the TCP/TLS transport
- Handshake deadline: `setHandshakeTimeout(seconds)` (default 15 s), one
  deadline counted from the TCP connect that covers the TLS handshake and the
  server's `101`. On expiry: `onError`, then `onClose`
- Events fire on the client's network threads; use `Deliver::Main` for
  listeners that touch the scene or GPU (see `tcWebSocketClient.h`)

## MCP tools in addons

Give addon tools `ReadOnly` for inspection or `Control` for mutations, then let the app select its permission level. Registration alone never starts a listener. Official addons declare a level on every tool; third-party authors choose levels for their tools. For example, register during addon setup:

```cpp
mcp::tool("tcx_example_reset", "Reset the simulation")
    .level(mcp::ToolLevel::Control)
    .bind(std::function<json()>([] { return json{{"reset", true}}; }));
```

Use `ReadOnly` for inspection and `Control` for mutations. Omitted `.level()`
means `Public`; use that only for data/actions intended for ordinary access,
or exclude development-only tools with a preprocessor guard. Only `tc_` is
reserved for core (registration is rejected); `tcx_` is free for everyone.
Register during addon setup regardless of the permission level, and let the app call
`mcp::setToolLevel(mcp::ToolLevel::ReadOnly)` (or `Control`) in `setup()`.
Registration alone never starts a listener. `Control` includes `ReadOnly`;
list/call checks use the current permission level regardless of registration order.

For development use `trusscli run --mcp` (`TRUSSC_MCP_DEV=ON`, Control).
A build without `--mcp` clears the switch. In an ordinary build,
`TRUSSC_MCP=1` or `TRUSSC_MCP_PORT` opens only loopback `tc_get_health`,
which reports `toolLevel`; it does not expose addon tools. `TRUSSC_MCP=0`
closes even dev builds. HOST/TOKEN environment settings are dev-only;
ordinary apps choose an address with `startHttpServer(port, host, token)`
before granting a level. The first server start decides the address.

Without a permission setting in code or a dev build, core and official addons expose nothing
beyond the loopback health exception. Third-party addons may register Public
tools; check the Verbose MCP tool list or `tools/list` after opting in to a
listener. The Notice log line reports the level and tool count. To log the
full name list, enable Verbose logging in `tcApp::setup()`:

```cpp
void tcApp::setup() {
    setLogLevel(LogLevel::Verbose);
}
```

See [AI_AUTOMATION.md](AI_AUTOMATION.md) for permission levels, custom Public
listeners, compatibility aliases, and the supervisor model.
