# Debugging

## 1. Read and save TrussC logs

When an app misbehaves, read the log, match the symptom, then run it under the debugger or profiler. This guide goes in that order.

Desktop console and file lines have this format (produced by `logError("tcApp") << "Could not load image";`):

```text
[14:23:05.042] [ERROR] [tcApp] Could not load image
```

Fields: local time, severity, optional module, message. `[ERROR]` means an operation failed; `[WARNING]` means something unexpected happened but the app recovered. Android logcat supplies its own time and priority around the message.

Find the log in the terminal, VS Code Terminal/Debug Console, or Xcode debug console. On Android, use Android Studio's Logcat window or `adb logcat -s TrussC`.

Set `TRUSSC_LOG_FILE` in the launch environment to capture native startup failures before `setup()`. For example, in a Linux/macOS terminal:

```sh
TRUSSC_LOG_FILE=/tmp/trussc-debug.log ./myApp
```

In app code, open a file in `tcApp::setup()`:

```cpp
void tcApp::setup() {
    if (!setLogFile("logs/app.log")) return;
}
```

Files append; relative paths use `getDataPath()`, creating missing parent folders. `setLogFile()` logs failures and returns a boolean-testable `SaveResult`. On Web, use `setLogFile()` as shown instead of the environment variable; files live in the browser's virtual filesystem.

Windows Release builds hide the console; to keep it, add this to `local.cmake`:

```cmake
# local.cmake
if(WIN32)
    target_compile_definitions(${PROJECT_NAME} PRIVATE TRUSSC_SHOW_CONSOLE)
endif()
```

## 2. Search the log message

An error message can help you find the cause of a TrussC app's failure. Search for the message, or paste it into the chat on [trussc.org](https://trussc.org/) with what you were doing and your OS.

## 3. Match the symptom to the cause

Use this table to choose a fix, then apply the corresponding example below. Examples use `using namespace tc;` and `using namespace std;` in `tcApp.h`.

| Symptom | Likely cause | Fix |
| --- | --- | --- |
| Nothing updates in `EVENT_DRIVEN` mode | No redraw request | Request a frame |
| File not found | Wrong data path | Resolve the data path |
| Crash in `addChild()` in a constructor | Shared ownership is not ready | Build the tree in setup |
| Drawing from a worker callback | Node/GPU work needs the main thread | Deliver on the main thread |
| macOS Problem Report after a crash | Abnormal termination | Read the crashed-thread backtrace and app logs; rerun under a debugger |

#### Request a frame

Request a frame after each visible change:

```cpp
// tcApp.cpp
void tcApp::keyPressed(int) {
    redraw();
}
```

#### Resolve the data path

Put `image.png` in `bin/data/` and inspect its resolved path:

```cpp
// tcApp.cpp
void tcApp::setup() {
    logNotice() << getDataPath("image.png");
}
```

#### Build the tree in setup

Add children in `setup()`, including in your own Node subclasses:

```cpp
// tcApp.cpp
void tcApp::setup() {
    addChild(make_shared<Node>());
}
```

#### Deliver on the main thread

Keep the listener as a member and deliver state changes on the main thread. Draw in `draw()`; the complete example in section 5 shows a log listener.

```cpp
// tcApp.h
EventListener listener;
// tcApp.cpp (inside setup())
listener = getLogger().onLog.listen([](LogEventArgs&) {
    redraw();
}, Deliver::Main);
```

## 4. Find the crash site with a debugger

A debugger can stop a crashing TrussC app at the failing code. Open the generated project in VS Code and press **F5**. Use CodeLLDB on Linux/macOS and the C/C++ extension's `cppvsdbg` on Windows VS Code, as described in [GET_STARTED.md › Editor Setup](../GET_STARTED.md#editor-setup). Inspect the call stack and the first frame in your code. For Windows editor forks, use the CodeLLDB configuration from that section.

In Xcode, run the app with **Product → Run** and inspect the stopped thread's call stack in the Debug navigator.

