# TrussC vs openFrameworks

## API Mapping (oF → TrussC)

TrussC keeps the `setup()`, `update()` and `draw()` lifecycle and immediate drawing style familiar to openFrameworks users. Use this table to find equivalent APIs; the sections below explain the main differences.

<!-- AUTO-GENERATED-START -->

### **App Structure**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofSystemAlertDialog` | `alertDialog(title, message)` |  |
| `ofGetMouseX` | `getMouseX()` |  |
| `ofGetMouseY` | `getMouseY()` |  |
| `ofGetHeight` | `getWindowHeight()` |  |
| `ofGetWindowSize` | `getWindowSize()` |  |
| `ofGetWidth` | `getWindowWidth()` |  |
| `ofHideCursor` | `hideCursor()` |  |
| `ofGetWindowMode` | `isFullscreen()` |  |
| `ofGetKeyPressed` | `isKeyPressed(key)` |  |
| `ofGetMousePressed` | `isMousePressed()` |  |
| `ofLaunchBrowser` | `launchBrowser(url)` |  |
| `ofSystemLoadDialog` | `loadDialog(title, message, defaultPath, folderSelection)` |  |
| `ofSystemSaveDialog` | `saveDialog(title, message, defaultPath, defaultName)` |  |
| `ofSetFullscreen` | `setFullscreen(full)` |  |
| `ofShowCursor` | `showCursor()` |  |

### **Graphics**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofBeginShape` | `beginShape()` |  |
| `ofClear / ofBackground` | `clear(r, g, b, a)` |  |
| `ofDrawBitmapString` | `drawBitmapString(text, pos, screenFixed)` |  |
| `ofDrawBitmapStringHighlight` | `drawBitmapStringHighlight(text, x, y, background, foreground)` |  |
| `ofDrawBox` | `drawBox(w, h, d)` |  |
| `ofDrawCircle` | `drawCircle(center, radius)` |  |
| `ofDrawCone` | `drawCone(radius, height, resolution)` |  |
| `ofDrawCurve` | `drawCurve(p0, p1, p2, p3)` |  |
| `ofDrawEllipse` | `drawEllipse(center, radii)` |  |
| `ofDrawLine` | `drawLine(p1, p2)` |  |
| `ofDrawRectangle` | `drawRect(pos, size)` |  |
| `ofDrawRectRounded` | `drawRectRounded(pos, size, radius)` |  |
| `ofDrawSphere` | `drawSphere(radius, resolution)` |  |
| `ofDrawTriangle` | `drawTriangle(p1, p2, p3)` |  |
| `ofEndShape` | `endShape(close)` |  |
| `ofFill` | `fill()` |  |
| `ofNoFill` | `noFill()` |  |
| `ofPopStyle` | `popStyle()` |  |
| `ofPushStyle` | `pushStyle()` | Scope-bound form: auto s = scopedStyle(); |
| `ofEnableBlendMode` | `setBlendMode(mode)` |  |
| `ofSetColor` | `setColor(r, g, b, a)` | Range 0-1 instead of 0-255 |
| `ofSetFrameRate` | `setFps(fps)` |  |
| `ofSetLineWidth` | `setStrokeWeight(weight)` | Only drawStroke() / beginStroke(); drawLine() and noFill() outlines stay 1px |
| `ofVertex` | `vertex(x, y, z)` |  |

### **Transform**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofPopMatrix` | `popMatrix()` |  |
| `ofPushMatrix` | `pushMatrix()` | Scope-bound form: auto m = scopedMatrix(); |
| `ofRotateRad` | `rotate(radians)` | Always radians (not degrees like oF default) |
| `ofRotateDeg` | `rotateDeg(degrees)` |  |
| `ofScale` | `scale(s)` |  |
| `ofTranslate` | `translate(pos)` |  |

