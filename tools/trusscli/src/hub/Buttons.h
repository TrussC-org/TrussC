#pragma once
#include "Card.h"
namespace gui2 {
inline bool actionButton(const char* id, float width = 0) {
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, actionRounding);
    const bool clicked = ImGui::Button(text(id), ImVec2(width, 0));
    ImGui::PopStyleVar();
    return clicked;
}
inline bool button(const char* id, float scale = gui2::buttonScale) {
    pushMono(scale, true);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, theme().palette.hairline);
    ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.text);
    const bool clicked = actionButton(id);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    return clicked;
}
inline bool smallPrimaryButton(const char* id, float scale = gui2::buttonScale) {
    const auto& t = theme();
    pushMono(scale, true);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, t.palette.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, t.palette.accentHovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, t.palette.accentActive);
    ImGui::PushStyleColor(ImGuiCol_Text, t.palette.textOnAccent);
    ImGui::PushStyleColor(ImGuiCol_Border, t.palette.buttonBorder);
    const bool clicked = actionButton(id);
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    return clicked;
}
// Hub-styled checkbox: square at text-line height, accent fill when on.
// showLabel false draws only the box (the label becomes its tooltip), for rows too narrow for it.
inline bool checkbox(const char* id, bool* value, float rowHeight, float scale = gui2::buttonScale, bool showLabel = true) {
    pushMono(scale, true);
    // Keep the square at text-line height in every theme.
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (std::max)(0.0f, (rowHeight - ImGui::GetTextLineHeight()) * .5f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ImGui::GetStyle().FramePadding.x, 0));
    const auto& palette = theme().palette;
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, corner(4));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, palette.hairline);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, *value ? palette.accent : palette.card);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, *value ? palette.accent : palette.card);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, *value ? palette.accent : palette.card);
    ImGui::PushStyleColor(ImGuiCol_CheckMark, theme().palette.textOnAccent);
    ImGui::PushStyleColor(ImGuiCol_CheckboxSelectedBg, palette.accent); // 1.93 fills checked boxes with this
    const bool changed = ImGui::Checkbox(showLabel ? text(id) : (std::string("##") + id).c_str(), value);
    if (!showLabel && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", text(id));
    if (ImGui::IsItemHovered()) {
        const auto a = ImGui::GetItemRectMin();
        const float side = ImGui::GetTextLineHeight();
        ImGui::GetWindowDrawList()->AddRect(a, ImVec2(a.x + side, a.y + side),
            ImGui::GetColorU32(palette.textDim), corner(4));
    }
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    return changed;
}
}
