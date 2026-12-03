#pragma once
#include "Card.h"
namespace gui2 {
inline bool shadowButton(const char* id, float depth, const ImVec4& color, bool bold = false, float width = 0) {
    auto* draw = ImGui::GetWindowDrawList();
    if (depth > 0) {
        draw->ChannelsSplit(2);
        draw->ChannelsSetCurrent(1);
    }
    const int firstVertex = draw->VtxBuffer.Size;
    const bool clicked = ImGui::Button(text(id), ImVec2(width, 0));
    const bool active = ImGui::IsItemActive();
    if (depth > 0 && active)
        for (int i = firstVertex; i < draw->VtxBuffer.Size; ++i) draw->VtxBuffer[i].pos.y += depth;
    if (depth > 0) {
        draw->ChannelsSetCurrent(0);
        if (!active) {
            const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            draw->AddRectFilled(ImVec2(a.x, a.y+depth), ImVec2(b.x, b.y+depth),
                ImGui::GetColorU32(color), theme().shape.frameRounding);
        }
        draw->ChannelsMerge();
    }
    if (bold) {
        const auto a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        const auto size = ImGui::CalcTextSize(text(id));
        const auto align = ImGui::GetStyle().ButtonTextAlign;
        const ImVec2 pos(a.x + (b.x - a.x - size.x) * align.x + .6f,
                         a.y + (b.y - a.y - size.y) * align.y + (active ? depth : 0));
        draw->AddText(pos, ImGui::GetColorU32(ImGuiCol_Text), text(id));
    }
    return clicked;
}
inline bool button(const char* id) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .9f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, theme().palette.light ? gui2::alpha(theme().palette.cardBorder, .35f) : theme().palette.hairline);
    ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.text);
    const bool clicked = shadowButton(id, 0, theme().palette.cardBorder);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    return clicked;
}
inline bool smallPrimaryButton(const char* id) {
    const auto& t = theme();
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .9f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, t.palette.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, t.palette.accentHovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, t.palette.accentActive);
    ImGui::PushStyleColor(ImGuiCol_Text, t.palette.textOnAccent);
    ImGui::PushStyleColor(ImGuiCol_Border, t.palette.accentActive);
    const bool clicked = shadowButton(id, std::max(1.0f, t.shape.primaryShadow * .5f), t.palette.accentActive);
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    return clicked;
}
}
