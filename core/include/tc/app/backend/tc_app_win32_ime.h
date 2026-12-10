// TrussC-owned IMM implementation. Included after the Windows record/delivery
// helpers; host fixtures replace only the IMM/Win32 boundary.
#pragma once
#include "tc_app_ime.h"
#include <cmath>
#include <limits>

struct _sapp_tc_imm_context {
    HWND hwnd;
    HIMC value;
    explicit _sapp_tc_imm_context(HWND window) : hwnd(window), value(ImmGetContext(window)) {}
    ~_sapp_tc_imm_context() { if (value) ImmReleaseContext(hwnd, value); }
};

template<class T>
static bool _sapp_tc_imm_read(HIMC context, DWORD kind, std::vector<T>& data, size_t text_units = 0) {
    const LONG bytes = ImmGetCompositionStringW(context, kind, nullptr, 0);
    // Bound (IMM representation): byte counts must be nonnegative and contain whole elements.
    if (bytes < 0 || static_cast<size_t>(bytes) % sizeof(T)) return false;
    // Bound (IMM attributes): there must be exactly one attribute byte per known UTF-16 unit.
    if (kind == GCS_COMPATTR && static_cast<size_t>(bytes) != text_units) return false;
    // Bound (IMM clauses): text needs at most one DWORD offset per UTF-16 boundary, including its end.
    if (kind == GCS_COMPCLAUSE && static_cast<size_t>(bytes) / sizeof(DWORD) > text_units + 1) return false;
    data.resize(static_cast<size_t>(bytes) / sizeof(T));
    if (!bytes) return true;
    // Bound (IMM consistency): accept only the exact byte count queried before the read.
    return ImmGetCompositionStringW(context, kind, data.data(), static_cast<DWORD>(bytes)) == bytes;
}

static void _sapp_tc_win32_ime_emit(_sapp_tc_window_t* w, const _sapp_tc_ime_snapshot& snapshot) {
    sapp_event event{};
    event.type = SAPP_EVENTTYPE_TC_IME_COMPOSITION;
    event._tc_ime_composition = &snapshot;
    _sapp_tc_send(w, &event); // synchronous; snapshot owns data across reentry
}

static void _sapp_tc_win32_ime_clear(_sapp_tc_window_t* w) {
    if (!w->ime_active) return;
    w->ime_active = false;
    _sapp_tc_win32_ime_emit(w, {});
}

