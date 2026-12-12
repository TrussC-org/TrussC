# TrussC Addons

TrussC can be extended with an addon system, similar to openFrameworks' ofxAddon.

---

## Table of Contents

1. [Design Philosophy](#design-philosophy)
2. [Using Addons](#using-addons)
3. [Installing Existing Addons](#installing-existing-addons)
4. [Creating Addons](#creating-addons)
5. [Naming Conventions](#naming-conventions)
6. [Dependencies](#dependencies)
7. [addon.json Specification](#addonjson-specification)
8. [Registry & Distribution](#registry--distribution)
9. [Bundled Addon Details](#bundled-addon-details)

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

## Using Addons

Create `addons.make` in the project folder and list addon names one per line.
The following physics choices use the same header with different APIs.

### Select Box2D v3 for a new physics project

`tcxBox2d3` provides experimental Box2D v3.2 physics. Select it alone: v2 and
v3 share `tcx::box2d` and `tcxBox2d.h`, and cannot be used together. There is
no API for combining the two addons in one project.

```make
# addons.make
tcxBox2d3
```

Include the shared header and step the v3 World explicitly:

```cpp
#include <TrussC.h>
#include <tcxBox2d.h>
using namespace tc;
using namespace tcx;
class tcApp : public App {
    box2d::World world;
    void setup() override { world.setup(); }
    void update() override { world.update(); }
};
```

### Select Box2D v2 for an existing physics project

`tcxBox2d` is frozen at Box2D v2.4. New projects should select `tcxBox2d3`;
existing v2 projects keep their v2 selection and API:

```make
# addons.make
tcxBox2d
```

The v2 World steps automatically:

```cpp
#include <TrussC.h>
#include <tcxBox2d.h>
using namespace tc;
using namespace tcx;
class tcApp : public App {
    box2d::World world;
    void setup() override { world.setup(Vec2(0, 300)); }
};
```

Other addons can be listed one per line in `addons.make`; `#` starts a comment.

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

## Installing Existing Addons

### Bundled Addons

Addons included with TrussC:

| Addon | Description |
|-------|-------------|
| tcxBox2d | Box2D v2.4, frozen; existing projects |
| tcxBox2d3 | Box2D v3.2, experimental; select without tcxBox2d |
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
    ├── tcxBox2d3/       # Box2D v3.2, experimental (choose one version)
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
the complete configuration. There is no API for loading both versions together.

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

**Asynchronous work owns everything it touches until it ends; the public class is the handle, and the worker never knows the handle's address.**

- Put asynchronously used buffers, mutexes, queues, rings, OS handles and devices in one heap `State`, held by the public handle's `shared_ptr<State>`. Workers capture only that state, never `this`; use a `weak_ptr` for a delivery target.
- `stop()` and destruction request stop and wait for completion from another thread. On the worker's own thread they return without waiting, and the worker retains the state until it finishes (`internal::KeptThreads`, in `tc/utils/tcKeptThreads.h`, keeps self-thread handles for a later join and detaches them on self-destruction). Restart creates a new `State`; the old worker finishes with the old state.
- Delivery uses liveness tokens: `Deliver::Main` carries one automatically; `runOnMainThread(fn, weakToken)` accepts the same `weak_ptr<atomic<bool>>` and drops delivery if it is expired or false. These tokens do not wait for callbacks already running. Workers enqueue and return; they must never wait for the main thread.
- C callbacks receive the `State` as `user_data`; keep it alive until the API's unregister/stop has returned. On Web without pthreads, nothing waits: callbacks resolving after stop inspect the state's stopped flag and drop their work.
- Add no teardown timeout. Where an existing bounded wait expires, log and return while the worker keeps the state; never free it underneath a callback.
- Process-wide owners (audio engine, stream worker, MCP state, console channel, global recorder and main-thread queue) must remain usable during exit: allocate them once and retain them through a static pointer without deleting them. A hot reload guest still stops its workers before unloading.

`tc::Thread` retains its ofThread-compatible subclass contract: call `waitForThread()` in the subclass destructor. It joins from another thread; on itself it requests stop by default and returns, and the base destructor detaches. A self-destroyed worker must then access no members.

Addons often fire an `Event<T>` from a thread they own (a receive thread, a device callback), or listen to one that fires off the main thread (`AudioEngine::audioOut`). `Event` guarantees the first point below; the component that owns the thread takes care of the rest:

1. **Same thread:** a listener removed during `notify()` on the notifying thread is not called again, also not later in the same pass. A listener added during a pass starts from the next `notify()`.
2. **Across threads, `Event` does not wait.** `disconnect()` (or destroying the `EventListener`) returns while the callback may still be running on the other thread. Two safe patterns:
   - The receiver listens with `Deliver::Main`: the callback runs on the main thread, and a queued call is dropped if the listener has died.
   - For latency-critical sources such as audio, **the component that owns the thread provides a "stop and wait for in-flight callbacks" barrier and calls it during teardown**: `AudioEngine::waitForAudioCallbacks()` for `audioOut` / `audioIn`, the async timer scheduler for `callAfterAsync` / `callEveryAsync` (`cancelAllAsyncTimers()`, also run from `~Node`), and `TcpClient::disconnect()`, which joins the receive thread. If your addon owns a thread that fires events, give it such a stop-and-wait, and let it return at once when it is called from that thread itself.
3. **Order:** the barrier runs before the state the callback touches is destroyed. Call it from the most-derived class's destructor (or from an explicit `close()` / `stop()`), not from a base-class destructor: by the time a base-class destructor runs, the derived members are already gone.
4. **A listener must return.** The framework's own teardown (an App's `audioOut()` / `audioIn()` on exit, hot reload or window close) waits for a listener in flight without a time limit: one that never returns hangs the app, with an error in the log after one second, rather than letting the App be destroyed under it. The public `AudioEngine::waitForAudioCallbacks()` gives up after one second and returns `false` instead. Either way, a listener on the audio thread (or any thread you stop this way) must not wait on the main thread or on a lock the tearing-down thread may hold.

An addon listener retains its state through any callback still in flight:

```cpp
class Scope {
    struct State {
        std::vector<float> ring;
        void push(const tc::AudioOutBuffer& b);
    };
public:
    Scope() {
        // Audio thread (Inline): no Nodes/GPU; share via atomics/lock/ring; visualize in update() via getAnalysisBuffer().
        listener_ = tc::AudioEngine::getInstance().audioOut.listen(
            [state = state_](tc::AudioOutBuffer& b) { state->push(b); },
            tc::audio::priority::Monitor);
    }
    ~Scope() {
        listener_.disconnect();
        if (!tc::AudioEngine::getInstance().waitForAudioCallbacks()) {
            tc::logError("Scope") << "Audio callback still running; it retains its state";
        }
    }
private:
    std::shared_ptr<State> state_ = std::make_shared<State>();
    tc::EventListener listener_;
};
```

### Warning Once

To log a warning only the first time (an unsupported format, a missing device), gate it with a `tc::OnceGate` instead of a `static bool warned` flag. `isFirstTime()` is true the first time; give the constructor an interval in seconds to make it true again once that much time has passed since the last true. It is thread-safe and lock-free, so audio and worker threads can use it too:

```cpp
static tc::OnceGate unsupportedWarned;
if (unsupportedWarned.isFirstTime()) {
    tc::logWarning("tcxMyAddon") << "format not supported; skipping";
}

static tc::OnceGate queueFull{5.0};               // at most once per 5 s
if (queueFull.isFirstTime()) {
    tc::logWarning("tcxMyAddon") << "queue full, dropping frames";
}
```

For a warning that should fire once per object (once per connection, say), make the gate a member of that object: `tc::OnceGate timeoutWarned_;`.

### Holding on to Nodes

An addon that keeps a `Node` beyond a single call (a target to follow, a selection, a root to draw) stores it as `std::weak_ptr<tc::Node>`, or as `Node::Ptr` when the addon means to own it, never as a raw `Node*`. The app can remove and free the node at any time, and a raw pointer then dangles. Call `lock()` for each use and keep the returned `shared_ptr` while you work with the node. `tcxNodeInspector` keeps its attached root, drag target and selection this way.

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
| tcxBox2d3 (v3.2, experimental; exclusive with v2) | `tcx::box2d` |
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

### Bundled addon API names for v1.0

Public types use the addon namespace: `tcx::osc::Sender`, `tcx::obj::Loader`,
`tcx::hap::Player`, `tcx::websocket::Client`, and `tcx::depthcamera::Frame`.
`tcx::midi::MidiIn`, `tcx::midi::MidiOut`, `tcx::quadwarp::QuadWarp`,
`tcx::lut::Lut3D`, and `tcx::lut::LutShader` keep their names. `tcx::lut::LutShader`
avoids a collision with the core `Shader` name.

Use `<tcxLut.h>`, `<tcxTls.h>`, and `<tcxWebSocket.h>` for those addons.
InputReplay's individual headers are scoped, for example
`<tcxInputReplay/Button.h>`; `<tcxInputReplay.h>` includes the toolbar.
Public addon headers spell framework references `trussc::`; application code
can continue to use `tc::` and `using namespace tc;`.

Old type names, flat aliases, and replaced entry points are deprecated until
v1.0.0. Use the addon namespace explicitly:

```cpp
void tcApp::setup() {
    tcx::osc::Message message("/color"); message.addRgba({255, 128, 0, 255});
}
```

`osc::Rgba` channels are OSC wire bytes, from 0 to 255, as in this example.
Use `tcx::imgui::setup/shutdown/begin/end/wantsMouse/wantsKeyboard` for ImGui,
and `osc::Receiver::onMessage/onBundle/onError` for OSC events.
Create fresh Lua states with `tcx::lua::Bindings::createState()` and merge OBJ
groups with `tcx::obj::Loader::toMesh()`. A depth `Recorder` finalizes itself
on destruction.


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
  "platforms":      ["macos", "win", "linux", "web"],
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
| `schemaVersion` | integer | Manifest schema version. Write `1`; omitted versions are treated as `1`. Newer versions produce a warning and known fields are still read. There is no C++ API for manifest schema selection. |
| `name` | string | Addon name. Should match the repository name. If omitted, the registry uses the repo name. |
| `description` | string | One-line summary. Used in registry listings and `trusscli addon list`. |
| `version` | string | Self-reported version (e.g., `"0.1.0"`). If empty, the crawler falls back to the latest git tag. |
| `author` | string | Author name, optionally with email (`"Name <email>"`). |
| `license` | string | SPDX identifier (e.g., `"MIT"`, `"GPL-3.0"`). Missing values display as `"Unknown"`. |
| `trussc_version` | string | TrussC version range this addon targets (e.g., `">=0.5.0"`). |
| `category` | string | Top-level grouping. See [Categories](#categories). Unknown or omitted values fall back to `"misc"`. |
| `screenshot` | string | Relative path or absolute URL to a preview image. Relative paths are resolved against the repo's default branch. |
| `demo_url` | string | Link to a live demo (e.g., a TrussSketch page or a web build). |
| `platforms` | string[] | Supported platforms. Allowed values: `"macos"`, `"win"`, `"linux"`, `"web"`, `"android"`, `"ios"`. Omit the field if untested — empty array means "no supported platforms". |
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

### Crawler

A GitHub Actions workflow on `trussc-addons` runs on a daily cron (and on demand) to:

1. Search GitHub for `topic:trussc-addon`.
2. Filter results by the conditions above.
3. Fetch each repo's `addon.json` (and the latest git tag as a `version` fallback).
4. Emit `registry.json` and publish it to `gh-pages`.

The published `registry.json` is consumed by:

- `trusscli` (`addon list`, `addon search`, `addon clone`)
- The TrussC website
- Third-party tools

> **Note on rate limits:** Direct topic searches by every user would hit GitHub API rate limits. Using a precomputed `registry.json` over GitHub Pages gives everyone a free, fast endpoint.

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
  "platforms": ["macos", "win", "linux", "web"],
  "keywords": ["..."],
  "dependencies": [...]
}
```

### Display Convention for Name Collisions

Two different repos can produce addons with the same `name` (for example, a bundled `tcxLua` and a community `ffunatsu/tcxLua`). The registry intentionally keeps both. Consumers (trusscli, the website) should display them as:

- `bundled: true` → plain `tcxLua`
- `bundled: false` → `owner/name` (e.g. `ffunatsu/tcxLua`)

`trusscli addon clone <name>` should accept both forms; a bare `<name>` that maps to multiple entries should prompt the user to disambiguate with `<owner>/<name>`.

### Discovery Safety

The crawler refuses to commit an empty or catastrophically reduced (>50%) `addons_list.json` to guard against transient GitHub Search indexing lag wiping the registry. When this safety floor triggers, the existing list is preserved until the next successful run.

### Addon Author Checklist

To make your addon discoverable:

1. Name it `tcxXxx` (camelCase after `tcx`).
2. Add `addon.json` at the repo root (even `{}` works to opt in).
3. Add the `trussc-addon` topic on the GitHub repo settings page.
4. Make sure the repo is public and not archived.

---

## Bundled Addon Details

### tcxBox2d — frozen Box2D v2

`tcxBox2d` provides frozen Box2D v2.4 physics for existing projects; use
`tcxBox2d3` for new projects. Its World steps automatically, with body nodes
or RigidBody2D and ColliderRenderer2D Mods. Select only `tcxBox2d` in
`addons.make` for v2; there is no API for mixing v2 and v3 in one project.

Set up a v2 World inside `tcApp`:

```cpp
box2d::World world;
void setup() override { world.setup(Vec2(0, 300)); }
```

Include `<tcxBox2d.h>` and use namespaces `tc` and `tcx`.
See the [v2 README](../../addons/tcxBox2d/README.md) for bodies and events.

### tcxBox2d3 — experimental Box2D v3.2

`tcxBox2d3` provides experimental Box2D v3.2 physics for new projects, using
namespace `tcx::box2d` and header `<tcxBox2d.h>`. Select only `tcxBox2d3` in
`addons.make`; there is no API for combining it with `tcxBox2d`.

Step the v3 World explicitly inside `tcApp` (namespaces `tc` and `tcx`):

```cpp
box2d::World world;
void setup() override { world.setup(); }
void update() override { world.update(); }
```

RigidBody2D Mods own bodies and expose post-step contact, sensor and hit
events. Shapes use v3 ids; World supplies mouse drag helpers. See the
[v3 README](../../addons/tcxBox2d3/README.md) and
[falling bodies example](../../addons/tcxBox2d3/example-basic/src/tcApp.cpp).

### tcxCurl

HTTPS client using libcurl (FetchContent).

**Features:**
- HTTP/HTTPS GET, POST, PUT, DELETE
- Header and body handling
- Async requests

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
// tcApp.h: tcx::hap::Player player; Fbo fbo; Pixels pixels;
void tcApp::draw() { fbo.begin(); player.draw(0, 0); fbo.end(); if (fbo.readPixels(pixels)) logNotice() << pixels.getWidth(); }
```

Playback requires GPU support for the movie's BC-compressed texture format.
On iOS, TrussC's Metal backend enables BC texture formats when the GPU reports
BC support (Hap1 and Hap Q playback checked on an iPhone 16 in the #645
experiment). Where BC is not supported, for example on the Simulator, loading
fails cleanly with `Compressed texture format not supported on this GPU`,
without a crash. See
[tcxHap GPU requirements](../../addons/tcxHap/README.md#gpu-requirements).
There is no API that enables BC formats on unsupported hardware; check load success:

```cpp
// tcApp.h: tcx::hap::Player player;
void tcApp::setup() { if (!player.load("movie.mov")) logError() << "Movie load failed"; }
```

`tcx::hap::Player::load()` resolves relative paths against the data folder via
`getDataPath()`, like `VideoPlayer::load()`. Absolute paths pass through;
there is no working-directory fallback.

```cpp
// tcApp.h: tcx::hap::Player player;
void tcApp::setup() { player.load("movies/clip.mov"); }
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
void tcApp::setup() { lut.load("luts/grade.cube"); }
```

OOM recovery in `tcx::lut::Lut3D::load()` is supported in Release builds, or with
iterator debugging off (`_ITERATOR_DEBUG_LEVEL=0` on MSVC). In MSVC Debug,
empty strings and `fs::path` storage can allocate iterator proxies before
the load's recovery guard. There is no runtime API to change iterator-debug
allocation; use Release or configure `_ITERATOR_DEBUG_LEVEL=0` when compiling.

**Features:**
- Load .cube LUT files
- Apply color grading to Texture/Fbo

### tcxObj

Wavefront OBJ model import/export.

**Features:**
- Load .obj + .mtl files
- Phong-to-PBR material conversion
- Export meshes to OBJ format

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
- WebSocket server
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

## MCP tools in addons (v0.8)

Registration declares tools; the app or a dev build grants access. Official
addons declare a level on every tool; third-party authors choose their own
levels and are responsible for what they expose. For example:

```cpp
mcp::tool("tcx_example_reset", "Reset the simulation")
    .level(mcp::ToolLevel::Control)
    .bind(std::function<json()>([] { return json{{"reset", true}}; }));
```

Use `ReadOnly` for inspection and `Control` for mutations. Omitted `.level()`
means `Public`; use that only for data/actions intended for ordinary access,
or exclude development-only tools with a preprocessor guard. Only `tc_` is
reserved for core (registration is rejected); `tcx_` is free for everyone.
Register during addon setup regardless of the grant, and let the app call
`mcp::setToolLevel(mcp::ToolLevel::ReadOnly)` (or `Control`) in `setup()`.
Registration alone never starts a listener. `Control` includes `ReadOnly`;
list/call checks use the current grant regardless of registration order.

For development use `trusscli run --mcp` (`TRUSSC_MCP_DEV=ON`, Control).
A build without `--mcp` clears the switch. In an ordinary build,
`TRUSSC_MCP=1` or `TRUSSC_MCP_PORT` opens only loopback `tc_get_health`,
which reports `toolLevel`; it does not expose addon tools. `TRUSSC_MCP=0`
closes even dev builds. HOST/TOKEN environment settings are dev-only;
ordinary apps choose an address with `startHttpServer(port, host, token)`
before granting a level. The first opener decides the address.

Without a code grant or a dev build, core and official addons expose nothing
beyond the loopback health exception. Third-party addons may register Public
tools; check the Verbose MCP tool list or `tools/list` after opting in to a
listener. The Notice exposure line reports the level and tool count. To log the
full name list, enable Verbose logging in `tcApp::setup()`:

```cpp
void setup() override { setLogLevel(LogLevel::Verbose); }
```

See [AI_AUTOMATION.md](AI_AUTOMATION.md) for grants, custom Public
listeners, compatibility aliases, and the supervisor model.
