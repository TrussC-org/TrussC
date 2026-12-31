#pragma once
#include "Card.h"
#include "Tooltip.h"
#include <algorithm>
#include "HomePath.h"
namespace gui2 {
// Centers a literal message; text wider than the pane wraps at the pane's edge.
inline void centeredText(const char* label) {
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const ImVec2 size = ImGui::CalcTextSize(label, nullptr, false, available.x);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, (available.x - size.x) * .5f));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (std::max)(0.0f, (available.y - size.y) * .5f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + size.x + 1);
    ImGui::TextUnformatted(label);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
}
inline void centeredState(const char* id) { centeredText(text(id)); }
inline bool segmented(const char* const* labels, int count, int& selected, float scale = gui2::buttonScale) {
    bool picked = false;
    pushMono(scale, true);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushID(labels[0]);
    for (int i = 0; i < count; ++i) {
        if (i) ImGui::SameLine();
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 size = ImGui::CalcTextSize(text(labels[i]));
        const float pad = ImGui::GetStyle().FramePadding.x;
        // The first option starts flush with the column, like the rows of text around it.
        const float lead = i ? pad : 0;
        const float height = size.y + ImGui::GetStyle().FramePadding.y * 2 + 3;
        ImGui::PushID(i);
        // The visible text before ### names the option for MCP widget lookups; the id stays "option".
        const std::string optionId = std::string(text(labels[i])) + "###option";
        if (ImGui::InvisibleButton(optionId.c_str(), ImVec2(size.x + lead + pad, height))) { selected = i; picked = true; }
        const bool disabled = (ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
        const bool hovered = !disabled && ImGui::IsItemHovered();
        auto* draw = ImGui::GetWindowDrawList();
        const float y = p.y + ImGui::GetStyle().FramePadding.y;
        if (i) draw->AddLine(ImVec2(p.x, y + size.y * .2f), ImVec2(p.x, y + size.y * .8f), ImGui::GetColorU32(theme().palette.divider));
        draw->AddText(ImVec2(p.x + lead, y), ImGui::GetColorU32(disabled ? theme().palette.textDim : (selected == i || hovered ? theme().palette.text : theme().palette.textDim)), text(labels[i]));
        if (selected == i && !disabled) draw->AddRectFilled(ImVec2(p.x + lead, y + size.y + 1), ImVec2(p.x + lead + size.x, y + size.y + 3), ImGui::GetColorU32(theme().palette.accentText));
        if (std::string(labels[i]) == "profiler.gpu" && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(text("profiler.gpu_tip"));
        ImGui::PopID();
    }
    ImGui::PopID();
    ImGui::PopStyleVar();
    ImGui::PopFont();
    return picked;
}
inline float segmentedWidth(const char* const* labels, int count, float scale = gui2::buttonScale) {
    pushMono(scale, true);
    float width = 0;
    for (int i = 0; i < count; ++i) {
        width += ImGui::CalcTextSize(text(labels[i])).x + ImGui::GetStyle().FramePadding.x * (i ? 2 : 1);
    }
    ImGui::PopFont();
    return width;
}
inline void endCompactContextMenu(bool opened) {
    if (opened) { dialogFrame(); ImGui::EndPopup(); }
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
}
// Compact right-click/popup menu look (caption font, shared dialog frame). Pairs with endCompactContextMenu(opened).
// onItem: also open on a right-click of the previous item (BeginPopupContextItem); false = BeginPopup for explicit OpenPopup only.
inline bool beginCompactContextMenu(const char* id = nullptr, bool onItem = true) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 7));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8, 5));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_Separator, theme().palette.divider);
    const bool opened = onItem ? ImGui::BeginPopupContextItem(id) : ImGui::BeginPopup(id);
    if (!opened) endCompactContextMenu(false);
    // Escape dismisses the menu like a native context menu.
    else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
    return opened;
}
}
