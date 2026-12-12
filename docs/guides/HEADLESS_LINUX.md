# TrussC on Headless Linux (Console Mode)

## Overview

Guide for running TrussC on Linux systems without a desktop environment — Raspberry Pi Lite, Orange Pi, Arch ARM, and other single-board computers (SBCs) or headless servers.

TrussC apps fall into two categories on headless systems:

| App Type | Display Server Needed? | Example |
|---|---|---|
| **Headless** (no window) | No | `noWindowExample`, MCP servers, network tools |
| **GUI** (window + graphics) | Yes | Graphics examples, interactive installations |

Headless apps work out of the box. GUI apps need a display session — see [Section 3](#3-running-gui-apps-with---session) below.

---

## 1. Build trusscli

Build the TrussC CLI tool. This also installs build dependencies automatically (`install_dependencies_linux.sh` is called internally):

```bash
cd TrussC
./tools/build_linux.sh
```

At the end, the script asks whether to create a `/usr/local/bin/trusscli` symlink — answer `y` so `trusscli` is available from anywhere.

This installs compilers, CMake, and the development libraries needed to build TrussC. It does **not** install any display server packages — those are only needed if you want to run GUI apps (see [Section 3](#3-running-gui-apps-with---session)).

---

## 2. Building and Running Headless Apps

Headless apps run without any display server — no window, no GPU context. The `draw()` callback is **never called**; `setup()` and the update tree run, followed by `exit()` and child-first `cleanup()` when the App ends.

```bash
# Build a headless example
trusscli build -p examples/windowing/noWindowModeExample

# Run directly — no display needed
./examples/windowing/noWindowModeExample/bin/noWindowModeExample
```

### Use cases

Headless apps suit MCP servers, OSC receivers, TCP/UDP servers, batch processing and sensor collection on an SBC.

### How headless mode works

`update()` runs at a fixed rate (default 60 Hz), `draw()` never runs; timers and Mods work as usual. Set the rate in the headless entry point:

```cpp
// main.cpp (tcApp.h includes TrussC.h and uses namespace tc)
#include "tcApp.h"

int main() {
    return runHeadlessApp<tcApp>(HeadlessSettings().setFps(60));
}
```

For a lower CPU load, use a lower positive rate such as `setFps(10)` in the entry point above. Non-positive or non-finite rates run no updates; `redraw()` does not schedule headless work.

---

## 3. Running GUI Apps with `--session`

To run GUI apps on a headless system, `trusscli run --session <backend>` launches a minimal display session just for your app — no full desktop environment needed.

### Option A: X11

The simplest option. Works well and avoids Wayland-specific issues (e.g., surface throttling when backgrounded).

**Install X11:**
```bash
# Debian / Raspbian / Ubuntu
sudo apt install xserver-xorg xinit libgl1-mesa-dri x11-xserver-utils

# Arch
sudo pacman -S xorg-server xorg-xinit mesa xorg-xhost
```

`x11-xserver-utils` (Arch: `xorg-xhost`) provides `xhost`, which
`trusscli run --session x11` uses to authorize the local user.

**Optional — window manager for multi-window apps:**
Single-window apps run fine without a WM. If your app opens file
dialogs, popups, or extra windows, install a minimal WM (`trusscli`
auto-detects and uses it):
```bash
sudo apt install twm        # Debian / Raspbian
sudo pacman -S xorg-twm     # Arch
```

> **Raspberry Pi 5 only** — Pi 5 has no legacy `/dev/fb0`, so Xorg falls back
> to `fbdev` and fails with "Cannot run in framebuffer mode". Force the
> `modesetting` driver by creating `/etc/X11/xorg.conf.d/99-vc4.conf`:
>
> ```bash
> sudo tee /etc/X11/xorg.conf.d/99-vc4.conf > /dev/null << 'EOF'
> Section "OutputClass"
>     Identifier "vc4"
>     MatchDriver "vc4"
>     Driver "modesetting"
>     Option "PrimaryGPU" "true"
> EndSection
> EOF
> ```

**Permissions** — add yourself to the video / render groups so the X
server can access the GPU:
```bash
sudo usermod -aG video,render $USER
# Log out and back in for changes to take effect
```

**Run:** `--session x11` exits with an error if the display :0 socket or
lock file already exists; stop the desktop session before running it.
```bash
trusscli run --session x11
```

### Option B: labwc (Wayland)

A lightweight Wayland compositor. Useful for installations that need Wayland-specific features.

**Install labwc:**
```bash
# Debian / Raspbian
sudo apt install labwc

# Arch
sudo pacman -S labwc
```

**Permissions** — your user needs access to input and video devices:
```bash
sudo usermod -aG video,input,render $USER
# Log out and back in for changes to take effect
```

You may also need polkit:
```bash
sudo apt install policykit-1    # Debian / Raspbian
sudo pacman -S polkit            # Arch
```

**Run:**
```bash
trusscli run --session labwc
```

### Which to choose?

| | X11 | labwc (Wayland) |
|---|---|---|
| **Setup** | Simple | Requires group permissions + polkit |
| **Compatibility** | Mature, widely tested | Newer, some edge cases |
| **AV sync** | Stable | May throttle backgrounded surfaces |
| **Recommended for** | Most use cases | Wayland-specific projects |

**Recommendation: start with X11.** Switch to labwc if you need Wayland features.

---

## 4. Auto-start at Boot

For installations and kiosk setups, you can auto-start your app on boot using a systemd service. (For a Windows installation PC, see [INSTALLATION_WINDOWS.md](INSTALLATION_WINDOWS.md).)

```bash
sudo tee /etc/systemd/system/trussc-app.service << 'EOF'
[Unit]
Description=TrussC App
After=network.target

[Service]
Type=simple
User=your_username
WorkingDirectory=/path/to/your/project
ExecStart=/usr/local/bin/trusscli run --session x11
Restart=on-failure
RestartSec=5

[Install]
WantedBy=multi-user.target
EOF

sudo systemctl enable trussc-app
sudo systemctl start trussc-app
```

Replace `/path/to/your/project` with your project directory and `your_username` with your user.

Return the exit code from `main()` so systemd's `Restart=on-failure` sees it:

```cpp
// main.cpp (tcApp.h includes TrussC.h and uses namespace tc)
#include "tcApp.h"
int main() {
    return runApp<tcApp>(WindowSettings());
}
```

---

## 5. SBC-Specific Tips

### Raspberry Pi (Raspbian Lite)

- **Recommended OS**: Raspberry Pi OS Lite (64-bit)
- **GPU**: VideoCore VI (Pi 4) or VideoCore VII (Pi 5) — TrussC uses OpenGL ES 3.0
- **HW video decode** (auto-detected by TrussC, falls back to SW):
  - **Pi 4**: V4L2M2M interface exposes H.264 / HEVC HW decoder
  - **Pi 5**: H.264 HW decoder removed. TrussC decodes HEVC in software too, because its hardware frames cannot be transferred and playback falls back
- **Boot to CLI**: `sudo raspi-config` → System Options → Boot / Auto Login → Console
- **Remote access**: SSH for development, physical display for final output

### Orange Pi / Other Allwinner SBCs

- Install ARM-compatible Mali GPU drivers (Allwinner SoCs use Mali exclusively)
- `install_dependencies_linux.sh` should cover build deps on Debian-based distros
- Use `--session x11` for display; Wayland support varies by GPU driver

### Arch Linux ARM

- Use `pacman` for dependencies:
  ```bash
  sudo pacman -S cmake gcc mesa libx11 libxrandr libxinerama libxcursor libxi gtk3
  ```
- X11 is generally more stable than Wayland on ARM Arch
- AUR may have additional GPU-specific packages

---

## 6. Troubleshooting

### `trusscli run --session x11` fails with "display :0 is already in use"

The display :0 socket or lock file already exists (desktop session or previous
crashed session). Stop the desktop session before retrying.
```bash
# Check for existing X processes
ps aux | grep -i xorg

# Remove a stale lock and socket if X is not actually running
sudo rm /tmp/.X0-lock /tmp/.X11-unix/X0
```

### `trusscli run --session labwc` fails with "Could not take control of session"

Seat permission issue:
```bash
# Add yourself to required groups
sudo usermod -aG video,input,render $USER

# Install polkit if not present
sudo apt install policykit-1

# Log out and back in
```

### Build fails with missing OpenGL headers

```bash
# Debian / Raspbian
sudo apt install libgles2-mesa-dev libegl1-mesa-dev

# Arch
sudo pacman -S mesa
```

### App runs but no display output (labwc, no physical monitor)

This is expected — labwc creates a Wayland session without a physical display. The app runs in the background. Connect a monitor to see the output, or use MCP with a ReadOnly/Control permission level in `setup()` (or `trusscli run --mcp` during development) for headless interaction.

### Monitor goes to sleep / screen blanks during long runs

For installations and kiosk setups you typically want the display always on. X11 has its own screensaver and DPMS (power management) that blank the screen after a few minutes of no input.

Disable them inside the X session — easiest is to add the commands to `~/.xprofile` (sourced when X starts) or run them once after launch:

```bash
xset s off       # disable screensaver
xset -dpms       # disable display power management
xset s noblank   # don't blank the screen
```

For the Linux console framebuffer (non-X), add `consoleblank=0` to `/boot/firmware/cmdline.txt` and reboot.

---

## See Also

- [GET_STARTED.md](../GET_STARTED.md) — General getting started guide
- [BUILD_SYSTEM.md](BUILD_SYSTEM.md) — Build system details and hot reload
- [AI_AUTOMATION.md](AI_AUTOMATION.md) — MCP mode for headless AI interaction
- [INSTALLATION_WINDOWS.md](INSTALLATION_WINDOWS.md) — Checklist for Windows PCs that run an app unattended
