# Getting Started with TrussC

TrussC is a lightweight creative coding framework inspired by openFrameworks.
Built on C++20 + sokol, it's simple to write and runs cross-platform.

Pin a project’s TrussC version with `.trussc-version` or `trusscli use`; see [BUILD_SYSTEM.md › Build with a project’s pinned TrussC version](guides/BUILD_SYSTEM.md#build-with-a-projects-pinned-trussc-version).

---

## AI Assistant

### Let your AI see and control your app

Run your app with `trusscli run --mcp` and connect your AI tool to it. The AI can then take screenshots, click and type, look at the node tree, and change tcxImGui values while the app runs, so it can check its own work.

```bash
TRUSSC_MCP_PORT=8080 trusscli run --mcp
claude mcp add --transport http my-app http://127.0.0.1:8080/mcp
```

The second line is for Claude Code; any MCP client that supports Streamable HTTP can use the same address. See [AI_AUTOMATION.md](guides/AI_AUTOMATION.md) for what your AI can do and how to keep it safe in apps you ship.

### TrussC Assistant (Gemini)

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

When enabled, Smart App Control can block freshly built unsigned executables,
including `trusscli.exe` and TrussC examples, even after a successful build.
To identify a block, open **Event Viewer → Applications and Services Logs →
Microsoft → Windows → CodeIntegrity → Operational** and look for event **3077**
with **"Smart App Control Block"**. The setting is under **Windows Security →
App & browser control → Smart App Control**. Turning it **Off** is a **one-way
switch**: turning it back on requires reinstalling Windows.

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

Linux JPEG decoding requires the system **libjpeg-turbo** through `pkg-config libjpeg`.
The installer includes `libjpeg-dev` (Ubuntu: `libjpeg-turbo8-dev`;
Debian/Pi OS: `libjpeg62-turbo-dev`). To install it manually:

```bash
sudo apt install libjpeg-dev
```

Configure fails if the package is missing or lacks `JCS_EXT_RGBA`; there is no
stb fallback for JPEG on Linux. Other image formats and other platforms keep stb_image.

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

## 2. Build trusscli

Build the project creation tool (first time only).

**macOS:** Double-click `tools/build_mac.command`

**Windows:** Double-click `tools/build_win.bat`

**Linux:** Run `./tools/build_linux.sh` (dependencies are installed automatically)

For unattended builds with dependencies already installed, run `./tools/build_linux.sh --no-deps --jobs 2 --non-interactive --no-launch` (macOS: use `./tools/build_mac.command`; `--no-deps` is a no-op).

---

## 3. Create a Project

<p align="center">
  <img src="images/projectGenerator_generate.png" width="500" alt="Project Generator">
</p>

1. Enter a **Project Name**
2. Select a **Location** to save
3. Choose `Cursor` or `VSCode` as **IDE**
4. (Optional) Check **Web Build** to generate Emscripten build scripts
5. Click **Generate Project**

Project and binary names replace each character outside ASCII letters, digits, `_ . + -` with one `_` (a non-ASCII character such as 日 counts as one); reserved names get `app_`, and the folder keeps its name.

### Web Build (WebGPU)

TrussC builds for the browser with **WebGPU** by default. A WebGL 2 backend is also available (`TC_WEB_BACKEND=GLES3`; see [BUILD_SYSTEM.md](guides/BUILD_SYSTEM.md)). To build for web:

1. Check **Web Build** when generating/updating a project
2. A `build-web.command` (macOS) or `build-web.bat` (Windows) script will be generated
3. Run the script to build, then open `bin/<projectName>.html` in a WebGPU-compatible browser

**VSCode/Cursor:** A "Build Web" task is also added. Run it via `Cmd+Shift+B` / `Ctrl+Shift+B` → "Build Web".

> **Note:** WebGPU requires a modern browser (Chrome 113+, Edge 113+, or Safari 18+).

---

## 4. Build and Run

1. Click **Open in IDE** to open the project
2. Press `F7` to build (or `Cmd+Shift+B` / `Ctrl+Shift+B`)
3. Press `F5` to run

That's it!

> **Tip:** Want to see code changes reflected instantly without restarting? Add `TC_HOT_RELOAD(tcApp)` to your `tcApp.cpp` and save — the app reloads automatically. See [Hot Reload](guides/BUILD_SYSTEM.md#7-hot-reload-development) for details.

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

Run examples the same way:
1. Click **Import** in Project Generator
2. Select an example folder
3. **Open in IDE** → `F5`

---

## 6. Update Existing Projects

<p align="center">
  <img src="images/projectGenerator_update.png" width="500" alt="Project Generator - Update">
</p>

When you clone a TrussC project or example (e.g., `examples/graphics/graphicsExample`), you need to generate the IDE project files before building.

1. Click **Import** and select the project folder
2. Click **Update Project** to generate CMakeLists.txt and IDE files
3. **Open in IDE** → Build and run

This is also useful when:
- You cloned a repository that only contains source files
- You want to regenerate project files after changing addons
- You want to switch IDE (e.g., VSCode → Cursor)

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

Place icon files in the `icon/` folder. For PNG input, use a 1024×1024 square image; smaller PNGs are scaled up to 1024 on macOS/iOS and look blurry:

```
myProject/
├── icon/
│   ├── AppIcon.icns      ← macOS
│   ├── AppIcon.icon/     ← macOS 26 Tahoe (created with Icon Composer)
│   └── AppIcon.ico       ← Windows
├── src/
└── CMakeLists.txt
```

**macOS:**
- `.icns` - Traditional icon format (required for older macOS)
- `.icon` - New format for macOS 26 Tahoe+ (created with Xcode's Icon Composer, requires actool)
- Both can coexist for compatibility across macOS versions
- Otherwise, a `.png` is converted at configure time with `sips` + `iconutil` (no full Xcode required); missing or failing tools produce a warning and use the default TrussC icon.
- An empty `icon/` uses the default icon without a warning.

**iOS:** A `.png` is resized to 1024×1024 at configure time with `sips`, inside the build tree. Without a PNG, the 1024×1024 TrussC default is used; missing or failing `sips` warns and uses that default.

**Windows:**
- `.ico` - Windows icon format; a user file in `icon/` takes priority over PNG
- `.png` - Converted at configure time with ImageMagick 7 (`magick`) to `<target>_icon.ico` in the build tree; nothing is written into `icon/`. The result is reused while the PNG's SHA-256 is unchanged; PNG edits trigger reconfiguration and conversion. A non-square PNG produces a warning. Missing or failing ImageMagick warns and uses `default.ico`.

**Linux:** The first `.png` in glob order is embedded in the executable at build time and used for every X11 window (also under XWayland). Without a PNG, the default TrussC icon is embedded. PNG edits, additions, and removals trigger reconfiguration. No image conversion tool is needed. 1024 px is recommended; larger images are automatically scaled down to a 1024 px longest side, preserving aspect ratio.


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

If you get stuck, follow [DEBUGGING.md](guides/DEBUGGING.md) for logs, common symptoms, and finding a crash.
