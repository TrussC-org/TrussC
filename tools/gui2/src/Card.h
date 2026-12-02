#pragma once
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
// Header-row actions (+ Add, Copy, Follow, HEALTH's Log and chevron): top margin =
// right margin (the card padding), so they sit a little below the title.
inline float headerRowY() { return theme().shape.cardPadding.x; }
inline float headerRowHeight() {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.headerScale);
    const float height = ImGui::GetTextLineHeight() + 6;
    ImGui::PopFont();
    return height;
}
// withActions: the header row also holds actions, so content starts below them.
// The item it submits is as wide as the tab, so SameLine() lands right of it.
inline void sectionHeader(const char* id, bool withActions = true) {
    const auto& t = theme();
    std::string value = text(id);
    // Uppercase ASCII titles only; other scripts keep their own case.
    const bool ascii = std::all_of(value.begin(), value.end(), [](unsigned char c) { return c < 128; });
    if (ascii) for (char& c : value) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    const float height = tabHeaderHeight();
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * t.shape.headerScale);
    auto* window = ImGui::GetCurrentWindow();
    auto* draw = ImGui::GetWindowDrawList();
    const ImVec2 size = ImGui::CalcTextSize(value.c_str());
    const float border = t.shape.childBorder;
    const float lineY = window->Pos.y + border * .5f;
    const float leftLine = window->Pos.x + border * .5f;
    const float bottom = lineY + height;
    // The card's radius, on the same stroke centreline as the card outline.
    const float r = t.shape.childRounding;
    const float textX = window->Pos.x + t.shape.cardPadding.x;
    // Right room matches the left (border to text), plus ~3 for the arc cutting in
    // at the glyphs' lower half, so both sides read the same.
    const float x1 = textX + size.x + (textX - leftLine) + 3;
    // The stroke runs on the border's centreline, partly outside the inner clip rect.
    draw->PushClipRect(window->Rect().Min, window->Rect().Max, false);
    draw->PathLineTo(ImVec2(leftLine, bottom));
    draw->PathArcTo(ImVec2(x1 - r, bottom - r), r, IM_PI * .5f, 0, 16);
    draw->PathLineTo(ImVec2(x1, lineY));
    draw->PathStroke(ImGui::GetColorU32(t.palette.cardBorder), 0, border);
    draw->AddText(ImVec2(textX, lineY + (height - size.y) * .5f + border * .25f), ImGui::GetColorU32(t.palette.text), value.c_str());
    draw->PopClipRect();
    ImGui::PopFont();
    float contentTop = bottom + 8;
    if (withActions) contentTop = (std::max)(contentTop, window->Pos.y + headerRowY() + headerRowHeight() + 6);
    const auto cursor = ImGui::GetCursorScreenPos();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Dummy(ImVec2((std::max)(1.0f, x1 - cursor.x), (std::max)(0.0f, contentTop - cursor.y)));
    ImGui::PopStyleVar();
}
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
