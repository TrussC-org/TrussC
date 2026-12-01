#pragma once
#include <cstdlib>
#include <string>

namespace gui2 {
struct Shape {
    float windowRounding, childRounding, frameRounding, insetRounding, grabRounding, popupRounding;
    float childBorder, frameBorder, popupBorder;
    ImVec2 windowPadding, cardPadding, framePadding, itemSpacing;
    float sectionGap, headerScale, captionScale, titleScale, graphLabelScale; // sectionGap: between stacked cards, = windowPadding.x
    bool cardShadow;
    ImVec2 shadowOffset;
    float primaryShadow, secondaryShadow;
};
struct Palette {
    ImVec4 window, card, cardBorder, inset, insetHovered, console, consoleText;
    ImVec4 text, textDim, textOnAccent;
    ImVec4 accent, accentHovered, accentActive, accentSoft, selection;
    ImVec4 accentText, accent2, accent2Soft, accent2Text, labelBg;
    ImVec4 button, buttonHovered, buttonActive, buttonBorder;
    ImVec4 success, successSoft, failure, failureStrong, failureActive, failureSoft, warning, warningSoft, progress;
    ImVec4 tintSky, tintLilac, tintPink, shadow;
    ImVec4 graphGuide;
    bool light;
};
struct Theme { Shape shape; Palette palette; };
inline const Shape shapeToyWhite = {
    0, 16, 12, 10, 8, 14, 2, 2, 2,
    {16,14}, {16,14}, {12,5}, {10,10}, 16, .8f, .8f, 1.3f, .68f, true, {0,4}, 3, 0
};
inline const Shape shapeTamagotchi = {
    0, 22, 18, 14, 10, 18, 3, 3, 3,
    {16,14}, {16,14}, {16,9}, {10,10}, 16, .8f, .8f, 1.3f, .68f, false, {0,0}, 4, 3
};
inline const Palette toyWhite = {
    {0.95f, 0.96f, 0.99f, 1}, // window
    {1, 1, 1, 1}, // card
    {0.12f, 0.16f, 0.28f, 1}, // cardBorder
    {0.95f, 0.96f, 0.99f, 1}, // inset
    {0.91f, 0.93f, 0.98f, 1}, // insetHovered
    {0.95f, 0.96f, 0.99f, 1}, // console
    {0.12f, 0.16f, 0.28f, 1}, // consoleText
    {0.12f, 0.16f, 0.28f, 1}, // text
    {0.36f, 0.40f, 0.50f, 1}, // textDim
    {1, 1, 1, 1}, // textOnAccent
    {0.15f, 0.39f, 0.92f, 1}, // accent
    {0.12f, 0.34f, 0.88f, 1}, // accentHovered
    {0.10f, 0.28f, 0.76f, 1}, // accentActive
    {0.15f, 0.39f, 0.92f, 0.12f}, // accentSoft
    {0.15f, 0.39f, 0.92f, 0.25f}, // selection
    {0.11f, 0.31f, 0.85f, 1}, // accentText
    {0.49f, 0.23f, 0.93f, 1}, // accent2
    {0.49f, 0.23f, 0.93f, 0.12f}, // accent2Soft
    {0.43f, 0.16f, 0.85f, 1}, // accent2Text
    {0.90f, 0.93f, 0.99f, 1}, // labelBg
    {1, 1, 1, 1}, // button
    {0.91f, 0.94f, 1.00f, 1}, // buttonHovered
    {0.85f, 0.90f, 1.00f, 1}, // buttonActive
    {0.12f, 0.16f, 0.28f, 1}, // buttonBorder
    {0.07f, 0.42f, 0.21f, 1}, // success
    {0.84f, 0.96f, 0.89f, 1}, // successSoft
    {0.78f, 0.12f, 0.23f, 1}, // failure
    {0.85f, 0.18f, 0.27f, 1}, // failureStrong
    {0.62f, 0.11f, 0.19f, 1}, // failureActive
    {1.00f, 0.88f, 0.89f, 1}, // failureSoft
    {0.54f, 0.38f, 0.00f, 1}, // warning
    {1.00f, 0.88f, 0.40f, 1}, // warningSoft
    {0.15f, 0.39f, 0.92f, 1}, // progress
    {1, 1, 1, 1}, // tintSky
    {1, 1, 1, 1}, // tintLilac
    {1, 1, 1, 1}, // tintPink
    {0.78f, 0.84f, 1.00f, 1}, // shadow
    {0.82f, 0.85f, 0.91f, 1}, // graphGuide
    true
};
inline const Palette tamagotchi = {
    {0.80f, 0.89f, 1.00f, 1}, // window
    {1, 1, 1, 1}, // card
    {0.15f, 0.19f, 0.31f, 1}, // cardBorder
    {0.95f, 0.96f, 1.00f, 1}, // inset
    {0.89f, 0.93f, 1.00f, 1}, // insetHovered
    {0.80f, 0.84f, 0.75f, 1}, // console
    {0.11f, 0.15f, 0.11f, 1}, // consoleText
    {0.15f, 0.19f, 0.31f, 1}, // text
    {0.29f, 0.34f, 0.45f, 1}, // textDim
    {1, 1, 1, 1}, // textOnAccent
    {0.15f, 0.39f, 0.92f, 1}, // accent
    {0.12f, 0.34f, 0.88f, 1}, // accentHovered
    {0.10f, 0.28f, 0.76f, 1}, // accentActive
    {0.15f, 0.39f, 0.92f, 0.14f}, // accentSoft
    {0.15f, 0.39f, 0.92f, 0.25f}, // selection
    {0.11f, 0.31f, 0.85f, 1}, // accentText
    {0.49f, 0.23f, 0.93f, 1}, // accent2
    {0.49f, 0.23f, 0.93f, 0.14f}, // accent2Soft
    {0.43f, 0.16f, 0.85f, 1}, // accent2Text
    {0.87f, 0.93f, 1.00f, 1}, // labelBg
    {1, 1, 1, 1}, // button
    {0.91f, 0.94f, 1.00f, 1}, // buttonHovered
    {0.85f, 0.90f, 1.00f, 1}, // buttonActive
    {0.15f, 0.19f, 0.31f, 1}, // buttonBorder
    {0.07f, 0.42f, 0.21f, 1}, // success
    {0.80f, 0.95f, 0.87f, 1}, // successSoft
    {0.78f, 0.12f, 0.23f, 1}, // failure
    {0.85f, 0.18f, 0.27f, 1}, // failureStrong
    {0.62f, 0.11f, 0.19f, 1}, // failureActive
    {1.00f, 0.88f, 0.86f, 1}, // failureSoft
    {0.54f, 0.38f, 0.00f, 1}, // warning
    {1.00f, 0.88f, 0.40f, 1}, // warningSoft
    {0.15f, 0.39f, 0.92f, 1}, // progress
    {0.87f, 0.93f, 1.00f, 1}, // tintSky
    {0.91f, 0.89f, 1.00f, 1}, // tintLilac
    {1.00f, 0.87f, 0.93f, 1}, // tintPink
    {0, 0, 0, 0}, // shadow
    {0.82f, 0.85f, 0.91f, 1}, // graphGuide
    true
};
inline const Palette night = {
    {0.09f, 0.10f, 0.14f, 1}, // window
    {0.13f, 0.15f, 0.20f, 1}, // card
    {0.29f, 0.32f, 0.44f, 1}, // cardBorder
    {0.10f, 0.12f, 0.16f, 1}, // inset
    {0.16f, 0.19f, 0.26f, 1}, // insetHovered
    {0.06f, 0.07f, 0.10f, 1}, // console
    {0.85f, 0.87f, 0.92f, 1}, // consoleText
    {0.93f, 0.95f, 0.97f, 1}, // text
    {0.63f, 0.66f, 0.75f, 1}, // textDim
    {0.05f, 0.09f, 0.19f, 1}, // textOnAccent
    {0.37f, 0.58f, 1.00f, 1}, // accent
    {0.48f, 0.65f, 1.00f, 1}, // accentHovered
    {0.29f, 0.49f, 0.97f, 1}, // accentActive
    {0.37f, 0.58f, 1.00f, 0.18f}, // accentSoft
    {0.37f, 0.58f, 1.00f, 0.35f}, // selection
    {0.48f, 0.65f, 1.00f, 1}, // accentText
    {0.65f, 0.55f, 0.98f, 1}, // accent2
    {0.65f, 0.55f, 0.98f, 0.18f}, // accent2Soft
    {0.77f, 0.71f, 0.99f, 1}, // accent2Text
    {0.18f, 0.23f, 0.35f, 1}, // labelBg
    {0.18f, 0.20f, 0.28f, 1}, // button
    {0.23f, 0.25f, 0.35f, 1}, // buttonHovered
    {0.15f, 0.17f, 0.23f, 1}, // buttonActive
    {0.29f, 0.32f, 0.44f, 1}, // buttonBorder
    {0.24f, 0.84f, 0.55f, 1}, // success
    {0.12f, 0.23f, 0.18f, 1}, // successSoft
    {1.00f, 0.42f, 0.42f, 1}, // failure
    {0.79f, 0.23f, 0.23f, 1}, // failureStrong
    {0.58f, 0.15f, 0.16f, 1}, // failureActive
    {0.26f, 0.15f, 0.16f, 1}, // failureSoft
    {1.00f, 0.78f, 0.29f, 1}, // warning
    {0.29f, 0.23f, 0.08f, 1}, // warningSoft
    {0.37f, 0.58f, 1.00f, 1}, // progress
    {0.12f, 0.16f, 0.25f, 1}, // tintSky
    {0.16f, 0.15f, 0.25f, 1}, // tintLilac
    {0.21f, 0.16f, 0.23f, 1}, // tintPink
    {0.04f, 0.05f, 0.07f, 1}, // shadow
    {42.f/255, 49.f/255, 66.f/255, 1}, // graphGuide #2A3142
    false
};
inline const Theme& theme() {
    // Temporary comparison: toywhite|tamagotchi (default toywhite), DARK=1 swaps only the palette.
    static const Theme selected = [] {
        const char* value = std::getenv("TRUSSC_GUI2_THEME");
        const bool toy = value && std::string(value) == "tamagotchi";
        const char* dark = std::getenv("TRUSSC_GUI2_DARK");
        return Theme{toy ? shapeTamagotchi : shapeToyWhite,
            dark && std::string(dark) == "1" ? night : toy ? tamagotchi : toyWhite};
    }();
    return selected;
}
inline ImVec4 over(const ImVec4& tint, const ImVec4& surface) {
    return {tint.x * tint.w + surface.x * (1 - tint.w),
        tint.y * tint.w + surface.y * (1 - tint.w),
        tint.z * tint.w + surface.z * (1 - tint.w), 1};
}
inline const ImVec4 dangerText{1, 1, 1, 1};
inline ImVec4 darken(ImVec4 color, float factor) {
    color.x *= factor;
    color.y *= factor;
    color.z *= factor;
    return color;
}
inline ImVec4 alpha(ImVec4 color, float factor) { color.w *= factor; return color; }
inline void applyTheme(ImGuiStyle& s, const Theme& t) {
    s.WindowRounding = t.shape.windowRounding;
    s.ChildRounding = t.shape.childRounding;
    s.FrameRounding = t.shape.frameRounding;
    s.GrabRounding = t.shape.grabRounding;
    s.PopupRounding = t.shape.popupRounding;
    s.ChildBorderSize = t.shape.childBorder;
    s.FrameBorderSize = t.shape.frameBorder;
    s.PopupBorderSize = t.shape.popupBorder;
    s.WindowPadding = t.shape.windowPadding;
    s.FramePadding = t.shape.framePadding;
    s.ItemSpacing = t.shape.itemSpacing;
    s.ScrollbarSize = 16;
    s.ScrollbarPadding = 6;
    s.ScrollbarRounding = t.shape.grabRounding;
    s.DisabledAlpha = .5f;
    s.SeparatorTextBorderSize = 0;
    auto* c = s.Colors;
    c[ImGuiCol_WindowBg] = t.palette.window;
    c[ImGuiCol_ChildBg] = c[ImGuiCol_ScrollbarBg] = ImVec4(0,0,0,0);
    c[ImGuiCol_Border] = c[ImGuiCol_Separator] = t.palette.cardBorder;
    c[ImGuiCol_FrameBg] = t.palette.inset;
    c[ImGuiCol_FrameBgHovered] = c[ImGuiCol_FrameBgActive] = t.palette.insetHovered;
    c[ImGuiCol_Button] = t.palette.button;
    c[ImGuiCol_ButtonHovered] = t.palette.buttonHovered;
    c[ImGuiCol_ButtonActive] = t.palette.buttonActive;
    c[ImGuiCol_CheckMark] = c[ImGuiCol_SliderGrab] = c[ImGuiCol_SliderGrabActive] =
        c[ImGuiCol_NavCursor] = c[ImGuiCol_PlotLines] = t.palette.accent;
    c[ImGuiCol_Header] = t.palette.accentSoft;
    c[ImGuiCol_HeaderHovered] = alpha(t.palette.accentSoft, .7f);
    c[ImGuiCol_HeaderActive] = alpha(t.palette.accentSoft, 1.3f);
    c[ImGuiCol_TextSelectedBg] = t.palette.selection;
    c[ImGuiCol_PlotHistogram] = t.palette.progress;
    c[ImGuiCol_Text] = t.palette.text;
    c[ImGuiCol_TextDisabled] = t.palette.textDim;
    c[ImGuiCol_PopupBg] = c[ImGuiCol_TitleBg] = c[ImGuiCol_TitleBgActive] =
        c[ImGuiCol_TitleBgCollapsed] = c[ImGuiCol_MenuBarBg] = t.palette.card;
    c[ImGuiCol_ScrollbarGrab] = t.palette.light ? ImVec4(.79f,.82f,.89f,1) : t.palette.cardBorder;
    c[ImGuiCol_ScrollbarGrabHovered] = c[ImGuiCol_ScrollbarGrabActive] = t.palette.textDim;
    c[ImGuiCol_ModalWindowDimBg] = t.palette.light ? alpha(t.palette.window, .35f) : ImVec4(0,0,0,.55f);
}
}
