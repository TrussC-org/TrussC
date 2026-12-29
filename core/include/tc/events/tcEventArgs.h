#pragma once

// =============================================================================
// tcEventArgs - Event argument structures
// =============================================================================

#include <cstdint>
#include <cstddef>
#include <vector>
#include <string>
#include <filesystem>
#include "../app/tcAppearance.h"
#include "tcMath.h"   // Vec2

namespace trussc {

struct AppearanceEventArgs {
    Appearance appearance = Appearance::Light;
};

// Process-level open request: no window, position, or consumption flag.
struct FilesOpenedEventArgs {
    std::vector<std::filesystem::path> files;
};

// ---------------------------------------------------------------------------
// Mouse button identifier (values match SAPP_MOUSEBUTTON_*)
// ---------------------------------------------------------------------------
enum class MouseButton {
    Left   = 0,      // SAPP_MOUSEBUTTON_LEFT
    Right  = 1,      // SAPP_MOUSEBUTTON_RIGHT
    Middle = 2,      // SAPP_MOUSEBUTTON_MIDDLE
    None   = 0x100,  // SAPP_MOUSEBUTTON_INVALID (no button; e.g. during a plain move)
};

// ---------------------------------------------------------------------------
// Keyboard event arguments
// ---------------------------------------------------------------------------
enum class ImePresentation { System, Inline };

// Full marked-text snapshot. All offsets count Unicode scalars; ranges are
// half-open. Empty text ends/cancels composition. Commits use charInput only.
struct ImeCompositionEventArgs {
    struct Range { size_t start = 0, end = 0; };
    enum class Style { Unspecified, Input, Converted, Target, Error };
    struct Segment { size_t start = 0, end = 0; Style style = Style::Unspecified; };
    std::u32string text;
    size_t caret = 0;
    Range selection;
    std::vector<Segment> segments;
    bool consumed = false;
};

struct CharEventArgs {
    uint32_t codepoint = 0;
    bool isRepeat = false;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool super = false;
    bool consumed = false;
    bool injected = false;
    std::string sourceTag;
};

struct KeyEventArgs {
    int key = 0;              // Key code (SAPP_KEYCODE_*)
    bool isRepeat = false;    // Whether this is a repeat input
    bool shift = false;       // Shift key
    bool ctrl = false;        // Ctrl key
    bool alt = false;         // Alt key
    bool super = false;       // Super/Command key
    // Set by a listener to stop propagation to lower-priority listeners
    // (Event<T>::notify breaks once this is true). See tcEvent.h.
    bool consumed = false;
    bool injected = false;
    std::string sourceTag;
};

// ---------------------------------------------------------------------------
// Mouse event arguments
// ---------------------------------------------------------------------------
// There is one struct per event kind so that no field is ever meaningless
// (a move carries no button, a press carries no delta, etc.).
//
// Coordinate convention (the rich Vec2 fields):
//   - `pos`       : pick ray intersection with the receiving node's local z=0 plane.
//                   At app level this is the screen position.
//   - `globalPos` : position in SCREEN space.
//   When handled at app level (events().mouseXxx or App::mouseXxx) there is no
//   node transform, so `pos == globalPos`. Inside a Node's onMouseXxx the two
//   differ by that node's transform.
//   - `delta`/`globalDelta` follow the same local/screen split (movement since
//   the previous event).
//
// Legacy scalar fields (`x`/`y`/`deltaX`/`deltaY`/`scrollX`/`scrollY`) mirror
// the Vec2 fields and are kept for source compatibility
// with pre-rich code. They are synced from the canonical Vec2 fields via
// syncLegacy(). These mirrors are scheduled to be removed at v1.0 (a migration
// guide will accompany the cut); new code should prefer the Vec2 forms.
// `button` uses MouseButton; compare with MouseButton::Left, Right or Middle.

// Mouse pressed / released
struct MouseEventArgs {
    // Legacy mirrors (source-compat; removed at v1.0)
    float x = 0.0f;           // == pos.x
    float y = 0.0f;           // == pos.y
    MouseButton button = MouseButton::Left;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool super = false;
    // Rich (canonical)
    Vec2 pos;                 // Local position (== globalPos at app level)
    Vec2 globalPos;           // Screen position
    // No delta here: a press/release has no movement of its own (the cursor's
    // travel is delivered by the preceding mouseMoved/mouseDragged). Movement
    // lives on MouseMoveEventArgs / MouseDragEventArgs.
    bool consumed = false;    // Stop propagation to lower-priority listeners (see tcEvent.h)

