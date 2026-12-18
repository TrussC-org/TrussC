// Exercise production XKB conversion and X11 event dispatch on a private X server.
#define SOKOL_NO_ENTRY
#define SOKOL_GLCORE
#define SOKOL_APP_TC_IMPL
#include "tc_app.h"
#include <cstdio>
#include <vector>
namespace trussc::internal { void setExitReasonIfEmpty(const char*) {} }
namespace {
std::vector<sapp_event> received;
int failures = 0;
void check(const char* label, bool value) {
    std::printf("%s: %s\n", label, value ? "PASS" : "FAIL");
    if (!value) ++failures;
}
void onEvent(const sapp_event* event, sapp_tc_window, void*) { received.push_back(*event); }
}
int main() {
    Display* display = XOpenDisplay(nullptr);
    if (!display) { std::fputs("SKIP: private X11 display required\n", stderr); return 0; }
    _sapp_tc.display = display;
    _sapp_tc_window_t window{};
    window.win_id = 1; window.ready = true;
    window.xwin = XCreateSimpleWindow(display, DefaultRootWindow(display), 0, 0, 64, 64, 0, 0, 0);
    window.desc.event_cb = onEvent;
    _sapp_tc.windows[0] = &window; _sapp_tc.window_slots = 1;
    const KeyCode code = XKeysymToKeycode(display, XK_a);
    _sapp_tc.keycodes[code] = SAPP_KEYCODE_A;
    auto send = [&](int type, unsigned state) {
        XEvent event{}; event.type = type; event.xkey.display = display;
        event.xkey.window = window.xwin; event.xkey.keycode = code; event.xkey.state = state;
        // XSendEvent round trip, then the real production dispatcher.
        XSendEvent(display, window.xwin, False, 0, &event); XSync(display, False);
        XEvent delivered{}; XNextEvent(display, &delivered);
        _sapp_tc_x11_process_event(&delivered);
    };
    for (unsigned state : {0u, unsigned(ShiftMask), unsigned(LockMask), unsigned(ControlMask),
                           unsigned(Mod1Mask), unsigned(Mod5Mask)}) {
        received.clear();
        send(KeyPress, state); send(KeyRelease, state);
        const uint32_t expected = state & (Mod1Mask | Mod5Mask) ? 0 : state & (ShiftMask | LockMask) ? 'A' : 'a';
        check("one down, one CHAR, one up", received.size() == 3 &&
              received[0].type == SAPP_EVENTTYPE_KEY_DOWN && received[1].type == SAPP_EVENTTYPE_CHAR &&
              received[2].type == SAPP_EVENTTYPE_KEY_UP);
        if (received.size() != 3) continue;
        check("localized key character on both edges", received.front().char_code == expected && received.back().char_code == expected);
        check("physical key preserved", received.front().key_code == SAPP_KEYCODE_A && received.back().key_code == SAPP_KEYCODE_A);
        check("CHAR retains XLookupString semantics", received[1].char_code == (state & (ShiftMask | LockMask) ? 'A' : 'a'));
    }
    XKeyEvent event{}; event.keycode = XKeysymToKeycode(display, XK_Return);
    check("unprintable key is zero", _sapp_tc_x11_keyevent_to_unicode(&event) == 0);
    event.keycode = code; event.state = 0;
    received.clear(); send(KeyPress, 0); send(KeyPress, 0); send(KeyRelease, 0);
    check("repeat keeps metadata without extra CHAR", received.size() == 5 && received[2].key_repeat && received[2].char_code == 'a');
    XDestroyWindow(display, window.xwin); XCloseDisplay(display);
    return failures ? 1 : 0;
}
