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
inline void segmented(const char* const* labels, int count, int& selected, float scale = .9f) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * scale);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
    constexpr float rounding = 3.0f;
    // Labels repeat across controls ("All"), so scope the IDs by the first label.
    ImGui::PushID(labels[0]);
    ImVec2 groupStart = ImGui::GetCursorScreenPos();
    for (int i = 0; i < count; ++i) {
        if (i) ImGui::SameLine();
        const bool active = selected == i;
        // Paint the fill ourselves so the end segments follow the outline's rounded corners.
        const ImVec2 p = ImGui::GetCursorScreenPos();
        const ImVec2 textSize = ImGui::CalcTextSize(text(labels[i]));
        const ImVec2 q(p.x + textSize.x + ImGui::GetStyle().FramePadding.x * 2, p.y + textSize.y + ImGui::GetStyle().FramePadding.y * 2);
        const bool disabled = (ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
        const bool hovered = !disabled && ImGui::IsMouseHoveringRect(p, q) && ImGui::IsWindowHovered();
        const bool held = hovered && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        const ImVec4 fill = held ? theme().palette.accentActive : active ? (hovered ? theme().palette.accentHovered : theme().palette.accent) : (hovered ? theme().palette.buttonHovered : theme().palette.card);
        ImDrawFlags corners = ImDrawFlags_RoundCornersNone;
        if (i == 0) corners |= ImDrawFlags_RoundCornersLeft;
        if (i == count - 1) corners |= ImDrawFlags_RoundCornersRight;
        ImGui::GetWindowDrawList()->AddRectFilled(p, q, ImGui::GetColorU32(fill), rounding, corners);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, active ? theme().palette.textOnAccent : theme().palette.text);
        ImGui::PushStyleColor(ImGuiCol_Border, active ? theme().palette.accentActive : theme().palette.cardBorder);
        if (ImGui::Button(text(labels[i]))) selected = i;
        if (i) {
            const auto a = ImGui::GetItemRectMin();
            const auto b = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddLine(a, ImVec2(a.x, b.y), ImGui::GetColorU32(theme().palette.cardBorder));
        }
        if (std::string(labels[i]) == "profiler.gpu" && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(text("profiler.gpu_tip"));
        ImGui::PopStyleColor(5);
    }
    const ImVec2 groupEnd = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddRect(groupStart, groupEnd, ImGui::GetColorU32(theme().palette.cardBorder), rounding);
    ImGui::PopID();
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
}
inline float segmentedWidth(const char* const* labels, int count, float scale = .9f) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * scale);
    float width = 0;
    for (int i = 0; i < count; ++i) {
        width += ImGui::CalcTextSize(text(labels[i])).x + ImGui::GetStyle().FramePadding.x * 2;
    }
    ImGui::PopFont();
    return width;
}
}
