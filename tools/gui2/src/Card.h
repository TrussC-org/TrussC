#pragma once
#include <cmath>
#include "Theme.h"
#include <algorithm>
#include "Strings.h"

namespace gui2 {
inline bool beginCard(const char* id, float height = 0, ImGuiChildFlags extra = 0, const ImVec4* bg = nullptr, float border = -1, const ImVec4* borderColor = nullptr) {
    const auto& t = theme();
    if (t.shape.cardShadow) {
        // Child decorations may share the parent draw list; keep shadows behind them.
        ImGui::GetWindowDrawList()->ChannelsSplit(2);
        ImGui::GetWindowDrawList()->ChannelsSetCurrent(1);
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bg ? *bg : t.palette.card);
    ImGui::PushStyleColor(ImGuiCol_Border, borderColor ? *borderColor : t.palette.cardBorder);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, t.shape.childRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, border < 0 ? t.shape.childBorder : border);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, t.shape.cardPadding);
    auto flags = ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding | extra;
    if (height == 0) flags |= ImGuiChildFlags_AutoResizeY;
    ImGui::BeginChild(id, ImVec2(0, height), flags);
    return true;
}
// trailingGap leaves exactly shape.sectionGap below the card (the window margin).
// shadow = false leaves out the lip (the faint Home drop zone).
inline void endCard(bool trailingGap = true, bool shadow = true) {
    ImGui::EndChild();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    if (theme().shape.cardShadow) {
        ImGui::GetWindowDrawList()->ChannelsSetCurrent(0);
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        if (shadow) ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(a.x+theme().shape.shadowOffset.x, a.y+theme().shape.shadowOffset.y),
            ImVec2(b.x+theme().shape.shadowOffset.x, b.y+theme().shape.shadowOffset.y),
            ImGui::GetColorU32(theme().palette.shadow), theme().shape.childRounding);
        ImGui::GetWindowDrawList()->ChannelsMerge();
    }
    if (trailingGap) {
        // EndChild already advanced the cursor by ItemSpacing.y and the Dummy adds
        // it again: step back once so the gap is exactly sectionGap. (Style vars
        // can't bridge EndChild: a push inside the child popped in the parent
        // trips ImGui's per-window stack check.)
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() - spacing);
        ImGui::Dummy(ImVec2(0, (std::max)(0.0f, theme().shape.sectionGap - spacing)));
    }
}
// Height for a card that fills the rest of its column: leaves room for the lip,
// which would otherwise be clipped at the column's bottom edge.
inline float fillHeight(float minimum = 0) {
    const auto& t = theme();
    const float lip = t.shape.cardShadow ? t.shape.shadowOffset.y : 0;
    return (std::max)(minimum, ImGui::GetContentRegionAvail().y - lip);
}
// The section title is a tab cut into the card's top-left corner: a line from the
// left border across, turning up into the top border with the card's own radius.
// Height of the tab from the border's stroke: the title line plus a tight margin,
// and at least radius + 8 so the arc leaves a straight run under the top border.
inline float tabHeaderHeight() {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.headerScale);
    const float line = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    return (std::max)(line + 8, theme().shape.childRounding + 8);
}
inline float headerRowHeight() {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.headerScale);
    const float height = ImGui::GetTextLineHeight() + 6;
    ImGui::PopFont();
    return height;
}
// Every card's content starts 8 px below the tab. Header-row actions (+ Add, Copy,
// Follow, HEALTH's Log and chevron) end 2 px above that, a little below the title.
inline float contentTopY() { return theme().shape.childBorder * .5f + tabHeaderHeight() + 8; }
inline float headerRowY() { return contentTopY() - 2 - headerRowHeight(); }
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
    const float r = t.shape.childRounding;
    float x = leftLine;
    int clicked = -1;
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * t.shape.headerScale);
    draw->PushClipRect(window->Rect().Min, window->Rect().Max, false);
    for (int i = 0; i < count; ++i) {
        std::string value = text(labels[i]);
        const bool ascii = std::all_of(value.begin(), value.end(), [](unsigned char c) { return c < 128; });
        if (ascii) for (char& c : value) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        const ImVec2 size = ImGui::CalcTextSize(value.c_str());
        const float padding = t.shape.cardPadding.x - border * .5f;
        const float x1 = x + size.x + padding * 2 + 3;
        ImGui::SetCursorScreenPos(ImVec2(x + (i == 0 ? padding : 0), lineY));
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##section-tab", ImVec2(x1 - x - (i == 0 ? padding : 0), height)) && count > 1) clicked = i;
        const bool hovered = ImGui::IsItemHovered() && count > 1 && i != active;
        ImGui::PopID();
        if (i == active) {
            // The first tab shares the card's left edge; later tabs hang from the top line as a U.
            if (i == 0) draw->PathLineTo(ImVec2(x, bottom));
            else {
                draw->PathLineTo(ImVec2(x, lineY));
                draw->PathArcTo(ImVec2(x + r, bottom - r), r, IM_PI, IM_PI * .5f, 16);
            }
            draw->PathArcTo(ImVec2(x1 - r, bottom - r), r, IM_PI * .5f, 0, 16);
            draw->PathLineTo(ImVec2(x1, lineY));
            draw->PathStroke(ImGui::GetColorU32(t.palette.cardBorder), 0, border);
        } else if (hovered) {
            // Fill the shape the tab would be outlined with when selected, up to the inner edge of
            // the lines (a stroke reaches half its width inside), so no gap shows against them.
            const float inset = border * .5f;
            const float inner = (std::max)(0.0f, r - inset);
            // Clockwise: left side, top edge, bottom-right corner, then back along the bottom.
            if (i == 0) {
                draw->PathLineTo(ImVec2(x + inset, bottom - inset));
                draw->PathArcTo(ImVec2(x + r, lineY + r), inner, IM_PI, IM_PI * 1.5f, 16);
            } else draw->PathLineTo(ImVec2(x + inset, lineY + inset));
            draw->PathLineTo(ImVec2(x1 - inset, lineY + inset));
            draw->PathArcTo(ImVec2(x1 - r, bottom - r), inner, 0, IM_PI * .5f, 16);
            if (i != 0) draw->PathArcTo(ImVec2(x + r, bottom - r), inner, IM_PI * .5f, IM_PI, 16);
            draw->PathFillConvex(ImGui::GetColorU32(t.palette.buttonHovered));
        }
        // Uppercase titles center on the capitals' height, not the line box (whose descender
        // room would sit them low); other scripts keep the line box.
        float textY = lineY + (height - size.y) * .5f + border * .25f;
        if (ascii) {
            if (const auto* glyph = ImGui::GetFontBaked()->FindGlyph('H'); glyph && glyph->Y1 > glyph->Y0)
                textY = (lineY + bottom) * .5f - (glyph->Y0 + glyph->Y1) * .5f;
        }
        draw->AddText(ImVec2(x + padding, std::round(textY)), ImGui::GetColorU32(i == active || hovered ? t.palette.text : t.palette.textDim), value.c_str());
        x = x1;
    }
    draw->PopClipRect();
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
