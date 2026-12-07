# Getting Started with TrussC

TrussC is a lightweight creative coding framework inspired by openFrameworks.
Built on C++20 + sokol, it's simple to write and runs cross-platform.

---

## AI Assistant

<p align="center">
  <a href="https://gemini.google.com/gem/16aq3ccVPl33j6xSMyE7MWXDjaZvauL0I">
    <img src="images/TrussC_assistant.png" width="400" alt="TrussC Assistant">
  </a>
</p>

**[TrussC Assistant](https://gemini.google.com/gem/16aq3ccVPl33j6xSMyE7MWXDjaZvauL0I)** - A Gemini-based AI that knows TrussC. Ask questions about APIs, get code examples, or troubleshoot issues.

### Docs search for your own AI (MCP, beta)

Connect the TrussC docs search server to your AI tool.
Your AI can then find the right docs from a rough question, even when you don't know the API name.

- URL: `https://api.trussc.org/mcp` (Streamable HTTP)
- Claude Code: `claude mcp add --transport http --scope user trussc-docs https://api.trussc.org/mcp`
- claude.ai: add the URL above as a custom connector.
- Other AI tools: any MCP client that supports Streamable HTTP can use the URL.

You can ask in plain words, including what you want to make, not only API names.

This is a beta service, so it can be slow or unavailable at busy times.

To improve search, queries are logged, kept for about six months and then deleted. IP addresses are stored only as salted hashes, never as they are. Requests reach the server through Cloudflare, which relays the whole connection, including your IP address. Search queries are sent to Jev (typesafe.ai) to pick the relevant docs; IP addresses are not sent. For the chat assistant on trussc.org, the answers are logged too, and the conversation is also processed by Anthropic (Claude). Don't include personal information, passwords or other secrets, or private code.

---

## 1. Set Up Your Environment

### Requirements

| OS | Compiler |
|----|----------|
| macOS 14+ (Sonoma) | Xcode Command Line Tools (`xcode-select --install`) |
| iOS 16.4+ | Xcode on macOS (iOS SDK) |
| Windows | Visual Studio 2022 |
| Linux | GCC 10+ or Clang 10+ |

The iOS minimum is 16.4 for Metal BC texture support detection; floating-point `std::format` is also available.
Run `trusscli update` to apply this deployment target to an existing iOS project.

**CMake** is also required. Please install it — without it the build may fail
in some cases:
```bash
# macOS
brew install cmake

# Windows
winget install Kitware.CMake

# Linux
sudo apt install cmake
```

> **Windows note:** If you installed Visual Studio with the "C++ CMake tools"
> component (part of the "Desktop development with C++" workload), TrussC
> automatically picks up the CMake bundled with Visual Studio, so the build may
> succeed even without the `winget` install above. Installing it anyway is still
> recommended as a reliable fallback. Run `trusscli doctor` to see which CMake
> is detected.

### Windows 11: Smart App Control

Smart App Control can block the unsigned programs you have just built, including `trusscli.exe` and the
TrussC examples, even though the build succeeded. If a built app does not start, see
[INSTALLATION_WINDOWS.md › Smart App Control](guides/INSTALLATION_WINDOWS.md#1-smart-app-control-windows-11).

### Linux Dependencies

> **Headless Linux (no desktop)?** See [HEADLESS_LINUX.md](guides/HEADLESS_LINUX.md) for Raspberry Pi Lite, Orange Pi, and other console-only setups.

Linux requires additional development packages. A helper script is provided to check and install them:

```bash
./tools/install_dependencies_linux.sh
```

This will list any missing packages and ask to install them. Use `-y` to skip the prompt:

```bash
./tools/install_dependencies_linux.sh -y
```

> **Note:** The build script (`tools/build_linux.sh`) also runs this check automatically.

The script also installs **libjpeg-turbo** (`libjpeg-dev`), which TrussC uses to load JPEG images. To install it manually:

```bash
sudo apt install libjpeg-dev
```

### Editor Setup

One set of extensions for every editor. The only choice that depends on the
editor is the IntelliSense provider:

| Extension | Purpose | Where |
|-----------|---------|-------|
| **CMake Tools** | Build integration | All editors |
| **CodeLLDB** | Debugging | All editors |
| **C/C++** (Microsoft) | IntelliSense (+ debugging on Windows) | VSCode only |
| **clangd** | IntelliSense | VS Code forks (Cursor, Antigravity, VSCodium, Windsurf, ...) |

- **VS Code forks** can't use the Microsoft C/C++ extension (it refuses to run
  outside the official VS Code), which is why they use clangd.
- In VSCode, don't install clangd next to the C/C++ extension: the two fight
  over IntelliSense.
- On Windows + VSCode, CodeLLDB is harmless: the generated `launch.json` uses
  the C/C++ extension's debugger (`cppvsdbg`) there, so CodeLLDB simply goes
  unused.
- **Windows + a VS Code fork:** `cppvsdbg` isn't available, so generate the
  project with `--ide cursor` (e.g. `trusscli update --ide cursor`); its
  `launch.json` uses CodeLLDB on every OS. Known limitation: LLDB debugs the
  MSVC build through its PDB, and variable inspection / expression evaluation
  are weaker than with Visual Studio's debugger.
- The project remembers its IDE: later `trusscli update`, `trusscli addon add`
  and `trusscli addon remove` runs keep `--ide cursor` (and the `--web` /
  `--android` / `--ios` targets) without passing them again. It is stored in
  the project's `CMakePresets.json`, which is per machine (gitignored), so a
  fresh clone starts from `vscode` again. `trusscli update --ide vscode`
  switches back.

---

## 2. Build TrussC Hub

TrussC Hub is the app that creates, builds and runs projects. Building means turning source code into
an app you can run. The Hub itself is built once, the first time:

**macOS:** Double-click `tools/build_mac.command` (it opens the Hub when done)

**Windows:** Double-click `tools/build_win.bat`

**Linux:** Run `./tools/build_linux.sh` (dependencies are installed automatically)

The same program is the `trusscli` command for the terminal; `trusscli` with no arguments opens the Hub.

---

## 3. Create a Project

<p align="center">
  <img src="images/hub/project.png" width="400" alt="TrussC Hub project screen">
</p>

1. Click **New project**, enter a name and choose where to save it.
2. The Hub opens the new project. **Edit in VSCode** opens the code in your editor (the button is named after the editor you set).

The wrench icon on the project screen sets the editor, the graphics backend, the build type and extra targets
(Web, Android, iOS). [TrussC_Hub.md](guides/TrussC_Hub.md) explains each screen of the Hub.

### Web Build

A TrussC project can also be built as a Web version that runs in the browser. Web builds use **WebGPU**
(with WebGL as a fallback) and need [Emscripten](https://emscripten.org/) installed first. For the steps
and caveats, see [WEB_BUILD.md](guides/WEB_BUILD.md).

---

## 4. Build and Run

Click **RUN**. The Hub builds the project, starts it and switches to the Monitor screen, which shows the
running app's memory use, frame rate and log. Click **STOP** to quit the app.

After you change the code, quit the app and click **RUN** again. Only the changed parts are rebuilt
(built again) before the app starts.

You can also build from your editor: press `F7` to build (or `Cmd+Shift+B` / `Ctrl+Shift+B`) and `F5` to
run under the debugger.

> **Tip:** Hot reload applies code changes while the program keeps running, so you don't have to quit the app and rebuild. To turn it on, add `TC_HOT_RELOAD(tcApp)` below `#include "tcApp.h"` in `tcApp.cpp`. From then on, each time you save a source file the change shows up within a few seconds. See [Hot Reload](guides/BUILD_SYSTEM.md#7-hot-reload-development) for details.

### Find the heavy parts with the profiler

<p align="center">
  <img src="images/hub/profiler-callstack.png" width="560" alt="Profiler in TrussC Hub">
</p>

When the app feels slow, the profiler (a tool that measures how much time each part of the code takes)
helps you find the cause. While the app runs, open the **PROFILER** tab on the Monitor screen and press
**START**. After a few seconds the table lists the time each function takes per frame. Expand a row to
follow the functions it calls. Nothing in your code needs to change.
[TrussC_Hub.md › PROFILER](guides/TrussC_Hub.md#4-profiler--where-the-time-goes) explains the views.

---

## 5. Run Examples

The `examples/` folder contains many samples.

```
examples/
├── graphics/      # 2D drawing
├── 3d/            # 3D drawing
├── sound/         # Sound
├── network/       # Networking
└── ...
```

In the Hub, click **Open project** (**Choose** on the project screen) and select an example folder, or drop
an example's project folder (for example `examples/graphics/graphicsExample`) on the Hub window.
Press **RUN**: the Hub builds the example and runs it.

---

## 6. Open a project you cloned, downloaded or received

A project you got with `git clone` from GitHub, downloaded as a ZIP or received from someone else opens
the same way as an example. Open it in the Hub and press **RUN**.

Such a project may come without the files a build needs (`CMakeLists.txt`, `CMakePresets.json` and the
editor files). The Hub generates the missing ones for you. If the build does not work, choose
**Update project** in the wrench menu to generate them again. From a terminal,
`trusscli update -p <folder>` does the same.

---

## 7. Write Code

### tcApp.h

```cpp
#pragma once

#include "tcBaseApp.h"
using namespace tc;
using namespace std;

class tcApp : public App {
public:
    // Lifecycle
    void setup() override;      // Called once at start
    void update() override;     // Called every frame (logic)
    void draw() override;       // Called every frame (rendering)
    void exit() override;       // Called before cleanup

    // Key events
    void keyPressed(int key) override;
    void keyReleased(int key) override;

    // Mouse events
    void mousePressed(Vec2 pos, int button) override;
    void mouseReleased(Vec2 pos, int button) override;
    void mouseMoved(Vec2 pos) override;
    void mouseDragged(Vec2 pos, int button) override;
    void mouseScrolled(Vec2 delta) override;

    // Window events
    void windowResized(int width, int height) override;

    // File drop
    void filesDropped(const vector<fs::path>& files) override;
};
```

Override only what you need. All methods have empty default implementations.

### tcApp.cpp

```cpp
#include "tcApp.h"

void tcApp::setup() {
    // Initialization
}

void tcApp::update() {
    // Called every frame
}

void tcApp::draw() {
    clear(0.12);  // Background color (grayscale, 0.0–1.0)

    setColor(colors::white);
    drawCircle(getWidth()/2, getHeight()/2, 100);
}

void tcApp::keyPressed(int key) {
    if (key == 'f') toggleFullscreen();
}

void tcApp::mousePressed(Vec2 pos, int button) {
    // Handle mouse click at pos.x, pos.y
}

// ... implement other overrides as needed
```

---

## 8. App Icon

Put icon files in the `icon/` folder to give the app its icon. For a PNG, use a 1024×1024 square image.

```
myProject/
├── icon/
│   ├── AppIcon.icns      ← macOS
│   ├── AppIcon.icon/     ← macOS 26 Tahoe (created with Icon Composer)
│   └── AppIcon.ico       ← Windows
├── src/
└── CMakeLists.txt
```

- **macOS:** `.icns` (the traditional format) and `.icon` (macOS 26 Tahoe and later, made with Xcode's Icon Composer). You can provide both. A `.png` alone is converted automatically.
- **Windows:** `.ico`. Converting a `.png` automatically needs ImageMagick 7.
- **Linux / iOS:** a `.png` is used as it is.

With an empty `icon/`, the app gets the default TrussC icon. For the conversion details, see [BUILD_SYSTEM.md › App Icon](guides/BUILD_SYSTEM.md#app-icon).

---

## 9. Deploying an Installation

Running an app unattended for days or weeks (exhibitions, signage) needs a few machine settings beyond the build itself:

- **Windows:** [INSTALLATION_WINDOWS.md](guides/INSTALLATION_WINDOWS.md) covers Smart App Control, keeping the display on, Windows Update restarts, crash dumps without dialogs, auto-start and restart.
- **Linux (Raspberry Pi and other SBCs):** [HEADLESS_LINUX.md](guides/HEADLESS_LINUX.md) covers auto-start at boot and keeping the monitor awake.

For a network peer that may power off, set `client.setConnectTimeout(5)` before
using `connectAsync()`. The default keeps the OS TCP timeout (about 127 seconds
on Linux), so a reconnect loop can wait about a minute before trying again.
In installations, connect by IP address so nothing waits for DNS.
Repeated `connectAsync()` calls to the same pending host and port do nothing;
`isConnecting()` shows that attempt. Use `sendAsync()` in the frame loop so a
peer that stops reading does not stall rendering. The default send timeout is
60 seconds without progress; a timeout reports an error and disconnects.

## Next steps

Once the basics feel familiar, [RECIPES.md](RECIPES.md) shows some applied uses: a phone control panel, a CLI tool and a resident app.

To fix the TrussC version a project uses, see [BUILD_SYSTEM.md › Build with a project’s pinned TrussC version](guides/BUILD_SYSTEM.md#build-with-a-projects-pinned-trussc-version).

If you get stuck, follow [DEBUGGING.md](guides/DEBUGGING.md) for logs, common symptoms, and finding a crash.
