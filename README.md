# TrussC

[![Build](https://github.com/TrussC-org/TrussC/actions/workflows/build.yml/badge.svg?event=merge_group)](https://github.com/TrussC-org/TrussC/actions/workflows/build.yml?query=event%3Amerge_group)
[![Discord](https://img.shields.io/discord/1454128450112847998?label=discord&logo=discord&color=5865F2)](https://discord.gg/7MRRny56VQ)

A lightweight creative coding framework based on sokol.
Inspired by openFrameworks, implemented simply with modern C++.

## Features

- **Lightweight**: Minimal dependencies, built on sokol
- **Header-only**: Most features are header-only
- **C++20**: Leverages modern C++ features
- **Cross-platform**: macOS 14+ (Metal), Windows (D3D11), Linux (OpenGL), Raspberry Pi (GLES3), Web (WebGPU), Android (GLES3)
- **oF-like API**: Familiar design for openFrameworks users

## Quick Start

**-> See [GET_STARTED.md](docs/GET_STARTED.md) to get up and running!**

### Using Project Generator (Recommended)

Build it once from `tools/` (run `tools/build_mac.command`, `tools/build_linux.sh`, or `tools/build_win.bat`) to create projects via GUI.
Supports VSCode, Cursor, Xcode, and Visual Studio.

For headless Linux builds with dependencies installed, run `./tools/build_linux.sh --no-deps --jobs 2 --non-interactive --no-launch`; macOS accepts the same options with `./tools/build_mac.command` (`--no-deps` is a no-op).

Project and binary names replace each character outside ASCII letters, digits, `_ . + -` with one `_` (a non-ASCII character such as 日 counts as one); reserved names get `app_`, and the folder keeps its name.

### Command Line Build

```bash
# Build an example
cd examples/graphics/graphicsExample
cmake --preset macos      # or: windows, linux, web
cmake --build build-macos --parallel

# Run (macOS)
./bin/graphicsExample.app/Contents/MacOS/graphicsExample
```

Runtime owns open Windows and their App attachments. Launch an App with
`TC_RUN_APP`, or create Window content with `window->setApp<Scene>(args...)`.
Releasing a Window handle does not close it; call `close()` explicitly.
Process-wide startup options belong in `RuntimeSettings`, passed to
`runApp<MyApp>(windowSettings, runtimeSettings)`; `WindowSettings` configures
window creation.
See [App lifetimes](docs/architecture/README.md#window-handles-and-app-lifetimes) for
closing, replacement and shutdown rules.

### Minimal Code

```cpp
#include "TrussC.h"
using namespace std;
using namespace tc;

class MyApp : public App {
    void draw() override {
        clear(0.1);  // Clear to dark gray

        setColor(1.0, 0.4, 0.4);
        drawCircle(getWindowWidth() / 2, getWindowHeight() / 2, 100);
    }
};

int main() {
    WindowSettings settings;
    settings.setSize(960, 600);
    settings.setTitle("My App");
    return runApp<MyApp>(settings);
}
```

### Docs search for your AI (MCP, beta)

Connect your AI tool (Claude Code, claude.ai, or any MCP client that supports Streamable HTTP) to the TrussC docs search server at `https://api.trussc.org/mcp`.
Your AI can then find the right docs from a rough question, even when you don't know the API name.

```bash
claude mcp add --transport http --scope user trussc-docs https://api.trussc.org/mcp
```

See [GET_STARTED.md](docs/GET_STARTED.md#docs-search-for-your-own-ai-mcp-beta) for details, including what is logged.

## Examples

TrussC comes with over 30 examples covering graphics, 3D, sound, video, and more.
See them running in your browser at **[trussc.org/examples](https://trussc.org/examples/)**.

Source code is available in the `examples/` directory.

## API Reference

Comprehensive API reference is available at **[trussc.org/reference](https://trussc.org/reference/)**.

For AI coding assistants, [docs/guides/FOR_AI_ASSISTANT.md](docs/guides/FOR_AI_ASSISTANT.md) carries an auto-generated C++ API index.

## Why TAU?

TrussC uses TAU (τ = 2π) as the primary circle constant instead of PI.

```cpp
// TAU = one full rotation
rotate(TAU * 0.25f);   // Quarter turn (90°)
rotate(TAU * 0.5f);    // Half turn (180°)
rotate(TAU);           // Full turn (360°)

// PI is deprecated (will emit compiler warning)
rotate(PI);            // Warning: Use TAU instead
```

**Why?** TAU maps directly to the unit circle:
- `TAU * 0.25` = quarter turn = 90°
- `TAU * 0.5` = half turn = 180°
- `TAU * 0.75` = three-quarter turn = 270°
- `TAU` = full turn = 360°

With PI, you constantly multiply by 2 for full rotations. TAU eliminates this mental overhead.

PI is still available for compatibility, but marked `[[deprecated]]` to encourage TAU adoption.

See also: [The Tau Manifesto](https://tauday.com/tau-manifesto)

## Dependencies

sokol, stb, miniaudio, etc. are all bundled in `core/include/`. Dear ImGui is available as the `tcxImGui` addon.
See [LICENSE.md](docs/LICENSE.md) for details.

## Directory Structure

```
core/include/
├── TrussC.h          # Main header (include this)
├── tcBaseApp.h       # App base class
├── tc/               # Feature headers
│   ├── graphics/     # Shapes, images, fonts
│   ├── gpu/          # FBO, shaders, textures
│   ├── 3d/           # 3D transforms, primitives, camera
│   ├── types/        # Color, Vec2/3/4, etc.
│   ├── events/       # Event system
│   ├── math/         # Math utilities, noise
│   ├── sound/        # Audio playback
│   ├── video/        # Video playback, webcam
│   ├── network/      # TCP, UDP
│   └── utils/        # Timer, file dialogs, etc.
├── sokol/            # sokol library
└── stb/              # stb library

examples/             # Example projects
src/                  # Platform-specific implementations
```

## Documentation

- [GET_STARTED.md](docs/GET_STARTED.md) - Getting started guide
- [MIGRATION_0_9.md](docs/guides/MIGRATION_0_9.md) - Migrating apps and addons to v0.9.0
- [Recipes](docs/RECIPES.md) / [日本語](docs/RECIPES_jp.md) - Phone control panel, resident app, and CLI tool
- [DEBUGGING.md](docs/guides/DEBUGGING.md) - Logs, common symptoms, and crash debugging
- [API Reference](https://trussc.org/reference/) - Full API reference (web)
- [Docs search MCP (beta)](docs/GET_STARTED.md#docs-search-for-your-own-ai-mcp-beta) - Let your AI search the TrussC docs at `https://api.trussc.org/mcp`
- [TrussC_vs_openFrameworks.md](docs/guides/TrussC_vs_openFrameworks.md) - API mapping for oF users
- [ADDONS.md](docs/guides/ADDONS.md) - How to use addons
- [AI_AUTOMATION.md](docs/guides/AI_AUTOMATION.md) - MCP Integration & Automation
- [Architecture](docs/architecture/README.md) - Design philosophy and architecture
- [CONTRIBUTING.md](.github/CONTRIBUTING.md) - How changes are proposed, decided and merged
- [BUILD_SYSTEM.md](docs/guides/BUILD_SYSTEM.md) - CMake build system details
- [WEB_BUILD.md](docs/guides/WEB_BUILD.md) - Building and running TrussC apps in the browser (WebAssembly)
- [DISTRIBUTION.md](docs/guides/DISTRIBUTION.md) - Packaging an app for other machines (`trusscli dist`)
- [ROADMAP.md](docs/ROADMAP.md) - Development roadmap

## Support

TrussC is free and open source, and is developed mostly without pay. If you'd like to support it, you can sponsor via GitHub Sponsors: https://github.com/sponsors/TrussC-org

## License

MIT License - See [LICENSE.md](docs/LICENSE.md) for details.

## References

- [openFrameworks](https://openframeworks.cc/)
- [sokol](https://github.com/floooh/sokol)