    // Sync legacy scalar mirrors from the canonical Vec2 fields.
    void syncLegacy() { x = pos.x; y = pos.y; }
    bool injected = false;
    std::string sourceTag;
};

// Mouse moved (no button)
struct MouseMoveEventArgs {
    // Legacy mirrors (source-compat; removed at v1.0)
    float x = 0.0f;           // == pos.x
    float y = 0.0f;           // == pos.y
    float deltaX = 0.0f;      // == delta.x
    float deltaY = 0.0f;      // == delta.y
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool super = false;
    // Rich (canonical)
    Vec2 pos;
    Vec2 globalPos;
    Vec2 delta;               // Movement since last event, local space
    Vec2 globalDelta;         // Movement since last event, screen space
    bool consumed = false;    // Stop propagation to lower-priority listeners (see tcEvent.h)

    void syncLegacy() { x = pos.x; y = pos.y; deltaX = delta.x; deltaY = delta.y; }
    bool injected = false;
    std::string sourceTag;
};

// Mouse dragged (move with a button held)
struct MouseDragEventArgs {
    // Legacy mirrors (source-compat; removed at v1.0)
    float x = 0.0f;           // == pos.x
    float y = 0.0f;           // == pos.y
    float deltaX = 0.0f;      // == delta.x
    float deltaY = 0.0f;      // == delta.y
    MouseButton button = MouseButton::Left;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool super = false;
    // Rich (canonical)
    Vec2 pos;
    Vec2 globalPos;
    Vec2 delta;
    Vec2 globalDelta;
    bool consumed = false;    // Stop propagation to lower-priority listeners (see tcEvent.h)

    void syncLegacy() { x = pos.x; y = pos.y; deltaX = delta.x; deltaY = delta.y; }
    bool injected = false;
    std::string sourceTag;
};

// ---------------------------------------------------------------------------
// Mouse scroll event arguments
// ---------------------------------------------------------------------------
struct ScrollEventArgs {
    // Legacy mirrors (source-compat; removed at v1.0)
    float scrollX = 0.0f;     // == scroll.x
    float scrollY = 0.0f;     // == scroll.y
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool super = false;
    // Rich (canonical)
    Vec2 pos;                 // Local position of the cursor (== globalPos at app level)
    Vec2 globalPos;           // Screen position of the cursor
    Vec2 scroll;              // Scroll amount (x: horizontal, y: vertical)
    bool consumed = false;    // Stop propagation to lower-priority listeners (see tcEvent.h)

