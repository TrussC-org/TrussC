#pragma once
#include <TrussC.h>
#include <cstdio>
#include "native_trace.h"

namespace imeManual {
using namespace tc;
inline bool pixelPerfect = false, highDpi = true;
inline bool traceNative = false;
inline WindowSettings settings(const char* title) {
    return WindowSettings{}.setTitle(title).setSize(900, 420)
        .setPixelPerfect(pixelPerfect).setHighDpi(highDpi);
}
inline std::string utf8(std::u32string_view text) {
    std::string out;
    for (uint32_t c : text) {
        if (c < 0x80) out += char(c);
        else {
            if (c >= 0x10000) out += char(0xF0 | (c >> 18));
            else if (c >= 0x800) out += char(0xE0 | (c >> 12));
            else out += char(0xC0 | (c >> 6));
            if (c >= 0x10000) out += char(0x80 | ((c >> 12) & 63));
            if (c >= 0x800) out += char(0x80 | ((c >> 6) & 63));
            out += char(0x80 | (c & 63));
        }
    }
    return out;
}
inline const char* style(ImeCompositionEventArgs::Style s) {
    using S = ImeCompositionEventArgs::Style;
    switch (s) {
        case S::Input: return "Input";
        case S::Converted: return "Converted";
        case S::Target: return "Target";
        case S::Error: return "Error";
        default: return "Unspecified";
    }
}
struct ManualApp : App {
    bool primary, enabled = true, inlineMode = false, closeOnComposition = false, pinned = false;
    int position = 0;
    std::u32string committed;
    ImeCompositionEventArgs composition;
    Rect caret;
    Vec2 anchor;
    std::weak_ptr<App> peer;
    std::shared_ptr<Window> companion;
    EventListener compositionListener;
    EventListener rawFocusListener;
    NativeTrace nativeTrace;
    explicit ManualApp(bool first = true, std::weak_ptr<App> other = {}) : primary(first), peer(other) {}
    void setup() override {
        getWindow()->setQuitOnClose(false);
        if (traceNative) nativeTrace.install(*getWindow(), primary ? "IME A" : "IME B");
        if (traceNative) rawFocusListener = events().rawEvent.listen([this](const sapp_event& e) {
            if (e.type != SAPP_EVENTTYPE_FOCUSED && e.type != SAPP_EVENTTYPE_UNFOCUSED) return;
            std::printf("%s raw-focus=%d core_focus_before=%d\n", getWindow()->getTitle().c_str(),
                e.type == SAPP_EVENTTYPE_FOCUSED, getWindow()->isFocused());
            std::fflush(stdout);
        });
        compositionListener = events().imeComposition.listen([this](ImeCompositionEventArgs& e) {
            composition = e;
            std::string line = getWindow()->getTitle() + " snapshot text=" + Json(utf8(e.text)).dump() +
                " caret=" + std::to_string(e.caret) + " selection=[" + std::to_string(e.selection.start) +
                "," + std::to_string(e.selection.end) + ") segments=";
            for (const auto& s : e.segments) line += "[" + std::to_string(s.start) + "," +
                std::to_string(s.end) + "):" + style(s.style) + " ";
            std::printf("%s\n", line.c_str()); std::fflush(stdout);
            if (closeOnComposition && !e.text.empty()) getWindow()->close();
        });
        if (primary) {
            companion = createWindow(settings("IME B"));
            if (companion) { companion->setApp<ManualApp>(false, getWindow()->getApp()); }
        }
        placeCaret();
    }
    void placeCaret() {
        // Top-left, bottom-right, bottom-left; recompute after resizing/DPI changes.
        float x = position == 1 ? std::max(8.0f, getWindowWidth() - 48.0f) : 8.0f;
        float y = position == 0 ? 140.0f : std::max(140.0f, getWindowHeight() - 32.0f);
        if (pinned) { x = anchor.x; y = anchor.y; }
        else if (position != 1) x += getBitmapStringWidth(utf8(committed));
        if (inlineMode) x += getBitmapStringWidth(utf8(composition.text.substr(0, composition.caret)));
        caret = Rect(x, y, 1, 18);
        getWindow()->setImeCaretRect(caret);
    }
    void mousePressed(Vec2 pos, int) override { anchor = pos; pinned = true; }
    void update() override {
        if (traceNative) nativeTrace.probe(*getWindow(), "before-caret");
        placeCaret();
        if (traceNative) nativeTrace.probe(*getWindow(), "after-caret");
    }
    void keyPressed(int key) override {
        if (key == SAPP_KEYCODE_F1) {
            inlineMode = !inlineMode;
            getWindow()->setImePresentation(inlineMode ? ImePresentation::Inline : ImePresentation::System);
        }
        if (key == SAPP_KEYCODE_F2) { enabled = !enabled; getWindow()->setImeEnabled(enabled); }
        if (key == SAPP_KEYCODE_F3) { position = (position + 1) % 3; pinned = false; }
        if (key == SAPP_KEYCODE_F4) {
            auto owner = peer.lock();
            auto* other = primary ? companion.get() : (owner ? owner->getWindow() : nullptr);
            if (other && other->isOpen()) {
                auto app = std::dynamic_pointer_cast<ManualApp>(other->getApp());
                if (app) { app->enabled = !app->enabled; other->setImeEnabled(app->enabled); }
            }
        }
        if (key == SAPP_KEYCODE_F5) closeOnComposition = !closeOnComposition;
        if (key == SAPP_KEYCODE_BACKSPACE && !committed.empty()) committed.pop_back();
    }
    void charInput(const CharEventArgs& e) override {
        std::printf("%s char U+%04X text=%s\n", getWindow()->getTitle().c_str(),
            unsigned(e.codepoint), Json(utf8(std::u32string(1, char32_t(e.codepoint)))).dump().c_str());
        std::fflush(stdout);
        if (e.codepoint >= 32 && e.codepoint != 127) committed += char32_t(e.codepoint);
    }
    void windowFocusChanged(bool focused) override {
        std::printf("%s focus=%d\n", getWindow()->getTitle().c_str(), focused);
        std::fflush(stdout);
    }
    void draw() override {
        clear(0.08f, 0.09f, 0.12f); setColor(1, 1, 1);
        char state[256];
        std::snprintf(state, sizeof(state), "%s %s enabled=%d caret=(%.0f,%.0f,%.0f,%.0f) close-on-snapshot=%d",
            getWindow()->getTitle().c_str(), inlineMode ? "Inline" : "System", enabled,
            caret.x, caret.y, caret.width, caret.height, closeOnComposition);
        drawBitmapString(state, 8, 8);
        drawBitmapString("F1 System/Inline | F2 IME on/off | F3 caret | Backspace delete", 8, 32);
        drawBitmapString("F4 toggle OTHER window IME | F5 arm close on next nonempty snapshot", 8, 56);
        drawBitmapString("Click to place caret. Focus loss commits; Escape, F2 off and close cancel.", 8, 80);
        float markedX = caret.x - (inlineMode ? getBitmapStringWidth(utf8(composition.text.substr(0, composition.caret))) : 0);
        drawBitmapString(utf8(committed), markedX - getBitmapStringWidth(utf8(committed)), caret.y);
        if (inlineMode) {
            auto width = [&](size_t n) { return getBitmapStringWidth(utf8(composition.text.substr(0, n))); };
            setColor(0.3f, 0.4f, 0.6f);
            drawRect(markedX + width(composition.selection.start), caret.y,
                width(composition.selection.end) - width(composition.selection.start), 18);
            setColor(1, 1, 1); drawBitmapString(utf8(composition.text), markedX, caret.y);
            for (const auto& s : composition.segments) {
                using S = ImeCompositionEventArgs::Style;
                setColor(s.style == S::Error ? Color(1, 0.3f, 0.3f) :
                    s.style == S::Converted ? Color(0.3f, 0.9f, 1) :
                    s.style == S::Unspecified ? Color(0.6f, 0.6f, 0.6f) : Color(1, 0.8f, 0.3f));
                drawRect(markedX + width(s.start), caret.y + 18, width(s.end) - width(s.start),
                    s.style == S::Target ? 3 : 1);
            }
            setColor(1, 1, 1); drawRect(markedX + width(composition.caret), caret.y, 1, 18);
        } else drawRect(caret.x, caret.y, 1, 18);
    }
};
} // namespace imeManual
