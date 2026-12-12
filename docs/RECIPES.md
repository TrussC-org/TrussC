# Recipes

## About these recipes

These recipes are applied uses of TrussC, not basics: a phone control panel, a CLI tool, and a resident app. For the basics, start with the projects in `examples/` and [GET_STARTED.md › Run Examples](GET_STARTED.md#5-run-examples).
[日本語](RECIPES_jp.md) · [GET_STARTED.md › Get Started](GET_STARTED.md)

## Control a fullscreen app from a phone

A phone on the same trusted LAN can change a fullscreen app's color and brightness. [phonePanelExample › README.md](../examples/network/phonePanelExample/README.md) explains how to build it, open the on-screen URL, and handle the HTTP token and input bounds. The example includes the page, main-thread updates, and a scrolling log.

## CLI tool

A CLI tool can convert a hex color to TrussC's normalized RGB values, print the result, and exit with a status code. [colorToolExample › README.md](../examples/utils/colorToolExample/README.md) shows argument handling in `tcApp.cpp` and a GUI fallback when no arguments are given, following `trusscli`'s pattern in [tools/trusscli/src/main.cpp](../tools/trusscli/src/main.cpp).

## Resident app

A resident app can check for background work a few times per second and keep a file log. Use a headless app with `setup()` and `update()`:

```cpp
// tcApp.h
#include <TrussC.h>
using namespace tc;
class tcApp : public App {
public:
    void setup() override;
    void update() override;
};

// tcApp.cpp
#include "tcApp.h"
void tcApp::setup() {
    if (!setLogFile("watcher.log")) {
        logError("watcher") << "Could not open log file";
        exitApp();
    }
}
void tcApp::update() {
    // Check for work here.
}

// main.cpp
#include "tcApp.h"
int main() {
    HeadlessSettings settings;
    settings.setFps(2);
    return runHeadlessApp<tcApp>(settings);
}
```

## Keep Linux video playback lag small

If Linux video lags under load, encode with a shorter keyframe interval:

```sh
ffmpeg -i in.mp4 -c:v libx264 -g 30 out.mp4
```

Linux `VideoPlayer` shows the newest available frame for the playback time, skipping older frames. `setResyncThreshold()` controls when playback tries to catch up; its default of 0.5 seconds is not a maximum lag. When decoding cannot keep up, lag depends on the keyframe interval and how far decoding falls behind; under heavy load it can reach a few times the interval.

Forward catch-up jumps use the container's seek index. A file without one (for example some Matroska files) is only decoded forward, without jumps. Remux it to MP4 without re-encoding:

```sh
ffmpeg -i in.mkv -c copy out.mp4
```

When recording with `VideoWriter`, set `VideoRecordSettings::keyframeInterval` in `tcApp::setup()` before passing the settings to `open()` (in frames; `30` is one second at 30 fps):

```cpp
// tcApp.cpp (before passing settings to open())
void tcApp::setup() {
    VideoRecordSettings settings;
    settings.keyframeInterval = 30;
}
```
