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
    ImVec4 hairline, divider, graphLine, failureHovered, scrollbarGrab;
    ImVec4 warningText, modalDim;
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
    {0.893f, 0.902f, 0.931f, 1}, // inset: ~6% below the window so wells read as recessed
    {0.855f, 0.874f, 0.921f, 1}, // insetHovered
    {0.893f, 0.902f, 0.931f, 1}, // console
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
    {0.692f, 0.706f, 0.748f, 1}, {0.89f, 0.91f, 0.95f, 1}, {0.15f, 0.39f, 0.92f, 1}, {0.78f, 0.12f, 0.23f, 1}, {0.70f, 0.74f, 0.83f, 1},
    {0.12f, 0.16f, 0.28f, 1}, {0.95f, 0.96f, 0.99f, 0.35f},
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
    {0.7025f, 0.7165f, 0.7585f, 1}, {0.86f, 0.90f, 0.96f, 1}, {0.15f, 0.39f, 0.92f, 1}, {0.78f, 0.12f, 0.23f, 1}, {0.55f, 0.60f, 0.51f, 1},
    {0.15f, 0.19f, 0.31f, 1}, {0.80f, 0.89f, 1.00f, 0.35f},
    true
};
inline const Palette toyNight = {
    {.070f, .082f, .120f, 1},
    {.110f, .129f, .188f, 1},
    {.40f, .46f, .64f, 1},
    {.070f, .082f, .120f, 1},
    {.150f, .175f, .250f, 1},
    {.070f, .082f, .120f, 1},
    {.86f, .88f, .93f, 1},
    {.93f, .94f, .97f, 1},
    {.64f, .68f, .78f, 1},
    {1, 1, 1, 1},
    {.15f, .39f, .92f, 1},
    {.19f, .43f, .95f, 1},
    {.09f, .24f, .66f, 1},
    {.30f, .52f, 1, .18f},
    {.30f, .52f, 1, .38f},
    {.55f, .70f, 1, 1},
    {.66f, .52f, 1, 1},
    {.66f, .52f, 1, .12f},
    {.78f, .70f, 1, 1},
    {.14f, .20f, .36f, 1},
    {.150f, .175f, .250f, 1},
    {.19f, .22f, .31f, 1},
    {.12f, .14f, .20f, 1},
    {.30f, .34f, .47f, 1},
    {.29f, .82f, .53f, 1},
    {.09f, .21f, .16f, 1},
    {1, .50f, .52f, 1},
    {.84f, .19f, .28f, 1},
    {.50f, .09f, .15f, 1},
    {.24f, .10f, .13f, 1},
    {1, .76f, .30f, 1},
    {.25f, .19f, .05f, 1},
    {.30f, .52f, 1, 1},
    {.110f, .129f, .188f, 1},
    {.110f, .129f, .188f, 1},
    {.110f, .129f, .188f, 1},
    {.165f, .196f, .306f, 1},
    {.16f, .19f, .27f, 1},
    {.30f, .34f, .47f, 1},
    {.17f, .20f, .28f, 1},
    {.42f, .62f, 1, 1},
    {.76f, .15f, .24f, 1},
    {.24f, .28f, .39f, 1},
    {1.00f, 0.76f, 0.30f, 1}, {0, 0, 0, .55f},
    false
};
inline Theme& mutableTheme() {
    static Theme selected = [] {
        const char* value = std::getenv("TRUSSC_GUI2_THEME");
        const bool toy = value && std::string(value) == "tamagotchi";
        return Theme{toy ? shapeTamagotchi : shapeToyWhite, toy ? tamagotchi : toyWhite};
    }();
    return selected;
}
inline const Theme& theme() { return mutableTheme(); }
inline void setDark(bool dark) {
    auto& current = mutableTheme();
    current.palette = dark ? toyNight : current.shape.childBorder > 2 ? tamagotchi : toyWhite;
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
// List-row hover underlays and tooltips: below insetRounding, so a ~24 px row never
// becomes a pill (pills mean "pressable").
inline constexpr float rowRounding = 6;
// Seconds the mouse rests on an item before its tooltip shows (ImGui's normal hover
// delay); the app schedules its event-driven redraw from the same value.
inline constexpr float tooltipDelay = 0.5f;
// Disabled run actions (RUN and the per-target buttons) stay blue and fade a
// little further than other disabled controls (DisabledAlpha .5).
inline constexpr float runDisabledAlpha = 0.45f;
inline void applyTheme(ImGuiStyle& s, const Theme& t) {
    s.WindowRounding = t.shape.windowRounding;
    s.ChildRounding = t.shape.childRounding;
    s.FrameRounding = t.shape.frameRounding;
    s.GrabRounding = t.shape.grabRounding;
    s.PopupRounding = t.shape.popupRounding;
    s.ChildBorderSize = t.shape.childBorder;
    s.HoverDelayNormal = tooltipDelay;
    // Menu item and list highlights: the row radius, never a hard-cornered strip.
    s.SelectableRounding = rowRounding;
    s.MenuItemRounding = rowRounding;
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
    s.DisabledAlpha = .5f;
    s.SeparatorTextBorderSize = 0;
    // Group headings (picker: In your addons folder / Registry) start on the cards' left edge.
    s.SeparatorTextPadding = ImVec2(0, s.SeparatorTextPadding.y);
    auto* c = s.Colors;
    c[ImGuiCol_WindowBg] = t.palette.window;
    c[ImGuiCol_ChildBg] = c[ImGuiCol_ScrollbarBg] = ImVec4(0,0,0,0);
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
    // Light keeps its paler general grab; scrollbarGrab is the console's.
    c[ImGuiCol_ScrollbarGrab] = t.palette.light ? ImVec4(.79f,.82f,.89f,1) : t.palette.scrollbarGrab;
    c[ImGuiCol_ScrollbarGrabHovered] = c[ImGuiCol_ScrollbarGrabActive] = t.palette.textDim;
    c[ImGuiCol_ModalWindowDimBg] = t.palette.modalDim;
}
}