static void _sapp_tc_win32_ime_cancel(_sapp_tc_window_t* w) {
    const sapp_tc_window handle{w->win_id};
    const bool active = w->ime_active;
    w->ime_active = false; // nested ENDCOMPOSITION must not emit twice
    w->surrogate = 0;
    if (active || GetFocus() == w->hwnd) {
        _sapp_tc_imm_context context(w->hwnd);
        if (context.value) ImmNotifyIME(context.value, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
    }
    if (active && (w = _sapp_tc_lookup(handle))) _sapp_tc_win32_ime_emit(w, {});
}

static LONG _sapp_tc_ime_pixel(double value) {
    // Bound (Win32 coordinates): rounded positions and rectangle endpoints must fit LONG.
    return static_cast<LONG>(std::clamp(std::round(value),
        static_cast<double>(std::numeric_limits<LONG>::lowest()),
        static_cast<double>((std::numeric_limits<LONG>::max)())));
}

static void _sapp_tc_win32_ime_position(_sapp_tc_window_t* w) {
    // IMM's default context can be shared: retain background caret settings,
    // but apply them only when this HWND owns keyboard focus.
    if (!w->ime_has_caret || w->ime_disabled || GetFocus() != w->hwnd) return;
    _sapp_tc_win32_update_scale(w);
    const double scale = w->ime_pixel_perfect ? w->window_scale / w->dpi_scale : w->window_scale;
    const LONG x = _sapp_tc_ime_pixel(w->ime_x * scale);
    const LONG y = _sapp_tc_ime_pixel(w->ime_y * scale);
    const LONG right = _sapp_tc_ime_pixel((double(w->ime_x) + w->ime_width) * scale);
    const LONG bottom = _sapp_tc_ime_pixel((double(w->ime_y) + w->ime_height) * scale);
    _sapp_tc_imm_context context(w->hwnd);
    if (!context.value) return;
    COMPOSITIONFORM composition{};
    composition.dwStyle = CFS_FORCE_POSITION;
    composition.ptCurrentPos = {x, y};
    ImmSetCompositionWindow(context.value, &composition);
    CANDIDATEFORM candidate{};
    candidate.dwStyle = CFS_EXCLUDE;
    candidate.ptCurrentPos = {x, bottom};
    candidate.rcArea = {x, y, right, bottom};
    ImmSetCandidateWindow(context.value, &candidate);
}

static LPARAM _sapp_tc_win32_ime_flags(const _sapp_tc_window_t* w, LPARAM flags) {
    return w->ime_inline ? flags & ~static_cast<LPARAM>(ISC_SHOWUICOMPOSITIONWINDOW) : flags;
}

static void _sapp_tc_win32_ime_configure(_sapp_tc_window_t* w, bool enabled, bool inline_preedit,
    bool has_caret, float x, float y, float width, float height, bool pixel_perfect) {
    const sapp_tc_window handle{w->win_id};
    const bool presentation_changed = w->ime_inline != inline_preedit;
    w->ime_inline = inline_preedit;
    w->ime_has_caret = has_caret;
    w->ime_x = x; w->ime_y = y; w->ime_width = width; w->ime_height = height;
    w->ime_pixel_perfect = pixel_perfect;
    if (enabled == w->ime_disabled) {
        w->ime_disabled = !enabled;
        if (!enabled) {
            { _sapp_tc_imm_context context(w->hwnd); w->ime_saved_context = context.value; }
            const bool active = w->ime_active;
            w->ime_active = false; w->surrogate = 0;
            // Cancel while still associated, before detachment can let the
            // native control finish the composition. Nested END is inert.
            // The default HIMC may be shared by HWNDs on this thread. An
            // unfocused, inactive window must not cancel another one's text.
            if (w->ime_saved_context && (active || GetFocus() == w->hwnd))
                ImmNotifyIME(w->ime_saved_context, NI_COMPOSITIONSTR, CPS_CANCEL, 0);
            if (!(w = _sapp_tc_lookup(handle))) return;
            if (w->ime_disabled) ImmAssociateContextEx(w->hwnd, nullptr, 0);
            if (!(w = _sapp_tc_lookup(handle))) return;
            if (active) _sapp_tc_win32_ime_emit(w, {});
        } else {
            // Restore precisely the borrowed context, including a null one.
            ImmAssociateContextEx(w->hwnd, w->ime_saved_context, 0);
        }
        if (!(w = _sapp_tc_lookup(handle))) return;
    }
    if (presentation_changed && w->ime_context_active) {
        // Refresh only native UI options; presentation changes retain marked text.
        DefWindowProcW(w->hwnd, WM_IME_SETCONTEXT, TRUE, _sapp_tc_win32_ime_flags(w, w->ime_context_flags));
        if (!(w = _sapp_tc_lookup(handle))) return;
    }
    _sapp_tc_win32_ime_position(w);
}

static void _sapp_tc_win32_ime_message(_sapp_tc_window_t* w, UINT msg, WPARAM active, LPARAM& flags) {
    if (msg == WM_IME_SETCONTEXT) {
        w->ime_context_active = active != 0;
        w->ime_context_flags = flags;
        flags = _sapp_tc_win32_ime_flags(w, flags);
        if (active) _sapp_tc_win32_ime_position(w);
        return;
    }
    if (msg == WM_IME_ENDCOMPOSITION) { _sapp_tc_win32_ime_clear(w); return; }
    if (w->ime_disabled) return;
    if (GetFocus() == w->hwnd) {
        _sapp_tc_win32_ime_position(w);
        if (msg == WM_IME_STARTCOMPOSITION) { w->ime_active = true; return; }
    }
    const sapp_tc_window handle{w->win_id};
    if (flags & GCS_RESULTSTR) {
        // A focus-loss result still belongs to this HWND even if GetFocus()
        // already names the next window. System retains the default path;
        // Inline consumes COMPOSITION and must deliver the result itself.
        std::vector<uint16_t> result;
        if (w->ime_inline) {
            _sapp_tc_imm_context context(w->hwnd);
            if (context.value && !_sapp_tc_imm_read(context.value, GCS_RESULTSTR, result)) result.clear();
        }
        _sapp_tc_win32_ime_clear(w);
        for (uint16_t unit : result) {
            if (!(w = _sapp_tc_lookup(handle)) || w->ime_disabled) return;
            _sapp_tc_win32_char_event(w, unit, false);
        }
        if (!(w = _sapp_tc_lookup(handle)) || w->ime_disabled) return;
    }
    if (GetFocus() != w->hwnd) return;
    if (!(flags & (GCS_COMPSTR | GCS_CURSORPOS | GCS_COMPATTR | GCS_COMPCLAUSE))) return;
    _sapp_tc_ime_snapshot snapshot;
    {
        _sapp_tc_imm_context context(w->hwnd);
        if (!context.value) return;
        std::vector<uint16_t> text;
        std::vector<uint8_t> attributes;
        std::vector<uint32_t> clauses;
        if (!_sapp_tc_imm_read(context.value, GCS_COMPSTR, text)) return;
        if (!_sapp_tc_imm_read(context.value, GCS_COMPATTR, attributes, text.size())) attributes.clear();
        if (!_sapp_tc_imm_read(context.value, GCS_COMPCLAUSE, clauses, text.size())) clauses.clear();
        const LONG cursor = ImmGetCompositionStringW(context.value, GCS_CURSORPOS, nullptr, 0);
        snapshot = _sapp_tc_ime_decode(text, cursor, attributes, clauses);
    }
    w->ime_active = !snapshot.text.empty();
    _sapp_tc_win32_ime_emit(w, snapshot); // no access to w after client callbacks
}
