# TrussC

[![Build](https://github.com/TrussC-org/TrussC/actions/workflows/build.yml/badge.svg?event=merge_group)](https://github.com/TrussC-org/TrussC/actions/workflows/build.yml?query=event%3Amerge_group)
[![Discord](https://img.shields.io/discord/1454128450112847998?label=discord&logo=discord&color=5865F2)](https://discord.gg/7MRRny56VQ)

A lightweight creative coding framework based on sokol.
Inspired by openFrameworks, implemented simply with modern C++.

## Features

- **AI-native**: run your app with `trusscli run --mcp` and your AI tool can see and operate it while it runs ([how](#let-your-ai-see-and-control-your-app))
- **Lightweight**: Minimal dependencies, built on sokol
- **C++20**: Leverages modern C++ features
- **Cross-platform**: macOS 14+ (Metal), iOS 16.4+ (Metal), Windows (D3D11), Linux (OpenGL), Raspberry Pi (GLES3), Android (GLES3), Web (WebGPU or WebGL 2)
- **oF-like API**: Familiar design for openFrameworks users

## Quick Start

**1. Build trusscli** (first time only). It is the tool that creates, builds and runs projects.

- macOS: double-click `tools/build_mac.command`
- Windows: double-click `tools/build_win.bat`
- Linux: run `./tools/build_linux.sh`

The script offers to add `trusscli` to your PATH, then opens the TrussC Hub. Builds before this layout change lived in `tools/bin`; the build script moves your PATH entry.

For headless Linux builds with dependencies installed, run `./tools/build_linux.sh --no-deps --jobs 2 --non-interactive --no-launch`; macOS accepts the same options with `./tools/build_mac.command` (`--no-deps` is a no-op). On Windows, use `set "TC_NO_LAUNCH=1"` followed by `tools\build_win.bat --jobs 2 <NUL` (`--jobs N` selects the parallel job count).

**2. Create a project and run it**, in whichever way you prefer:

- **TrussC Hub (GUI)**: click **New project**, choose a name and folder in the save dialog, then click **RUN** (the first run configures and builds the project). **Edit (VSCode)** opens it in your editor; right-click **Edit** to choose another one. To open the Hub again later, run `trusscli` with no arguments.
- **Command line**:

  ```bash
  trusscli new myApp
  cd myApp
  trusscli run
  ```

Project and binary names replace each character outside ASCII letters, digits, `_ . + -` with one `_` (a non-ASCII character such as 日 counts as one); reserved names get `app_`, and the folder keeps its name.

**3. Write code** in `src/tcApp.cpp`

```cpp
#include "tcApp.h"

void tcApp::draw() {
    clear(0.12f);  // Dark gray

    setColor(1.0f, 0.5f, 0.2f);
    drawCircle(getWidth() / 2, getHeight() / 2, 100);
}
```

To run an example, open its folder in the TrussC Hub (**Choose**, or drop the folder on it), or go to the folder and run `trusscli run` (for example in `examples/graphics/graphicsExample`).

Requirements (compiler, CMake), editor setup and web builds: **[GET_STARTED.md](docs/GET_STARTED.md)** ([日本語](docs/GET_STARTED_jp.md))

## Let Your AI See and Control Your App

Start your app with `--mcp`, connect your AI tool to it, and the AI can check its own work: take screenshots, click and type, look at the node tree, and change tcxImGui values while the app runs.

```bash
TRUSSC_MCP_PORT=8080 trusscli run --mcp
claude mcp add --transport http my-app http://127.0.0.1:8080/mcp
```

The second line is for Claude Code; any MCP client that supports Streamable HTTP can connect to the same address. See **[AI_AUTOMATION.md](docs/guides/AI_AUTOMATION.md)** for everything your AI can do, and how to keep it safe in apps you ship.

## Docs Search for Your AI (MCP, beta)

Connect your AI tool (Claude Code, claude.ai, or any MCP client that supports Streamable HTTP) to the TrussC docs search server at `https://api.trussc.org/mcp`.
Your AI can then find the right docs from a rough question, even when you don't know the API name.

```bash
claude mcp add --transport http --scope user trussc-docs https://api.trussc.org/mcp
```

See [GET_STARTED.md](docs/GET_STARTED.md#docs-search-for-your-own-ai-mcp-beta) for details, including what is logged.

## Examples

TrussC comes with around 100 examples covering graphics, 3D, sound, video, networking and more.
See them running in your browser at **[trussc.org/examples](https://trussc.org/examples/)**, or find the source in `examples/`.

## API Reference

The full API reference is at **[trussc.org/reference](https://trussc.org/reference/)**.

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

## Directory Structure

```
core/       TrussC itself (include TrussC.h)
addons/     Official addons (tcxImGui, tcxOsc, tcxBox2d, ...)
examples/   Example projects
tools/      build scripts; trusscli/ is the Hub and CLI project
docs/       Guides and design documents
```

## Documentation

- [GET_STARTED.md](docs/GET_STARTED.md) - Getting started guide ([日本語](docs/GET_STARTED_jp.md))
- [MIGRATION_0_9.md](docs/guides/MIGRATION_0_9.md) - Migrating apps and addons to v0.9.0
- [Recipes](docs/RECIPES.md) / [日本語](docs/RECIPES_jp.md) - Phone control panel, resident app, and CLI tool
- [DEBUGGING.md](docs/guides/DEBUGGING.md) - Logs, common symptoms, and crash debugging
- [API Reference](https://trussc.org/reference/) - Full API reference (web)
- [TrussC_vs_openFrameworks.md](docs/guides/TrussC_vs_openFrameworks.md) - API mapping for oF users
- [ADDONS.md](docs/guides/ADDONS.md) - How to use addons
- [BUILD_SYSTEM.md](docs/guides/BUILD_SYSTEM.md) - trusscli commands and the CMake build
- [AI_AUTOMATION.md](docs/guides/AI_AUTOMATION.md) - MCP integration and automation
- [Architecture](docs/architecture/README.md) - Design philosophy and architecture
- [CONTRIBUTING.md](.github/CONTRIBUTING.md) - How changes are proposed, decided and merged
- [PACK.md](docs/guides/PACK.md) - Packaging an app for other machines (`trusscli pack`)
- [ROADMAP.md](docs/ROADMAP.md) - Development roadmap

## Support

TrussC is free and open source, and is developed mostly without pay. If you'd like to support it, you can sponsor via GitHub Sponsors: https://github.com/sponsors/TrussC-org

## License

MIT License - See [LICENSE.md](docs/LICENSE.md) for details.

## Built On

- [sokol](https://github.com/floooh/sokol) - the cross-platform graphics and app foundation

The other third-party libraries and their versions are listed in [LICENSE.md](docs/LICENSE.md#third-party-libraries).
