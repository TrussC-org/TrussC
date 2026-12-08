#include "Terminal.h"
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <windows.h>
#include <io.h>
#else
#include <poll.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#endif

// The Windows and macOS paths were written alongside the Linux one but have only been
// compiled and run on Linux so far (prototype).
namespace terminal {
bool interactive() {
#ifdef _WIN32
    return _isatty(_fileno(stdin)) && _isatty(_fileno(stdout));
#else
    return isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
#endif
}
Size size() {
    Size result;
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO info;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
        result.columns = info.srWindow.Right - info.srWindow.Left + 1;
        result.rows = info.srWindow.Bottom - info.srWindow.Top + 1;
    }
#else
    winsize ws{};
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_col > 0 && ws.ws_row > 0) {
        result.columns = ws.ws_col;
        result.rows = ws.ws_row;
    }
#endif
    return result;
}
RawMode::RawMode() {
#ifdef _WIN32
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD inMode = 0, outMode = 0;
    if (!GetConsoleMode(in, &inMode) || !GetConsoleMode(out, &outMode)) return;
    inputMode_ = inMode;
    outputMode_ = outMode;
    outputCodePage_ = GetConsoleOutputCP();
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleMode(in, (inMode & ~(ENABLE_LINE_INPUT | ENABLE_ECHO_INPUT)) | ENABLE_PROCESSED_INPUT | ENABLE_VIRTUAL_TERMINAL_INPUT);
    SetConsoleMode(out, outMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    active_ = true;
#else
    static_assert(sizeof(termios) <= sizeof(saved_), "termios does not fit the saved buffer");
    termios current{};
    if (tcgetattr(STDIN_FILENO, &current) != 0) return;
    std::memcpy(saved_, &current, sizeof(current));
    current.c_lflag &= ~static_cast<tcflag_t>(ICANON | ECHO);  // ISIG stays: Ctrl+C is still SIGINT
    current.c_cc[VMIN] = 0;
    current.c_cc[VTIME] = 0;
    active_ = tcsetattr(STDIN_FILENO, TCSANOW, &current) == 0;
#endif
}
RawMode::~RawMode() {
    if (!active_) return;
#ifdef _WIN32
    if (outputCodePage_) SetConsoleOutputCP(outputCodePage_);
    SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), inputMode_);
    SetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), outputMode_);
#else
    termios saved{};
    std::memcpy(&saved, saved_, sizeof(saved));
    tcsetattr(STDIN_FILENO, TCSANOW, &saved);
#endif
}
AlternateScreen::AlternateScreen() { write("\x1b[?1049h\x1b[?25l\x1b[H\x1b[2J"); }
AlternateScreen::~AlternateScreen() { write("\x1b[?25h\x1b[?1049l"); }
std::optional<char> readKey(int timeoutMs) {
#ifdef _WIN32
    HANDLE in = GetStdHandle(STD_INPUT_HANDLE);
    if (WaitForSingleObject(in, static_cast<DWORD>(timeoutMs)) != WAIT_OBJECT_0) return std::nullopt;
    INPUT_RECORD record;
    DWORD count = 0;
    if (!ReadConsoleInputA(in, &record, 1, &count) || count == 0) return std::nullopt;
    if (record.EventType != KEY_EVENT || !record.Event.KeyEvent.bKeyDown) return std::nullopt;
    const auto& key = record.Event.KeyEvent;
    switch (key.wVirtualKeyCode) {
        case VK_UP: return static_cast<char>('A' | 0x80);
        case VK_DOWN: return static_cast<char>('B' | 0x80);
        case VK_RIGHT: return static_cast<char>('C' | 0x80);
        case VK_LEFT: return static_cast<char>('D' | 0x80);
        case VK_HOME: return static_cast<char>('H' | 0x80);
        case VK_END: return static_cast<char>('F' | 0x80);
        case VK_PRIOR: return static_cast<char>(0x85);
        case VK_NEXT: return static_cast<char>(0x86);
    }
    const char c = key.uChar.AsciiChar;
    return c ? std::optional<char>(c) : std::nullopt;
#else
    pollfd fd{STDIN_FILENO, POLLIN, 0};
    if (poll(&fd, 1, timeoutMs) <= 0 || !(fd.revents & POLLIN)) return std::nullopt;
    char c = 0;
    if (read(STDIN_FILENO, &c, 1) != 1) return std::nullopt;
    if (c != 0x1b) return c;
    // Escape sequence: swallow it, hand back its last byte marked so it cannot match a letter key.
    char last = 0, digit = 0;
    pollfd more{STDIN_FILENO, POLLIN, 0};
    while (poll(&more, 1, 10) > 0 && read(STDIN_FILENO, &c, 1) == 1) {
        last = c;
        if (c >= '0' && c <= '9') digit = c;
        if ((c >= 'A' && c <= 'Z') || c == '~') break;
    }
    if (last == '~') {
        if (digit == '5' || digit == '6') return static_cast<char>(0x80 | (digit - '0'));
        if (digit == '1' || digit == '7') last = 'H';
        if (digit == '4' || digit == '8') last = 'F';
    }
    return static_cast<char>(last | 0x80);
#endif
}
void clearScreen() { write("\x1b[H\x1b[2J"); }
void write(const std::string& text) {
    std::fwrite(text.data(), 1, text.size(), stdout);
    std::fflush(stdout);
}
}
