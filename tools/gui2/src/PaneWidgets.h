#pragma once
#include "Card.h"
#include <algorithm>
namespace gui2 {
inline void centeredState(const char* id) {
    const char* label = text(id);
    const ImVec2 size = ImGui::CalcTextSize(label);
    const ImVec2 available = ImGui::GetContentRegionAvail();
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (std::max)(0.0f, (available.x - size.x) * .5f));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (std::max)(0.0f, (available.y - size.y) * .5f));
    ImGui::TextDisabled("%s", label);
}
inline void segmented(const char* const* labels, int count, int& selected) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .9f);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    ImVec2 groupStart = ImGui::GetCursorScreenPos();
    for (int i = 0; i < count; ++i) {
        if (i) ImGui::SameLine();
        const bool active = selected == i;
        ImGui::PushStyleColor(ImGuiCol_Button, active ? theme().palette.accent : theme().palette.card);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, active ? theme().palette.accentHovered : theme().palette.buttonHovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme().palette.accentActive);
        ImGui::PushStyleColor(ImGuiCol_Text, active ? theme().palette.textOnAccent : theme().palette.text);
        ImGui::PushStyleColor(ImGuiCol_Border, active ? theme().palette.accentActive : theme().palette.cardBorder);
        if (ImGui::Button(text(labels[i]))) selected = i;
        if (i) {
            const auto a = ImGui::GetItemRectMin();
            const auto b = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine(a, ImVec2(a.x, b.y), ImGui::GetColorU32(theme().palette.cardBorder));
        }
        if (std::string(labels[i]) == "profiler.gpu" && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text("profiler.gpu_tip"));
        ImGui::PopStyleColor(5);
    }
    const ImVec2 groupEnd = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddRect(groupStart, groupEnd, ImGui::GetColorU32(theme().palette.cardBorder), 3.0f);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
}
inline float segmentedWidth(const char* const* labels, int count) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .9f);
    float width = 0;
    for (int i = 0; i < count; ++i) {
        width += ImGui::CalcTextSize(text(labels[i])).x + ImGui::GetStyle().FramePadding.x * 2;
    }
    ImGui::PopFont();
    return width;
}
}