### **Math**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofAngleDifferenceRadians` | `angleDifference(angle1, angle2)` |  |
| `ofAngleDifferenceDegrees` | `angleDifferenceDeg(deg1, deg2)` |  |
| `ofClamp` | `clamp(value, min, max)` |  |
| `ofDegToRad` | `deg2rad(deg)` |  |
| `ofDist` | `dist(x1, y1, x2, y2)` |  |
| `ofDistSquared` | `distSquared(x1, y1, x2, y2)` |  |
| `ofLerp` | `lerp(a, b, t)` | std::lerp (C++20) |
| `ofNoise` | `noise(x)` |  |
| `ofRadToDeg` | `rad2deg(rad)` |  |
| `ofRandom` | `random()` |  |
| `ofSeedRandom` | `randomSeed(seed)` |  |
| `ofMap` | `remap(value, inMin, inMax, outMin, outMax)` |  |
| `ofSign` | `sign(value)` |  |
| `ofSignedNoise` | `signedNoise(x)` |  |
| `ofWrap` | `wrap(value, min, max)` |  |

### **Font**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofTrueTypeFont` | `Font` |  |
| `font.drawString(text, x, y)` | `font.drawString(text, x, y)` | Same |
| `font.load("font.ttf", size)` | `font.load("font.ttf", size)` | Same |

### **3D Primitives**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofSetupScreenOrtho` | `setupScreenOrtho()` |  |
| `ofSetupScreenPerspective` | `setupScreenPerspectiveDeg(fovDeg, nearDist, farDist)` |  |
| `ofWorldToScreen` | `worldToScreen(worldPos)` |  |

### **Video**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `grabber.draw(x, y)` | `grabber.draw(x, y)` |  |
| `grabber.isFrameNew()` | `grabber.isFrameNew()` |  |
| `grabber.setup(w, h)` | `grabber.setup(w, h)` |  |
| `grabber.update()` | `grabber.update()` |  |
| `ofVideoGrabber` | `VideoGrabber` |  |

### **Time**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofGetDay` | `getDay()` |  |
| `ofGetLastFrameTime` | `getDeltaTime()` |  |
| `ofGetElapsedTimef` | `getElapsedTimef()` |  |
| `ofGetElapsedTimeMicros` | `getElapsedTimeMicros()` |  |
| `ofGetElapsedTimeMillis` | `getElapsedTimeMillis()` |  |
| `ofGetFrameNum` | `getFrameCount()` |  |
| `ofGetFrameRate` | `getFrameRate()` |  |
| `ofGetHours` | `getHours()` |  |
| `ofGetMinutes` | `getMinutes()` |  |
| `ofGetMonth` | `getMonth()` |  |
| `ofGetSeconds` | `getSeconds()` |  |
| `ofGetSystemTimeMillis` | `getSystemTimeMillis()` |  |
| `ofGetTimestampString` | `getTimestampString(timestampFormat)` |  |
| `ofGetWeekday` | `getWeekday()` |  |
| `ofGetYear` | `getYear()` |  |
| `ofResetElapsedTimeCounter` | `resetElapsedTimeCounter()` |  |

### **Utility**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofGetVersionInfo` | `getVersion()` |  |
| `ofJoinString` | `joinString(stringElements, delimiter)` |  |
| `ofLog` | `logNotice(module)` |  |
| `ofSystem` | `runProcess(args, workingDir)` |  |
| `ofSplitString` | `splitString(source, delimiter, ignoreEmpty, trim)` |  |
| `ofStringReplace` | `stringReplace(input, searchStr, replaceStr)` |  |
| `ofToFloat` | `toFloat(str)` |  |
| `ofToInt` | `toInt(str)` |  |
| `ofToLower` | `toLower(src)` |  |
| `ofToString` | `toString(value)` |  |
| `ofToUpper` | `toUpper(src)` |  |

### **GUI**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofxGui / ofxImGui` | `Dear ImGui (tcxImGui addon)` | tcxImGui addon (not in core) |

### **I/O**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofSystemLoadDialog()` | `loadDialog()` | loadDialogAsync() for a non-blocking variant |
| `ofLoadJson(path)` | `loadJson(path)` | nlohmann/json |
| `-` | `loadXml(path)` | pugixml |
| `ofSystemSaveDialog()` | `saveDialog()` | saveDialogAsync() for a non-blocking variant |

### **Network**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofxOsc` | `tcx::osc::Receiver / tcx::osc::Sender` | tcxOsc addon |

### **Log**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `ofLogError()` | `logError()` |  |
| `ofLog()` | `logNotice()` |  |
| `ofLogWarning()` | `logWarning()` |  |

### **Thread**

