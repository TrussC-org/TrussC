#pragma once
#include <cmath>
#include "Theme.h"
#include <algorithm>
#include "Strings.h"

namespace gui2 {
// Decorate around the existing dialog bounds: the inner line keeps the old
// content inset and the added outer line never changes text wrapping or buttons.
// Filled, disjoint strips avoid AA fringes and overlapping corner joints. Snap in
// framebuffer coordinates, not style units: AA/text zoom must not thicken rules.
inline void dialogFrame() {
    auto* window = ImGui::GetCurrentWindow();
    auto* draw = window->DrawList;
    const auto scale = ImGui::GetIO().DisplayFramebufferScale;
    const float sx = (std::max)(1.f, scale.x), sy = (std::max)(1.f, scale.y);
    const float px = 1.f / sx, py = 1.f / sy;
    const float inset = dialogFrameGap + 1;
    const ImVec2 innerMin(std::round(window->Pos.x * sx) / sx, std::round(window->Pos.y * sy) / sy);
    const ImVec2 innerMax(std::round((window->Pos.x + window->Size.x) * sx) / sx,
                         std::round((window->Pos.y + window->Size.y) * sy) / sy);
    const ImVec2 outerMin(innerMin.x - inset * px, innerMin.y - inset * py);
    const ImVec2 outerMax(innerMax.x + inset * px, innerMax.y + inset * py);
    const auto border = ImGui::GetColorU32(theme().palette.cardBorder);
    const auto background = ImGui::GetColorU32(ImGuiCol_PopupBg);
    // Legacy rect fill bypasses ImGui 1.93's logical-unit AA fringe at fractional DPI.
    const auto ring = [&](ImVec2 a, ImVec2 b, float dx, float dy, ImU32 color) {
        draw->AddRectFilled(a, ImVec2(b.x, a.y + dy), color, 0.f, ImDrawFlags_StrokeLegacy);
        draw->AddRectFilled(ImVec2(a.x, b.y - dy), b, color, 0.f, ImDrawFlags_StrokeLegacy);
        draw->AddRectFilled(ImVec2(a.x, a.y + dy), ImVec2(a.x + dx, b.y - dy), color, 0.f, ImDrawFlags_StrokeLegacy);
        draw->AddRectFilled(ImVec2(b.x - dx, a.y + dy), ImVec2(b.x, b.y - dy), color, 0.f, ImDrawFlags_StrokeLegacy);
    };
    // BeginPopup clips to its content. Decorations may use the viewport, including
    // the added rim outside the content window's bounds.
    const auto* viewport = ImGui::GetWindowViewport();
    draw->PushClipRect(viewport->Pos, ImVec2(viewport->Pos.x + viewport->Size.x, viewport->Pos.y + viewport->Size.y), false);
    ring(outerMin, outerMax, inset * px, inset * py, background);
    ring(outerMin, outerMax, px, py, border);
    ring(innerMin, innerMax, px, py, border);
    if (!(window->Flags & ImGuiWindowFlags_NoTitleBar)) {
        const float y = std::round((window->Pos.y + window->TitleBarHeight - 1) * sy) / sy;
        const float left = std::round((innerMin.x + window->WindowPadding.x) * sx) / sx;
        const float right = std::round((innerMax.x - window->WindowPadding.x) * sx) / sx;
        draw->AddRectFilled(ImVec2(left, y), ImVec2(right, y + py), border, 0.f, ImDrawFlags_StrokeLegacy);
    }
    draw->PopClipRect();
}
inline float captionOffset();
// The body owns one surface and outline; section children only draw their top rules.
inline bool bodyFrameMode = false;
inline ImVec2 bodyFrameMin, bodyFrameMax;
inline void beginBodyFrame() {
    bodyFrameMode = true;
    const ImVec2 p = ImGui::GetCursorScreenPos(), avail = ImGui::GetContentRegionAvail();
    bodyFrameMin = ImVec2(p.x, p.y + captionOffset());
    bodyFrameMax = ImVec2(p.x + avail.x, p.y + avail.y);
    auto* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(bodyFrameMin, bodyFrameMax, ImGui::GetColorU32(theme().palette.card));
    draw->AddRect(ImVec2(bodyFrameMin.x + .5f, bodyFrameMin.y + .5f),
                  ImVec2(bodyFrameMax.x - .5f, bodyFrameMax.y - .5f), ImGui::GetColorU32(theme().palette.cardBorder));
}
inline void endBodyFrame() { bodyFrameMode = false; }
// Rules are 1 px filled rectangles that stop inside the outline, so joints neither overshoot nor double up.
inline void bodyRule(ImDrawList* draw, float x0, float x1, float y) {
    x0 = (std::max)(x0, bodyFrameMin.x + 1); x1 = (std::min)(x1, bodyFrameMax.x - 1);
    y = std::floor(y);
    if (x1 > x0) draw->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + 1), ImGui::GetColorU32(theme().palette.cardBorder));
}
inline void bodyColumnRule(float x) {
    x = std::floor(x);
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(x, bodyFrameMin.y + 1), ImVec2(x + 1, bodyFrameMax.y - 1), ImGui::GetColorU32(theme().palette.cardBorder));
}
inline bool beginCard(const char* id, float height = 0, ImGuiChildFlags extra = 0, const ImVec4* bg = nullptr, const ImVec4* borderColor = nullptr) {
    const auto& t = theme();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bodyFrameMode ? ImVec4(0, 0, 0, 0) : bg ? *bg : t.palette.card);
    ImGui::PushStyleColor(ImGuiCol_Border, borderColor ? *borderColor : t.palette.cardBorder);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, t.shape.childRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, t.shape.childBorder);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, t.shape.cardPadding);
    auto flags = ImGuiChildFlags_AlwaysUseWindowPadding | extra;
    if (!bodyFrameMode) flags |= ImGuiChildFlags_Borders;
    if (height == 0) flags |= ImGuiChildFlags_AutoResizeY;
    ImGui::BeginChild(id, ImVec2(0, height), flags);
    if (bodyFrameMode && !borderColor) {
        const auto rect = ImGui::GetCurrentWindow()->Rect();
        if (rect.Min.y > bodyFrameMin.y + 1)
            bodyRule(ImGui::GetWindowDrawList(), rect.Min.x, rect.Max.x, rect.Min.y);
    }
    return true;
}
// trailingGap leaves exactly shape.sectionGap below the card (the window margin).
inline void endCard(bool trailingGap = true) {
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    if (bodyFrameMode) {
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ImGui::GetStyle().ItemSpacing.y);
    } else if (trailingGap) {
        // EndChild already advanced the cursor by ItemSpacing.y and the Dummy adds
        // it again: step back once so the gap is exactly sectionGap. (Style vars
        // can't bridge EndChild: a push inside the child popped in the parent
        // trips ImGui's per-window stack check.)
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - spacing);
        ImGui::Dummy(ImVec2(0, (std::max)(0.0f, theme().shape.sectionGap - spacing)));
    }
}
inline float fillHeight(float minimum = 0) {
    return (std::max)(minimum, ImGui::GetContentRegionAvail().y);
}
inline float tabHeaderHeight() {
    pushMono(theme().shape.headerScale, true);
    const float line = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    return line + 8;
}
inline float captionOffset() { return std::floor(tabHeaderHeight() * .5f); }
inline float captionTextY(float frameLine, float lineHeight, bool ascii) {
    if (ascii) {
        if (const auto* glyph = ImGui::GetFontBaked()->FindGlyph('H'); glyph && glyph->Y1 > glyph->Y0)
            return std::round(frameLine - (glyph->Y0 + glyph->Y1) * .5f);
    }
    return std::round(frameLine - lineHeight * .5f);
}
// Distance from the tabbed child's top to its first visible glyph.
inline float monitorCaptionInkInset() {
    const float frame = captionOffset() + theme().shape.childBorder * .5f;
    pushMono(theme().shape.headerScale, true);
    const float scale = ImGui::GetFontSize() / ImGui::GetFontBaked()->Size;
    float inset = frame;
    for (auto id : {"monitor.console", "profiler.title", "structure.title"}) {
        const std::string label = text(id);
        const bool ascii = std::all_of(label.begin(), label.end(), [](unsigned char c) { return c < 128; });
        const float y = captionTextY(frame, ImGui::GetTextLineHeight(), ascii);
        for (auto c = label.c_str(); *c;) {
            unsigned int ch;
            c += ImTextCharFromUtf8(&ch, c, nullptr);
            if (ascii && ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
            if (const auto* glyph = ImGui::GetFontBaked()->FindGlyph(ch); glyph && glyph->Visible)
                inset = (std::min)(inset, y + glyph->Y0 * scale);
        }
    }
    ImGui::PopFont();
    return inset;
}
// A stacked caption occupies part of the gap left by the preceding card.
inline void prepareStackedCaption() {
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() - captionOffset());
}
// Inset the visible top edge so the whole caption, including its hit area,
// stays inside this child.
// Screen Y of the frame line the last caption card drew; the caption centres on it.
inline float captionFrameLineY = -1;
inline void beginCaptionCard(const char* id, float height = 0) {
    const ImVec4 clear(0, 0, 0, 0);
    beginCard(id, height, 0, &clear, &clear);
    // Child decorations were submitted by BeginChild. Restore the normal border
    // for controls inside, keeping the color stack paired with endCard().
    ImGui::PopStyleColor();
    ImGui::PushStyleColor(ImGuiCol_Border, theme().palette.cardBorder);
    auto* window = ImGui::GetCurrentWindow();
    const auto rect = window->Rect();
    const ImVec2 top(rect.Min.x, rect.Min.y + captionOffset());
    captionFrameLineY = top.y + theme().shape.childBorder * .5f;
    auto* draw = window->DrawList;
    draw->PushClipRect(window->OuterRectClipped.Min, window->OuterRectClipped.Max, false);
    if (bodyFrameMode) {
        if (top.y > bodyFrameMin.y + 1)
            bodyRule(draw, top.x, rect.Max.x, top.y);
    } else {
        draw->AddRectFilled(top, rect.Max, ImGui::GetColorU32(theme().palette.card), theme().shape.childRounding);
        draw->AddRect(top, rect.Max, ImGui::GetColorU32(theme().palette.cardBorder), theme().shape.childRounding);
    }
    draw->PopClipRect();
}
inline float headerRowHeight() {
    pushMono(theme().shape.headerScale, true);
    const float height = ImGui::GetTextLineHeight() + 6;
    ImGui::PopFont();
    return height;
}
// Blueprint actions occupy the first content row below the caption.
inline float contentTopY() { return theme().shape.childBorder * .5f + tabHeaderHeight() + draftSpacing::contentGap; }
inline float headerRowY() { return contentTopY(); }
inline float afterHeaderActionsY() {
    return headerRowY() + headerRowHeight() + draftSpacing::contentGap;
}
// The item it submits is as wide as the tab, so SameLine() lands right of it.
inline int tabbedSectionHeader(const char* const* labels, int count, int active = 0) {
    const auto& t = theme();
    auto* window = ImGui::GetCurrentWindow();
    auto* draw = ImGui::GetWindowDrawList();
    const float height = tabHeaderHeight();
    const float border = t.shape.childBorder;
    const float lineY = window->Pos.y + border * .5f;
    const float leftLine = window->Pos.x + border * .5f;
    const float bottom = lineY + height;
    float x = leftLine;
    int clicked = -1;
    pushMono(t.shape.headerScale, true);
    ImGui::PushClipRect(window->OuterRectClipped.Min, window->OuterRectClipped.Max, false);
    for (int i = 0; i < count; ++i) {
        std::string value = text(labels[i]);
        const bool ascii = std::all_of(value.begin(), value.end(), [](unsigned char c) { return c < 128; });
        if (ascii) for (char& c : value) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        const ImVec2 size = ImGui::CalcTextSize(value.c_str());
        const float padding = t.shape.cardPadding.x - border * .5f;
        const float tracking = ascii ? ImGui::GetFontSize() * .06f : 0.f;
        const float labelWidth = size.x + tracking * (value.empty() ? 0 : value.size() - 1);
        const float x1 = x + labelWidth + padding * 2 + 3;
        ImGui::SetCursorScreenPos(ImVec2(x + (i == 0 ? padding : 0), lineY));
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##section-tab", ImVec2(x1 - x - (i == 0 ? padding : 0), height)) && count > 1) clicked = i;
        const bool hovered = ImGui::IsItemHovered() && count > 1 && i != active;
        ImGui::PopID();
        const float labelX = x + padding;
        draw->AddRectFilled({labelX - 4, lineY + std::floor(height * .5f) - 1}, {labelX + labelWidth + 4, bottom},
            ImGui::GetColorU32(t.palette.card));
        const auto ink = ImGui::GetColorU32(active == i || hovered ? t.palette.text : t.palette.textDim);
        // Centre the capitals on the frame line, not the line box (whose descender room sits them low).
        const float frameLine = captionFrameLineY >= 0 ? captionFrameLineY : window->Pos.y + captionOffset() + border * .5f;
        ImVec2 pos(labelX, captionTextY(frameLine, size.y, ascii));
        if (tracking > 0) {
            for (const char* c = value.c_str(); *c; ++c) {
                draw->AddText(pos, ink, c, c + 1);
                pos.x += ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0, c, c + 1).x + tracking;
            }
        } else draw->AddText(pos, ink, value.c_str());
        if (active == i && count > 1)
            draw->AddRectFilled({labelX, pos.y + size.y}, {labelX + labelWidth, pos.y + size.y + 2}, ImGui::GetColorU32(t.palette.accentText));
        x = x1;
    }
    ImGui::PopClipRect();
    captionFrameLineY = -1; // Consumed: a later header must not reuse another card's line.
    ImGui::PopFont();
    ImGui::SetCursorScreenPos(ImVec2(window->Pos.x + t.shape.cardPadding.x, window->Pos.y + lineY - window->Pos.y));
    const auto cursor = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Dummy(ImVec2((std::max)(1.0f, x - cursor.x), (std::max)(0.0f, window->Pos.y + contentTopY() - cursor.y)));
    ImGui::PopStyleVar();
    return clicked;
}
inline int tabbedSectionHeader(const char* first, const char* second = nullptr, int active = 0) {
    const char* labels[] = {first, second};
    return tabbedSectionHeader(labels, second ? 2 : 1, active);
}
inline void sectionHeader(const char* id) { tabbedSectionHeader(id); }
inline void warningBadge(const char* value, bool failure = false) {
    const auto& t = theme();
    const auto p = ImGui::GetCursorScreenPos(), size = ImGui::CalcTextSize(value);
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x+size.x+16, p.y+size.y+6),
        ImGui::GetColorU32(failure ? t.palette.failureSoft : t.palette.warningSoft), t.shape.frameRounding);
    ImGui::SetCursorScreenPos(ImVec2(p.x+8, p.y+3));
    ImGui::TextColored(failure ? t.palette.failure : t.palette.warningText, "%s", value);
    ImGui::Dummy(ImVec2(0, 3));
}
}
