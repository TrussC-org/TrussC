#pragma once
#include <cstdlib>
#include <string>

namespace gui2 {
struct Shape {
    float windowRounding, childRounding, frameRounding, insetRounding, grabRounding, popupRounding;
    float childBorder, frameBorder, popupBorder;
    ImVec2 windowPadding, cardPadding, framePadding, itemSpacing;
    float sectionGap, headerScale, captionScale, titleScale, graphLabelScale, monoScale, suffixScale;
};
struct Palette {
    ImVec4 window, card, cardBorder, inset, insetHovered, console, consoleText;
    ImVec4 text, textDim, textOnAccent;
    ImVec4 accent, accentHovered, accentActive, accentSoft, selection;
    ImVec4 accentText, accent2, accent2Soft, accent2Text, labelBg;
    ImVec4 button, buttonHovered, buttonActive, buttonBorder;
    ImVec4 success, successSoft, failure, failureStrong, failureActive, failureSoft, warning, warningSoft, progress;
    ImVec4 graphGuide;
    ImVec4 hairline, divider, graphLine, failureHovered, scrollbarGrab;
    ImVec4 warningText, modalDim;
    bool light;
    ImVec4 textSubtle;
    ImVec4 phaseDraw, phaseEvent;
};
struct Theme { Shape shape; Palette palette; };
inline ImVec4 rgb(unsigned hex) {
    return {((hex >> 16) & 255) / 255.f, ((hex >> 8) & 255) / 255.f, (hex & 255) / 255.f, 1};
}
inline ImVec4 mixInk(ImVec4 surface, ImVec4 ink, float amount) {
    return {surface.x + (ink.x - surface.x) * amount, surface.y + (ink.y - surface.y) * amount,
        surface.z + (ink.z - surface.z) * amount, 1};
}
namespace draftSpacing {
inline constexpr float outer = 16, cardGap = 12, padding = 16, contentGap = 8;
}
inline constexpr float actionRounding = 6.f;
inline ImFont* draftSans = nullptr;
inline ImFont* draftMono = nullptr;
inline ImFont* draftControl = nullptr;
inline Theme draftingTheme(bool paper, bool cyanotype) {
    Theme t{};
    auto& s = t.shape;
    s.windowPadding = {draftSpacing::outer, draftSpacing::outer};
    s.cardPadding = {draftSpacing::padding, draftSpacing::padding};
    s.framePadding = {12, 5};
    s.sectionGap = draftSpacing::cardGap;
    s.itemSpacing = {draftSpacing::cardGap, 10};
    s.childBorder = s.frameBorder = s.popupBorder = 1;
    s.headerScale = .88f;
    s.captionScale = .82f;
    s.monoScale = .97f;
    s.suffixScale = .80f;
    s.titleScale = 1.3f;
    s.graphLabelScale = .72f;

    auto& p = t.palette;
    const auto token = [&](unsigned draft, unsigned cerulean, unsigned cyan) {
        return rgb(paper ? draft : cyanotype ? cyan : cerulean);
    };
    // Cyanotype follows the trussc.org blueprint: cards are the page colour, separated by light rules only.
    p.window = token(0xdfddd5, 0x080b0f, 0x182e4f);
    p.card = token(0xe8e6df, 0x121922, 0x182e4f);
    p.inset = token(0xd5d3ca, 0x0b1016, 0x0f1f36);
    p.console = token(0x11171d, 0x0f151c, 0x0e1c31);
    p.consoleText = rgb(cyanotype ? 0xebf2fa : 0xe6edf3);
    p.text = token(0x16181a, 0xe6edf3, 0xebf2fa);
    p.textDim = token(0x4d545a, 0x8696a5, 0xa8bbd3);
    p.textSubtle = token(0x5b6269, 0x84929e, 0x8099bb);
    p.buttonBorder = p.hairline = p.graphGuide = p.divider = token(0xa9a79e, 0x2f3e4c, 0x486998);
    const auto rule = [&](float strength) { return mixInk(p.card, p.text, strength); };
    p.cardBorder = paper ? mixInk(p.window, p.text, .55f) : cyanotype ? p.text : p.hairline;
    p.insetHovered = p.buttonHovered = rule(.09f);
    p.buttonActive = rule(.16f);
    p.button = p.card;
    p.accent = token(0x0a6fae, 0x1aa3e8, 0xf7cb64);
    p.accentHovered = token(0x1aa3e8, 0x5cc2f5, 0xf9da88);
    p.accentActive = token(0x075a8e, 0x0c7fbd, 0xe0a92e);
    p.textOnAccent = token(0xffffff, 0x03131d, 0x1a1400);
    p.graphLine = p.accentText = paper ? p.accent : p.accentHovered;
    p.accent2 = p.accent2Text = token(0x0a8073, 0x5ee0d0, 0x8fd3ff);
    p.phaseDraw = p.text;
    p.phaseEvent = token(0x996500, 0xeab45c, 0xff917d);
    p.accentSoft = p.accent;
    p.accent2Soft = p.accent2;
    p.accentSoft.w = p.accent2Soft.w = .16f;
    p.selection = p.accent;
    p.selection.w = .35f;
    p.labelBg = mixInk(p.card, p.accent, .09f);
    p.progress = p.accent;
    p.scrollbarGrab = rule(.35f);
    p.failureStrong = rgb(0xc53846);
    p.failureHovered = rgb(0xb22d39);
    p.failureActive = rgb(0x922432);
    p.light = paper;
    p.success = paper ? ImVec4(.07f, .42f, .21f, 1) : ImVec4(.29f, .82f, .53f, 1);
    p.successSoft = paper ? ImVec4(.84f, .96f, .89f, 1) : ImVec4(.09f, .21f, .16f, 1);
    p.failure = paper ? ImVec4(.78f, .12f, .23f, 1) : ImVec4(1, .50f, .52f, 1);
    p.failureSoft = paper ? ImVec4(1, .88f, .89f, 1) : ImVec4(.24f, .10f, .13f, 1);
    p.warning = paper ? ImVec4(.54f, .38f, 0, 1) : ImVec4(1, .76f, .30f, 1);
    p.warningSoft = paper ? ImVec4(1, .88f, .40f, 1) : ImVec4(.25f, .19f, .05f, 1);
    p.warningText = paper ? ImVec4(.12f, .16f, .28f, 1) : p.warning;
    p.modalDim = paper ? ImVec4(.95f, .96f, .99f, .35f) : ImVec4(0, 0, 0, .55f);
    return t;
}
// HUB_STYLE=cyanotype forces the spare palette and bypasses appearance toggling and saving.
inline bool cyanotypeForced() {
    static const bool forced = [] {
        const char* style = std::getenv("HUB_STYLE");
        return style && std::string(style) == "cyanotype";
    }();
    return forced;
}
inline Theme& mutableTheme() {
    static Theme selected = draftingTheme(!cyanotypeForced(), cyanotypeForced());
    return selected;
}
inline const Theme& theme() { return mutableTheme(); }
inline void pushMono(float scale, bool control = false) {
    ImGui::PushFont(control ? draftControl : draftMono,
        ImGui::GetStyle().FontSizeBase * scale * theme().shape.monoScale);
}
inline void setDark(bool dark) {
    if (!cyanotypeForced()) mutableTheme() = draftingTheme(!dark, false);
}
inline ImVec4 over(const ImVec4& tint, const ImVec4& surface) {
    return {tint.x * tint.w + surface.x * (1 - tint.w),
        tint.y * tint.w + surface.y * (1 - tint.w),
        tint.z * tint.w + surface.z * (1 - tint.w), 1};
}
inline const ImVec4 dangerText{1, 1, 1, 1};
inline ImVec4 alpha(ImVec4 color, float factor) { color.w *= factor; return color; }
inline constexpr float corner(float) { return 0.f; }
inline float rowRounding() { return corner(6); }
// Seconds the mouse rests on an item before its tooltip shows (ImGui's normal hover
// delay); the app schedules its event-driven redraw from the same value.
inline constexpr float tooltipDelay = 0.6f;
// Disabled run actions remain distinguishable while retaining readable contrast.
inline constexpr float runDisabledAlpha = 0.7f;
inline void applyTheme(ImGuiStyle& s, const Theme& t) {
    s.WindowRounding = t.shape.windowRounding;
    s.ChildRounding = t.shape.childRounding;
    s.FrameRounding = t.shape.frameRounding;
    s.GrabRounding = t.shape.grabRounding;
    s.PopupRounding = t.shape.popupRounding;
    s.ChildBorderSize = t.shape.childBorder;
    s.HoverDelayNormal = tooltipDelay;
    s.SelectableRounding = rowRounding();
    s.MenuItemRounding = rowRounding();
    // The full-window ##hub has no outline: the OS window frame is the only edge.
    s.WindowBorderSize = 0;
    s.FrameBorderSize = t.shape.frameBorder;
    s.PopupBorderSize = t.shape.popupBorder;
    s.WindowPadding = t.shape.windowPadding;
    s.FramePadding = t.shape.framePadding;
    s.ItemSpacing = t.shape.itemSpacing;
    s.ScrollbarSize = 16;
    s.ScrollbarPadding = 6;
    s.ScrollbarRounding = t.shape.grabRounding;
    s.DisabledAlpha = .7f;
    s.SeparatorTextBorderSize = 0;
    // Group headings (picker: In your addons folder / Registry) start on the cards' left edge.
    s.SeparatorTextPadding = ImVec2(0, s.SeparatorTextPadding.y);
    auto* c = s.Colors;
    s.TabRounding = s.ImageRounding = s.TreeLinesRounding = 0;
    c[ImGuiCol_TableHeaderBg] = t.palette.inset;
    c[ImGuiCol_TableBorderStrong] = t.palette.text;
    c[ImGuiCol_TableBorderLight] = t.palette.divider;
    c[ImGuiCol_WindowBg] = t.palette.window;
    c[ImGuiCol_ChildBg] = c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_Border] = t.palette.cardBorder;
    c[ImGuiCol_Separator] = t.palette.divider;
    c[ImGuiCol_FrameBg] = t.palette.inset;
    c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_FrameBgActive] = t.palette.insetHovered;
    c[ImGuiCol_Button] = t.palette.button;
    c[ImGuiCol_ButtonHovered] = t.palette.buttonHovered;
    c[ImGuiCol_ButtonActive] = t.palette.buttonActive;
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = c[ImGuiCol_SliderGrabActive] =
        c[ImGuiCol_NavCursor] = t.palette.accent;
    c[ImGuiCol_PlotLines] = t.palette.graphLine;
    c[ImGuiCol_Header] = t.palette.accentSoft;
    c[ImGuiCol_HeaderHovered] = alpha(t.palette.accentSoft, .7f);
    c[ImGuiCol_HeaderActive] = alpha(t.palette.accentSoft, 1.3f);
    c[ImGuiCol_TextSelectedBg] = t.palette.selection;
    c[ImGuiCol_PlotHistogram] = t.palette.progress;
    c[ImGuiCol_Text] = t.palette.text;
    // The caret: ImGui's default is white, invisible on the light input fields.
    c[ImGuiCol_InputTextCursor] = t.palette.text;
    c[ImGuiCol_TextDisabled] = t.palette.textDim;
    c[ImGuiCol_PopupBg] = t.palette.button;
    c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] =
        c[ImGuiCol_TitleBgCollapsed] = c[ImGuiCol_MenuBarBg] = t.palette.card;
    c[ImGuiCol_ScrollbarGrab] = t.palette.scrollbarGrab;
    c[ImGuiCol_ScrollbarGrabHovered] = c[ImGuiCol_ScrollbarGrabActive] = t.palette.textDim;
    c[ImGuiCol_ModalWindowDimBg] = t.palette.modalDim;
}
}