| openFrameworks | TrussC | Notes |
|:---|:---|:---|
| `-` | `runOnMainThread(func)` | Execute on the main thread |
| `ofScopedLock` | `std::lock_guard / std::scoped_lock` |  |
| `ofMutex` | `std::mutex` | TrussC has no wrapper; use std::mutex |
| `ofThread` | `Thread` | Subclass and override threadedFunction(); startThread() / waitForThread() |

<!-- AUTO-GENERATED-END -->

## Structure and local coordinates

TrussC includes a scene graph: parent transforms apply to children, and mouse events arrive in each node's local coordinates. This reduces manual coordinate conversion for nested, rotated or scaled controls.

Nodes use `shared_ptr` ownership and `weak_ptr` references. Releasing a parent releases its ownership of its children; other shared owners can keep a child alive. Build the tree in `setup()`, after shared ownership is established:

```cpp
// tcApp.cpp
void tcApp::setup() {
    auto parent = make_shared<Node>();
    auto child = make_shared<Node>();
    parent->addChild(child);
    addChild(parent);
}
```

RectNode hit testing follows draw order. Returning `true` from a mouse handler consumes the event so nodes behind it do not receive it:

```cpp
// tcApp.h
bool onMousePress(const MouseEventArgs& e) override;
// tcApp.cpp
bool tcApp::onMousePress(const MouseEventArgs& e) {
    logNotice() << e.pos;
    return true;
}
```

## Rendering backends

TrussC uses Sokol with Metal, D3D11, OpenGL/OpenGL ES, WebGPU and an experimental Vulkan backend. openFrameworks uses OpenGL. See [BUILD_SYSTEM.md](BUILD_SYSTEM.md#experimental-vulkan-build-linux-and-windows) for Vulkan's limitations and [WEB_BUILD.md](WEB_BUILD.md) for browser builds.

## Main-thread timers

Use Node's `callAfter()` for delayed work and `callEvery()` for recurring work. These synchronous timers run on the main thread during updates, so the callback can update the scene without introducing a worker thread:

```cpp
// tcApp.cpp
void tcApp::setup() {
    callAfter(3.0, []() {
        logNotice() << "Three seconds elapsed";
    });
    callEvery(1.0, []() {
        logNotice() << "One second elapsed";
    });
}
```

## Drawing and update rates

Thick strokes and event-driven redraw are built in. Use `beginStroke()` / `endStroke()` for thick lines:

```cpp
// tcApp.cpp
void tcApp::draw() {
    setStrokeWeight(5.0f);
    beginStroke();
    vertex(0, 0);
    vertex(100, 50);
    vertex(200, 0);
    endStroke();
}
```

Choose synchronized updates and drawing with `setFps()`, or separate rates with `setIndependentFps()`:

```cpp
// tcApp.cpp
void tcApp::setup() {
    setIndependentFps(120, VSYNC);
}
```

In `EVENT_DRIVEN` mode, request a frame after each visible change:

```cpp
// tcApp.cpp
void tcApp::setup() {
    setFps(EVENT_DRIVEN);
}
void tcApp::keyPressed(int) {
    redraw();
}
```

Examples assume the corresponding method declarations in `tcApp.h`, which includes `<TrussC.h>` and uses namespaces `tc` and `std`.

## Addons and builds

TrussC uses CMake to propagate include paths and library links. List addon names in `addons.make`, then run `trusscli update`:

```make
# addons.make
tcxOsc
```

```sh
trusscli update
```

Addon names use the `tcx` prefix and public types use addon namespaces, such as `tcx::osc::Receiver`. See [ADDONS.md](ADDONS.md) for installation, dependencies and folder conventions.

## File paths

`getAbsolutePath(p)` now resolves relative paths against the data folder, like `ofFilePath::getAbsolutePath(p)`; absolute paths pass through unchanged. It returns a UTF-8 string, while `getDataPath(p)` returns an absolute `fs::path`. To preserve the earlier working-directory behavior, use:

```cpp
void tcApp::setup() { auto path = joinPath(getWorkingDir(), "a.png"); }
```

## Choosing a framework

openFrameworks has an established collection of addons, tutorials and support for older peripherals. TrussC offers a built-in scene graph, local-coordinate mouse events, synchronous timers and MCP tools for inspecting a running app. Check the addons and platform support your project needs before choosing.
