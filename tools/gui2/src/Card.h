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
inline void sectionHeader(const char* id) {
    const auto& t = theme();
    std::string value = text(id);
    const bool ascii = std::all_of(value.begin(), value.end(), [](unsigned char c) { return c < 128; });
    if (!ascii) { ImGui::TextUnformatted(value.c_str()); return; }
    for (char& c : value) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * t.shape.headerScale);
    const auto p = ImGui::GetCursorScreenPos(), size = ImGui::CalcTextSize(value.c_str());
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x+size.x+16, p.y+size.y+6),
        ImGui::GetColorU32(t.palette.labelBg), (size.y+6)*.5f);
    ImGui::SetCursorScreenPos(ImVec2(p.x+8, p.y+3));
    ImGui::TextColored(t.palette.accentText, "%s", value.c_str());
    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + size.y + 6));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Dummy(ImVec2(0, 8));
    ImGui::PopStyleVar();
    ImGui::PopFont();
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