## 5. Choose log levels and show logs in the app

TrussC log levels control how much detail each output shows, and a log listener lets you display messages in the app. Write messages with `logVerbose()`, `logNotice()`, `logWarning()`, `logError()`, and `logFatal()` using stream insertion (`<<`).

| Level (`LogLevel::…`) | Meaning |
| --- | --- |
| `Verbose` | Debugging detail; hidden by default |
| `Notice` | Normal information; default threshold for each output |
| `Warning` | Unexpected but recoverable |
| `Error` | An operation failed |
| `Fatal` | Cannot continue (logging itself does not terminate the app) |
| `Silent` | Turns an output off |

Three outputs have independent thresholds; an event also carries logs:

- **Console:** desktop/Web use stdout for Verbose/Notice and stderr for Warning and higher; iOS uses `os_log`; Android uses logcat, tag `TrussC`.
- **File:** opened with `setLogFile()` or `TRUSSC_LOG_FILE`.
- **System:** macOS uses `os_log` (Console.app, subsystem `org.trussc`, category `TrussC`); Windows uses `OutputDebugStringW` (Visual Studio Output or DebugView). Other platforms have no separate system output. macOS skips duplicates when Xcode mirrors system logs.
- **`getLogger().onLog`:** receives every line regardless of output thresholds.

A threshold admits that level and higher. In `tcApp::setup()`, keep the console at Notice while saving Verbose detail:

```cpp
// tcApp.cpp
void tcApp::setup() {
    setLogLevel(LogLevel::Notice);
    setFileLogLevel(LogLevel::Verbose);
    if (!setLogFile("logs/app.log")) return;
}
```

`TRUSSC_LOG_FILE` uses the file threshold (Notice by default) to filter lines.

`setLogLevel()` resets all three thresholds; subsequent `setConsoleLogLevel()`, `setFileLogLevel()`, or `setSystemLogLevel()` calls override one. Runtime exit protocol records reach an open log file even at Silent.

### Show logs in the app

Log listeners receive every line regardless of output thresholds (see [Choose log levels](#5-choose-log-levels-and-show-logs-in-the-app)). Examples use TrussC's usual `using namespace tc;` in `tcApp.h`.

Keep an in-app listener as a member; destroying its `EventListener` disconnects it. Callbacks normally run on the emitting thread. This `tcApp` uses `Deliver::Main` for safe state updates, then draws the latest message in `draw()`:

```cpp
// tcApp.h
std::string latestLog;
EventListener logListener;

// tcApp.cpp
void tcApp::setup() {
    logListener = getLogger().onLog.listen([this](LogEventArgs& e) {
        latestLog = e.timestamp + " [" + logLevelToString(e.level) + "] " + e.message;
        redraw();
    }, Deliver::Main);
}
void tcApp::draw() {
    drawBitmapString(latestLog, 10, 20);
}
```

## 6. Find what makes the app slow

When the frame rate drops or the app stutters, profile it instead of guessing. Run the app from
TrussC Hub, open **PROFILER** on the Monitor screen and press **START**: the **Callstack** view shows
which of your functions take the most milliseconds per frame, and **Nodes** shows it per Node (name your
Nodes with `setName()` so they are easy to find). No code changes are needed; the default RelWithDebInfo
build includes the profiler, Release builds leave it out. See
[PROFILER.md](PROFILER.md) for capture methods and platform caveats, and [TrussC_Hub.md › PROFILER](TrussC_Hub.md#4-profiler--where-the-time-goes) for the views.

A memory figure that keeps climbing in the Hub's **HEALTH** card points to a leak; the Hub flags a
steady rise and estimates when free memory would run out.

Contributors testing resource growth in TrussC itself should use [Resource soak tests](../dev/SOAK_TESTS.md).

## 7. Look up TrussC pitfalls and API details

For more TrussC symptoms and API details, consult [RECIPES.md](../RECIPES.md) or search the documentation on [trussc.org](https://trussc.org/).
