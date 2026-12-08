#pragma once
// Minimal terminal control for trusscli's live views (profile --watch): raw keys,
// the alternate screen and the current size. No curses; SGR/CSI sequences only.
#include <optional>
#include <string>

namespace terminal {
struct Size { int columns = 80, rows = 24; };
// True when both stdin and stdout are a terminal.
bool interactive();
// Queried on every call (a resize needs no signal handler); defaults when unknown.
Size size();
// Raw mode for the lifetime of the object: no echo, no line buffering, signals kept
// (Ctrl+C still delivers SIGINT). Restores the previous mode on destruction.
class RawMode {
public:
    RawMode();
    ~RawMode();
    RawMode(const RawMode&) = delete;
    RawMode& operator=(const RawMode&) = delete;
    bool active() const { return active_; }
private:
    bool active_ = false;
#ifdef _WIN32
    unsigned long inputMode_ = 0, outputMode_ = 0;
    unsigned int outputCodePage_ = 0;
#else
    char saved_[128]; // termios, kept opaque to the header
#endif
};
// Alternate screen for the lifetime of the object; the normal screen is left as it was.
class AlternateScreen {
public:
    AlternateScreen();
    ~AlternateScreen();
    AlternateScreen(const AlternateScreen&) = delete;
    AlternateScreen& operator=(const AlternateScreen&) = delete;
};
// One key within the timeout (ms), or nullopt. Arrow keys and other escape sequences
// come back as their final byte with bit 7 set, so single letters are never confused.
std::optional<char> readKey(int timeoutMs);
// Clears the screen and homes the cursor.
void clearScreen();
// Writes raw text to the terminal (stdout), unbuffered.
void write(const std::string& text);
}