    void syncLegacy() { scrollX = scroll.x; scrollY = scroll.y; }
    bool injected = false;
    std::string sourceTag;
};

// ---------------------------------------------------------------------------
// Internal mouse-move carrier
// ---------------------------------------------------------------------------
// move/drag dispatch flows a single rich carrier through the plumbing (OS ->
// App -> node tree); the public move/drag boundary builds the specific type
// from it. This is internal: press/release never carry movement, so they use
// the lean public MouseEventArgs directly and never touch this type.
namespace internal {

struct MouseEventRaw {
    Vec2 pos;                 // Local position (== globalPos at app level)
    Vec2 globalPos;           // Screen position
    Vec2 delta;               // Movement since last event, local space
    Vec2 globalDelta;         // Movement since last event, screen space
    int button = 0;           // Integer button held during a drag (0 on a move)
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool super = false;
    bool consumed = false;    // Stop propagation to lower-priority listeners (see tcEvent.h)
    bool injected = false;
    std::string sourceTag;
};

// ---------------------------------------------------------------------------
// Carrier -> per-event converters
// ---------------------------------------------------------------------------
inline MouseMoveEventArgs toMoveArgs(const MouseEventRaw& m) {
    MouseMoveEventArgs a;
    a.pos = m.pos; a.globalPos = m.globalPos;
    a.delta = m.delta; a.globalDelta = m.globalDelta;
    a.shift = m.shift; a.ctrl = m.ctrl; a.alt = m.alt; a.super = m.super;
    a.consumed = m.consumed;
    a.injected = m.injected;
    a.sourceTag = m.sourceTag;
    a.syncLegacy();
    return a;
}

inline MouseDragEventArgs toDragArgs(const MouseEventRaw& m) {
    MouseDragEventArgs a;
    a.pos = m.pos; a.globalPos = m.globalPos;
    a.delta = m.delta; a.globalDelta = m.globalDelta;
    a.button = static_cast<MouseButton>(m.button);
    a.shift = m.shift; a.ctrl = m.ctrl; a.alt = m.alt; a.super = m.super;
    a.consumed = m.consumed;
    a.injected = m.injected;
    a.sourceTag = m.sourceTag;
    a.syncLegacy();
    return a;
}

// Typed input reaches the App unchanged; only the tree uses the raw carrier.
template<class T>
inline MouseEventRaw toRaw(const T& a) {
    MouseEventRaw m;
    m.pos = a.pos; m.globalPos = a.globalPos;
    m.delta = a.delta; m.globalDelta = a.globalDelta;
    if constexpr (requires { a.button; }) m.button = static_cast<int>(a.button);
    m.shift = a.shift; m.ctrl = a.ctrl; m.alt = a.alt; m.super = a.super;
    m.consumed = a.consumed;
    m.injected = a.injected;
    m.sourceTag = a.sourceTag;
    return m;
}

} // namespace internal

// ---------------------------------------------------------------------------
// Window resize event arguments
// ---------------------------------------------------------------------------
/// Visibility of a window, including minimization.
struct OccludedEventArgs {
    bool occluded = false;
};

struct ResizeEventArgs {
    int width = 0;
    int height = 0;
};

/// Keyboard focus of a window: true when the window gained it, false when it lost it.
struct FocusEventArgs {
    bool focused = false;
};

// ---------------------------------------------------------------------------
// Drag & drop event arguments
// ---------------------------------------------------------------------------
struct DragDropEventArgs {
    std::vector<std::filesystem::path> files;  // Readable paths; Web supplies asynchronous in-memory copies
    float x = 0.0f;
    float y = 0.0f;
};

// ---------------------------------------------------------------------------
// Clipboard paste event arguments
// ---------------------------------------------------------------------------
// Fired on the platform paste gesture (macOS: Cmd+V, others: Ctrl+V, Web:
// browser 'paste' event). `text` is the pasted clipboard content, already
// read for you — no need to call getClipboardString() yourself. This is the
// only reliable way to read the clipboard on the Web platform, where arbitrary
// getClipboardString() calls are blocked by the browser.
struct ClipboardPastedEventArgs {
    std::string text;  // Pasted clipboard content
};

// ---------------------------------------------------------------------------
// Touch point (single finger)
// ---------------------------------------------------------------------------
struct TouchPoint {
    int id = 0;               // Touch ID (persistent across move)
    float x = 0.0f;
    float y = 0.0f;
    float pressure = 1.0f;    // Touch pressure (0.0-1.0, default 1.0; not yet reported by sokol)
    bool changed = false;     // Whether this touch was part of the current action
};

// ---------------------------------------------------------------------------
// Touch event arguments (multi-touch)
// ---------------------------------------------------------------------------
struct TouchEventArgs {
    // Backend bound, not the vector size: at most SAPP_MAX_TOUCHPOINTS points per event.
    static constexpr int MAX_TOUCHES = 32;  // Matches SAPP_MAX_TOUCHPOINTS
    std::vector<TouchPoint> touches;
    bool cancelled = false;   // true when touchReleased is due to system cancellation
                              // (e.g. incoming call, system gesture). Released is still
                              // fired — check this flag for cancellation-specific handling.

    // Convenience: first touch
    float x() const { return !touches.empty() ? touches.front().x : 0.0f; }
    float y() const { return !touches.empty() ? touches.front().y : 0.0f; }
    int id() const { return !touches.empty() ? touches.front().id : 0; }
    bool injected = false;
    std::string sourceTag;
};

// ---------------------------------------------------------------------------
// Console input event arguments (commands from stdin)
// ---------------------------------------------------------------------------
struct ConsoleEventArgs {
    std::string raw;               // Raw input line (e.g., "tcdebug screenshot /tmp/a.png")
    std::vector<std::string> args; // Parsed by whitespace (e.g., ["tcdebug", "screenshot", "/tmp/a.png"])
};

// ---------------------------------------------------------------------------
// Exit request event arguments
// ---------------------------------------------------------------------------
struct ExitRequestEventArgs {
    bool cancel = false;           // Set to true to cancel the exit
    std::string reason;            // Optional Windows shutdown-block explanation
};

// Android Back request. Set cancel to skip Android's default Back behavior.
struct BackPressedEventArgs {
    bool cancel = false;
};

// OS close request for one Window. Each listener gets a fresh payload.
struct CloseRequestEventArgs {
    bool cancel = false;
};

// D3D11 device loss. The reason contains GetDeviceRemovedReason HRESULT bits.
struct DeviceLostEventArgs {
    uint32_t reason = 0;
    bool cancel = false;           // Set true to keep running without GPU recovery
};

// A peripheral (serial port, camera, MIDI port, ...) the OS reported lost, for
// the onDisconnect event of the device classes. Not the graphics device:
// that is DeviceLostEventArgs above. See docs/architecture/DEVICE_LIFECYCLE.md.
struct DeviceDisconnectEventArgs {
    std::string reason;            // Human-readable, e.g. "read: Input/output error"
};

} // namespace trussc
