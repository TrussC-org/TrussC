#include "ProfilerPane.h"
#include "ConsoleSelection.h"
#include "StructurePane.h"
#include <TrussC.h>
#include <tcxImGui.h>
#include <imgui/imgui_internal.h>
#include "ProjectHub.h"
#include "Hub.h"
#ifdef _WIN32
#include <windows.h>
#endif
#include "TrussCVersion.h"
#include "ProjectAddons.h"
#include <ctime>
#include "RunMonitor.h"
#include "SourceLocator.h"
#include "IncludeGraphMonitor.h"
#include "ProjectName.h"
#include "GeneratedFile.h"
#include "BuildPreferences.h"
#include "Strings.h"
#include "Card.h"
#include "PaneWidgets.h"
#include "Buttons.h"
#include "EmbeddedFonts.h"
#include "Tooltip.h"
#include "Logo.h"
#include "HomePath.h"
#include "DiagnosticLocation.h"
#include "DownloadPrompt.h"
#include <algorithm>
#include <atomic>
#include <fstream>
#include <deque>
#include <future>
#include <thread>
#include <chrono>
#include <cctype>
#include <cmath>
#include <optional>
#include <mutex>
#include <memory>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <vector>
#include <utility>
#include <tuple>

using namespace tc;
using namespace tcx;
namespace fs = std::filesystem;
using gui2::text;
using gui2::theme;
using gui2::beginCard;
using gui2::endCard;
using gui2::sectionHeader;
using gui2::checkbox;
using gui2::beginCompactContextMenu;
using gui2::endCompactContextMenu;
using gui2::actionButton;
using gui2::button;
using gui2::smallPrimaryButton;
using gui2::TipCell;
using gui2::TipRow;
using gui2::tipTextWidth;
using gui2::tooltip;
using gui2::tooltipRows;

namespace {
// name: the worker's thread name (Linux allows 15 bytes), shown by the profiler and debuggers.
template <typename F>
auto detachedFuture(const char* name, F work) -> std::future<decltype(work())> {
    using Result = decltype(work());
    auto promise = std::make_shared<std::promise<Result>>();
    auto future = promise->get_future();
    std::thread([name, promise, work] {
        setCurrentThreadName(name);
        try { promise->set_value(work()); }
        catch (...) { promise->set_exception(std::current_exception()); }
    }).detach();
    return future;
}
bool hasSetupEnvironment(const char* name) {
    if (std::getenv(name)) return true;
#ifdef __APPLE__
    const std::string command = std::string("/bin/zsh -c 'source ~/.zshrc 2>/dev/null; source ~/.zprofile 2>/dev/null; printenv ") + name + "' 2>/dev/null";
    FILE* pipe = popen(command.c_str(), "r");
    if (!pipe) return false;
    char buffer[16];
    const bool found = fgets(buffer, sizeof(buffer), pipe) != nullptr;
    pclose(pipe);
    return found;
#else
    return false;
#endif
}
constexpr float monitorSplitWidth = 680.0f;
constexpr size_t logMaxBytes = 1024 * 1024, logKeepBytes = 768 * 1024;
void trimLogFront(std::string& value, size_t maxBytes, size_t keepBytes) {
    if (value.size() <= maxBytes) return;
    const auto end = value.find('\n', value.size() - keepBytes);
    value.erase(0, end == std::string::npos ? value.size() : end + 1);
}
// Wrap at words; split a UTF-8 token only when it exceeds the width.
int wrapped(const std::string& value, bool measureOnly = false, float availableWidth = 0) {
    const float width = (std::max)(1.0f, availableWidth > 0 ? availableWidth : ImGui::GetContentRegionAvail().x);
    int lines = 0;
    const char* start = value.data();
    const char* end = start + value.size();
    while (start < end) {
        const char* lineEnd = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), start, end, width);
        if (lineEnd == start && *start != '\n') {
            ++lineEnd;
            while (lineEnd < end && (static_cast<unsigned char>(*lineEnd) & 0xc0) == 0x80) ++lineEnd;
        }
        ++lines;
        if (!measureOnly) {
            ImGui::TextUnformatted(start, lineEnd);
        }
        start = lineEnd;
        while (start < end && (*start == ' ' || *start == '\t')) ++start;
        if (start < end && *start == '\n') ++start;
    }
    return lines;
}
ImGuiWindow* readOnlyText(const char* label, std::string& value, ImVec2 size) {
    auto* parent = ImGui::GetCurrentWindow();
    const ImGuiID id = parent->GetID(label);
    ImGui::InputTextMultiline(label, value.data(), value.size() + 1, size,
        ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_WordWrap | ImGuiInputTextFlags_NoUndoRedo);
    for (auto* window : parent->DC.ChildWindows) if (window->ChildId == id) return window;
    return nullptr;
}
// Match InputTextMultiline's word-wrap line index, including trailing newlines.
int inputTextLines(const std::string& value, float width) {
    const char* start = value.data();
    const char* end = start + value.size();
    int lines = 0;
    while (start < end) {
        ++lines;
        start = ImFontCalcWordWrapPositionEx(ImGui::GetFont(), ImGui::GetFontSize(), start, end,
            (std::max)(1.0f, width), ImDrawTextFlags_WrapKeepBlanks);
        if (start < end && *start == '\n') ++start;
    }
    if (value.empty() || value.back() == '\n') ++lines;
    return lines;
}
bool removeButton(float size) {
    // Quiet square button with a drawn cross: no frame until hovered.
    const auto p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##remove", ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    auto* draw = ImGui::GetWindowDrawList();
    if (hovered) draw->AddRectFilled(p, ImVec2(p.x + size, p.y + size),
        ImGui::GetColorU32(theme().palette.buttonHovered), theme().shape.frameRounding * .5f);
    const float r = size * .18f;
    const ImVec2 c(p.x + size * .5f, p.y + size * .5f);
    const ImU32 color = ImGui::GetColorU32(hovered ? theme().palette.text : gui2::alpha(theme().palette.textDim, .8f));
    draw->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), color, 1.5f);
    draw->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), color, 1.5f);
    return clicked;
}
// Header navigation as an icon: a framed one-period sine for the Monitor, a tabbed
// folder for the Project. Same iconSize box as the layout icon, so neither moves when
// the screen changes.
bool navIconButton(const char* labelId, float size, bool toMonitor) {
    const auto p = ImGui::GetCursorScreenPos();
    const std::string id = std::string(text(labelId)) + "###nav-button";
    const bool clicked = ImGui::InvisibleButton(id.c_str(), ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    auto* draw = ImGui::GetWindowDrawList();
    if (hovered) draw->AddRectFilled(p, ImVec2(p.x + size, p.y + size),
        ImGui::GetColorU32(theme().palette.buttonHovered), theme().shape.frameRounding * .5f);
    const ImU32 color = ImGui::GetColorU32(hovered ? theme().palette.text : gui2::alpha(theme().palette.textDim, .8f));
    const float stroke = 1.2f;
    const ImVec2 c(p.x + size * .5f, p.y + size * .5f);
    const auto at = [&](float x, float y) { return ImVec2(c.x + x * size, c.y + y * size); };
    if (toMonitor) {
        draw->AddRect(at(-.34f, -.26f), at(.34f, .26f), color, gui2::corner(.06f * size), 0, stroke);
        ImVec2 wave[33];
        for (int i = 0; i <= 32; ++i) {
            const float t = i / 32.f;
            wave[i] = at(-.23f + .46f * t, -.12f * std::sin(t * 2 * 3.14159265f));
        }
        draw->AddPolyline(wave, 33, color, 0, stroke);
    } else {
        // Both sides in by half a stroke: one line width narrower than the frame above.
        const float k = (.34f - stroke * .5f / size) / .34f;
        const ImVec2 folder[] = {at(-.34f * k, -.24f), at(-.10f * k, -.24f), at(0, -.14f),
                                 at(.34f * k, -.14f), at(.34f * k, .25f), at(-.34f * k, .25f)};
        draw->AddPolyline(folder, 6, color, ImDrawFlags_Closed, stroke);
    }
    if (hovered) tooltip(text(labelId));
    return clicked;
}
// "AA" with the second A larger: switches the large-text interface. Tinted while on.
bool textSizeButton(float size, bool on) {
    const auto p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##text-size", ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    auto* draw = ImGui::GetWindowDrawList();
    if (hovered || on) draw->AddRectFilled(p, ImVec2(p.x + size, p.y + size),
        ImGui::GetColorU32(on ? gui2::alpha(theme().palette.accent, .25f) : theme().palette.buttonHovered),
        theme().shape.frameRounding * .5f);
    const ImU32 color = ImGui::GetColorU32(on ? theme().palette.accentText
        : hovered ? theme().palette.text : gui2::alpha(theme().palette.textDim, .8f));
    ImFont* font = ImGui::GetFont();
    const float small = size * .42f, large = size * .66f;
    const float smallWidth = font->CalcTextSizeA(small, FLT_MAX, 0, "A").x;
    const float largeWidth = font->CalcTextSizeA(large, FLT_MAX, 0, "A").x;
    const float x = p.x + (size - smallWidth - largeWidth) * .5f;
    // Shared baseline: each glyph's ascent from the same line near the bottom.
    const float baseline = p.y + size * .76f;
    const auto ascent = [&](float px) { return font->GetFontBaked(px)->Ascent; };
    draw->AddText(font, small, ImVec2(x, baseline - ascent(small)), color, "A");
    draw->AddText(font, large, ImVec2(x + smallWidth, baseline - ascent(large)), color, "A");
    if (hovered) tooltip(text(on ? "nav.text_normal" : "nav.text_large"));
    return clicked;
}
bool layoutButton(float size, bool wide) {
    const auto p = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton("##monitor-layout", ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    auto* draw = ImGui::GetWindowDrawList();
    if (hovered) draw->AddRectFilled(p, ImVec2(p.x + size, p.y + size),
        ImGui::GetColorU32(theme().palette.buttonHovered), theme().shape.frameRounding * .5f);
    const ImU32 color = ImGui::GetColorU32(hovered ? theme().palette.text : gui2::alpha(theme().palette.textDim, .8f));
    // A small window frame with one divider, the console's pane tinted: reads as
    // a panel layout (like an editor's "toggle panel" icon), not as two bars.
    // It shows the layout a click switches to.
    const float mx = size * .16f, my = size * .24f, rounding = gui2::corner(size * .1f);
    const ImVec2 a(p.x + mx, p.y + my), b(p.x + size - mx, p.y + size - my);
    const ImU32 fill = ImGui::GetColorU32(gui2::alpha(hovered ? theme().palette.accent : theme().palette.textDim, .35f));
    if (wide) {
        const float mid = a.y + (b.y - a.y) * .55f;
        draw->AddRectFilled(ImVec2(a.x, mid), b, fill, rounding, ImDrawFlags_RoundCornersBottom);
        draw->AddLine(ImVec2(a.x, mid), ImVec2(b.x, mid), color, 1.2f);
    } else {
        const float mid = a.x + (b.x - a.x) * .55f;
        draw->AddRectFilled(ImVec2(mid, a.y), b, fill, rounding, ImDrawFlags_RoundCornersRight);
        draw->AddLine(ImVec2(mid, a.y), ImVec2(mid, b.y), color, 1.2f);
    }
    draw->AddRect(a, b, color, rounding, 0, 1.2f);
    if (hovered) tooltip(text(wide ? "layout.one" : "layout.two"));
    return clicked;
}
constexpr float logButtonPadding = 4.f;
bool logButton(float scale) {
    gui2::pushMono(scale, true);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(logButtonPadding, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, gui2::actionRounding);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    const bool clicked = ImGui::SmallButton(text("hub.last_log"));
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    return clicked;
}
float secondaryWidth(const char* id) {
    gui2::pushMono(gui2::buttonScale, true);
    const float width = ImGui::CalcTextSize(text(id)).x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::PopFont();
    return width;
}
// A secondary button whose label "Name (Suffix)" draws the parenthesised part in a
// smaller font, like RUN's build type. ImGui and MCP see the whole label; the
// ID stays "##edit-button" whatever the editor. No parentheses: a plain button.
float suffixButtonWidth(const char* id, float scale = gui2::buttonScale) {
    const std::string full = text(id);
    const auto split = full.find(" (");
    if (split == std::string::npos) return secondaryWidth(id);
    gui2::pushMono(scale, true);
    const float size = ImGui::GetFontSize();
    const float width = ImGui::CalcTextSize(full.substr(0, split).c_str()).x
        + ImGui::GetFont()->CalcTextSizeA(size * theme().shape.suffixScale, FLT_MAX, 0, full.c_str() + split).x
        + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::PopFont();
    return width;
}
bool suffixButton(const char* id, float scale = gui2::buttonScale) {
    const std::string full = text(id);
    const auto split = full.find(" (");
    if (split == std::string::npos) return button(id, scale);
    const std::string main = full.substr(0, split), suffix = full.substr(split);
    const float width = suffixButtonWidth(id, scale);
    ImGui::PushID("##edit-button");
    gui2::pushMono(scale, true);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_Border, theme().palette.hairline);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0)); // The real text is drawn below.
    const bool clicked = actionButton(id, width);
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar();
    const float fontSize = ImGui::GetFontSize(), suffixSize = fontSize * theme().shape.suffixScale;
    const ImVec2 mainSize = ImGui::CalcTextSize(main.c_str());
    const ImVec2 suffixExtent = ImGui::GetFont()->CalcTextSizeA(suffixSize, FLT_MAX, 0, suffix.c_str());
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    const ImVec2 pos(a.x + (b.x - a.x - mainSize.x - suffixExtent.x) * .5f, a.y + (b.y - a.y - mainSize.y) * .5f);
    const float baseline = ImGui::GetFont()->GetFontBaked(fontSize)->Ascent - ImGui::GetFont()->GetFontBaked(suffixSize)->Ascent;
    auto* draw = ImGui::GetWindowDrawList();
    const ImU32 color = ImGui::GetColorU32(theme().palette.text);
    draw->AddText(pos, color, main.c_str());
    draw->AddText(ImGui::GetFont(), suffixSize, ImVec2(pos.x + mainSize.x, pos.y + baseline), color, suffix.c_str());
    ImGui::PopFont();
    ImGui::PopID();
    return clicked;
}
// A section header's action: compact button, right-aligned on the header row
// (call right after sectionHeader()). Its top margin equals its right margin.
// Copy as a clipboard icon (two overlapping sheets) for header rows too narrow for its label.
bool copyIconButton(float rightInset = 0) {
    const float size = gui2::headerRowHeight();
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - size - rightInset);
    ImGui::SetCursorPosY(gui2::headerRowY());
    const bool clicked = ImGui::InvisibleButton(text("monitor.copy"), ImVec2(size, size));
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    auto* draw = ImGui::GetWindowDrawList();
    const ImU32 border = ImGui::GetColorU32(theme().palette.divider);
    draw->AddRect(a, b, border, gui2::actionRounding, 0, 1.2f);
    const ImU32 color = ImGui::GetColorU32(hovered ? theme().palette.text : theme().palette.textDim);
    // Back sheet up-left, front sheet down-right, offset on both axes.
    const float s = size * .27f, cx = (a.x + b.x) * .5f, cy = (a.y + b.y) * .5f, k = .35f;
    draw->AddRect(ImVec2(cx - s, cy - s), ImVec2(cx + s * k, cy + s * k), color, gui2::corner(1.5f), 0, 1.3f);
    draw->AddRectFilled(ImVec2(cx - s * k, cy - s * k), ImVec2(cx + s, cy + s), ImGui::GetColorU32(theme().palette.card), gui2::corner(1.5f));
    draw->AddRect(ImVec2(cx - s * k, cy - s * k), ImVec2(cx + s, cy + s), color, gui2::corner(1.5f), 0, 1.3f);
    if (hovered) tooltip(text("monitor.copy"));
    return clicked;
}
// A text action sitting on a section rule, like the site's "CODE ›": accent caption text, no box.
bool captionTextButton(const char* id, float rightInset) {
    auto* window = ImGui::GetCurrentWindow();
    // Measure the rule before pushing the caption font: captionOffset() depends on the current font,
    // and the rule itself was placed by beginCaptionCard under the body font.
    const float offset = gui2::captionOffset();
    std::string label = text(id);
    for (auto& c : label) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    gui2::pushMono(theme().shape.headerScale, true);
    const ImVec2 size = ImGui::CalcTextSize(label.c_str());
    const float pad = 6;
    const float width = size.x + pad * 2;
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - width - rightInset);
    ImGui::PushClipRect(window->OuterRectClipped.Min, window->OuterRectClipped.Max, false);
    const float ruleY = window->Pos.y + offset;
    ImGui::SetCursorPosY(offset - std::floor(size.y * .5f) - 2);
    const auto pos = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, ImVec2(width, size.y + 4));
    const bool hovered = ImGui::IsItemHovered();
    const bool disabled = (ImGui::GetCurrentContext()->CurrentItemFlags & ImGuiItemFlags_Disabled) != 0;
    auto* draw = window->DrawList;
    // Break the rule under the label, then draw the label centred on it.
    draw->AddRectFilled({pos.x, ruleY - 1}, {pos.x + width, ruleY + 2}, ImGui::GetColorU32(theme().palette.card));
    const auto& palette = theme().palette;
    const ImVec4 ink = disabled ? palette.textDim : hovered ? palette.text : palette.accentText;
    const float textY = gui2::captionTextY(ruleY + .5f, size.y, true);
    draw->AddText(ImVec2(pos.x + pad, textY), ImGui::GetColorU32(ink), label.c_str());
    if (hovered && !disabled) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    ImGui::PopClipRect();
    ImGui::PopFont();
    return clicked;
}
bool headerButton(const char* id, bool primary = false, float rightInset = 0, bool captionBand = false) {
    if (captionBand) return captionTextButton(id, rightInset);  // + Add and Done alike
    const float rowHeight = gui2::headerRowHeight();
    gui2::pushMono(gui2::buttonScale, true);
    const float labelHeight = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    // The primary "Done" gets longer ends than the secondary "+ Add".
    const ImVec2 padding(primary ? 16.0f : 10.0f, (std::max)(1.0f, (rowHeight - labelHeight) * .5f));
    const float width = secondaryWidth(id) - ImGui::GetStyle().FramePadding.x * 2 + padding.x * 2;
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - width - rightInset);
    if (captionBand) {
        auto* window = ImGui::GetCurrentWindow();
        ImGui::PushClipRect(window->OuterRectClipped.Min, window->OuterRectClipped.Max, false);
        ImGui::SetCursorPosY(gui2::captionOffset() - std::floor(rowHeight * .5f));
        const auto pos = ImGui::GetCursorScreenPos();
        const float ruleY = window->Pos.y + gui2::captionOffset();
        window->DrawList->AddRectFilled({pos.x - 4, ruleY}, {pos.x + width + 4, ruleY + 2},
            ImGui::GetColorU32(theme().palette.card));
    } else ImGui::SetCursorPosY(gui2::headerRowY());
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
    bool clicked = false;
    if (primary) {
        // Filled accent with white text: the action that finishes a mode.
        const auto& palette = theme().palette;
        gui2::pushMono(gui2::buttonScale, true);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, palette.accent);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, palette.accentHovered);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, palette.accentActive);
        ImGui::PushStyleColor(ImGuiCol_Text, palette.textOnAccent);
        clicked = actionButton(id);
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar();
        ImGui::PopFont();
    } else {
        clicked = button(id);
    }
    ImGui::PopStyleVar();
    if (captionBand) ImGui::PopClipRect();
    return clicked;
}
void label(const char* id) { ImGui::TextUnformatted(text(id)); }
bool primaryButton(const char* id, bool compact = false, float width = 0) {
    gui2::pushMono(gui2::buttonScale, true);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, compact ? ImVec2(20, ImGui::GetStyle().FramePadding.y) : ImVec2(20, 8));
    const auto& t = theme();
    ImGui::PushStyleColor(ImGuiCol_Button, t.palette.accent);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, t.palette.accentHovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, t.palette.accentActive);
    ImGui::PushStyleColor(ImGuiCol_Text, t.palette.textOnAccent);
    ImGui::PushStyleColor(ImGuiCol_Border, t.palette.buttonBorder);
    bool clicked = actionButton(id, width);
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    return clicked;
}
bool dangerButton(const char* id, bool compact = false, float width = 0) {
    gui2::pushMono(gui2::buttonScale, true);
    const auto& t = theme();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, compact ? ImVec2(20, ImGui::GetStyle().FramePadding.y) : ImVec2(20, 8));
    ImGui::PushStyleColor(ImGuiCol_Button, t.palette.failureStrong);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, t.palette.failureHovered);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, t.palette.failureActive);
    ImGui::PushStyleColor(ImGuiCol_Text, gui2::dangerText);
    ImGui::PushStyleColor(ImGuiCol_Border, t.palette.buttonBorder);
    const bool clicked = actionButton(id, width);
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    return clicked;
}
void captionText(const std::string& value) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    wrapped(value);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

void caption(const char* id) { captionText(text(id)); }

// Middle-elide local paths using the font in which they will be drawn.
void localPathText(const std::string& full, bool secondary = true) {
    if (secondary) ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
    const auto value = homeShortened(full);
    const float width = ImGui::GetContentRegionAvail().x;
    const auto path = middleElided(value, [width](const std::string& candidate) {
        return ImGui::CalcTextSize(candidate.c_str()).x <= width;
    });
    if (secondary) ImGui::TextDisabled("%s", path.c_str());
    else ImGui::TextUnformatted(path.c_str());
    if (secondary) ImGui::PopFont();
}

static fs::path initialProjectPath;

class HubApp : public App {
    ImFont* headingFont = nullptr;
    projectHub::Snapshot project;
    Json preferences = Json::object();
    int zoomIndex = 2;
    static constexpr float zoomSteps[6] = {.8f, .9f, 1.f, 1.1f, 1.25f, 1.5f};
    float uiZoom() const { return zoomSteps[zoomIndex]; }
    // Large text (the AA button; not remembered): text 1.5x and frames 1.25x on top of the
    // zoom, for high-density screens. Readability first, so spacing gets tight.
    bool largeText = false;
    float frameZoom() const { return uiZoom() * (largeText ? 1.25f : 1.f); }
    float textZoom() const { return uiZoom() * (largeText ? 1.5f : 1.f); }
    void applyUiZoom() {
        auto& style = ImGui::GetStyle();
        static const ImGuiStyle baseStyle = style;
        style = baseStyle;
        gui2::mutableTheme().shape = gui2::draftingTheme(false, true).shape;
        gui2::applyTheme(style, theme());
        style.ScaleAllSizes(frameZoom());
        style.WindowBorderSize = 0;
        style.ChildBorderSize = style.FrameBorderSize = style.PopupBorderSize = 1;
        style.FontScaleMain = textZoom();
        auto& shape = gui2::mutableTheme().shape;
        shape.windowPadding.x *= frameZoom(); shape.windowPadding.y *= frameZoom();
        shape.cardPadding.x *= frameZoom(); shape.cardPadding.y *= frameZoom();
        shape.framePadding.x *= frameZoom(); shape.framePadding.y *= frameZoom();
        shape.itemSpacing.x *= frameZoom(); shape.itemSpacing.y *= frameZoom();
        shape.sectionGap *= frameZoom();
    }
    std::vector<std::string> recents;
    std::string root, details, status = text("hub.ready");
    bool home = true, mcp = true, failed = false, dialogOpen = false;
    std::string hubDiagnostic, lastStatus, lastMonitorStatus;
    bool hubWarning = false, lastFailed = false;
    bool adbAvailable = false;
    enum class Target { Native, Web, Android, Ios };
    Target activeTarget = Target::Native, lastTarget = Target::Native;
    bool lastWasBuild = false, lastBuildFailed = false;
    std::string completionMessage;
    double lastSeconds = 0;
    std::chrono::steady_clock::time_point operationStarted;
    std::optional<double> queueSince;
    bool monitor = false, followLatest = true, closing = false;
    bool healthOpen = true, healthManualDuringRun = false;
    // The first frame moves a Windows window that starts below the work area back inside.
    bool windowFitted = false;
    float graphHeight = 60.0f;
    std::shared_ptr<projectOps::RunMonitor> runMonitor;
    gui2::ProfilerPaneState profilerPaneState;
    std::string profilerExecutable;
    int monitorTab = 0;
    gui2::StructurePaneState structurePaneState;
    bool profilerSplit = false;
    unsigned observedProfileRevision = 0;
    unsigned observedClassGraphRevision = 0;
    projectOps::IncludeGraphMonitor includeGraphMonitor;
    std::uint64_t observedIncludeGraphRevision = 0;
    std::map<std::string, std::pair<double, double>> graphRanges;
    double copiedUntil = 0;
    std::chrono::steady_clock::time_point copiedDeadline{};
    ImVec2 copiedPosition;
    void copyText(const std::string& value) {
        ImGui::SetClipboardText(value.c_str());
        copiedPosition = ImGui::GetMousePos();
        copiedUntil = ImGui::GetTime() + 1;
        copiedDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
    }
    void copiedChip() {
        if (ImGui::GetTime() >= copiedUntil) return;
        const ImVec2 a(copiedPosition.x + 8, copiedPosition.y + 12);
        const auto size = ImGui::CalcTextSize(text("common.copied"));
        auto* draw = ImGui::GetForegroundDrawList();
        draw->AddRectFilled(a, ImVec2(a.x + size.x + 16, a.y + size.y + 8),
            ImGui::GetColorU32(theme().palette.accent), gui2::corner(6));
        draw->AddText(ImVec2(a.x + 8, a.y + 4), ImGui::GetColorU32(theme().palette.textOnAccent), text("common.copied"));
    }
    EventListener exitListener, redrawListener, visibilityListener, filesOpenedListener;
    using Clock = std::chrono::steady_clock;
    // Capture duration is independent of the profiler pane's trailing sample window.
    std::optional<Clock::time_point> profilingStarted;
    long long profilingSeconds = 0;
    void updateProfilingIndicator(Clock::time_point now) {
        const bool running = runMonitor && frameMonitor &&
            frameMonitor->state == projectOps::MonitorSnapshot::State::Connected &&
            !frameMonitor->profileLastRun && frameMonitor->profile.running.value_or(false);
        if (!running || runMonitor.get() != observedMonitor) profilingStarted.reset();
        if (running && !profilingStarted) profilingStarted = now;
        profilingSeconds = profilingStarted ? std::chrono::duration_cast<std::chrono::seconds>(now - *profilingStarted).count() : 0;
    }
    Clock::time_point lastDraw = Clock::now();
    Clock::time_point lastAnimation = Clock::now();
    // One precise (scheduler-thread) timer for the caret's next blink flip.
    uint64_t caretTimer = 0;
    // Where the project setup menu drops down (set by whichever anchor opened it).
    ImVec2 setupPopupPos;
    ImVec2 setupPopupPivot;
    Clock::time_point lastSecond = Clock::now();
    // Fires just after gui2::tooltipDelay once the mouse stops. redraw(2): ImGui sizes
    // a new tooltip in a hidden first frame and shows it in the second.
    uint64_t hoverTimer = 0;
    size_t observedLogRevision = 0;
    size_t progressRevision = 0, observedProgressRevision = 0;
    std::optional<double> observedSample;
    std::optional<projectOps::MonitorSnapshot::State> observedMonitorState;
    std::shared_ptr<const projectOps::MonitorSnapshot> frameMonitor;
    const projectOps::RunMonitor* observedMonitor = nullptr;
    bool textInputActive = false;
    using LayoutState = std::tuple<bool, bool, std::string, size_t, size_t, size_t, size_t, bool, bool>;
    std::optional<LayoutState> observedLayout;
    bool firstFrameShown = false;

    BuildOutputFilter::Progress buildProgress;
    projectOps::OperationPhase phase = projectOps::OperationPhase::Building;
    std::optional<std::chrono::steady_clock::time_point> runStarted;
    double runSeconds = 0;
    bool ranApp = false, forceDeclined = false;
    gui2::DownloadPrompt sdkPrompt;
    std::atomic<bool> sdkAcquiring{false};
    bool sdkCancelled = false;
    gui2::SdkProgress sdkProgress; // logMutex, just like buildProgress
    std::string consoleText;
    hubConsole::Selection consoleSelection;
    struct ConsoleLine { size_t begin, end, prefix, logical; int severity; };
    std::vector<ConsoleLine> consoleLines;
    size_t wrappedConsoleRevision = 0;
    float wrappedConsoleWidth = 0;
    size_t logRevision = 0, consoleRevision = 0;
    size_t consoleBytes = 0;
    bool consoleScrollbarDrag = false;
    bool consoleAway = false;  // scrolled off the bottom since Follow turned off
    ImVec2 consoleSize;
    std::mutex logMutex;
    std::string pendingEcho; // Partial output line not yet echoed to the terminal log (logMutex).
    std::unique_ptr<projectOps::CancelHandle> cancel;
    std::future<std::string> openLog;
    std::future<std::string> openingProject; // Editor / folder / terminal launch; CLIs such as `code` can block.
    Clock::time_point openStarted{}; // A launch returns at once, so a double click would open the editor twice.
    // Files to open in the IDE, one at a time off the UI thread (the editor CLI can take seconds).
    std::deque<std::pair<std::string, int>> pendingOpens;
    using SourceKey = std::tuple<int64_t, std::string, std::vector<std::string>>;
    struct SourceJob {
        std::future<gui2::SourceLocations> future;
        std::optional<gui2::SourceLocations> result;
    };
    std::map<SourceKey, SourceJob> sourceJobs;
    struct AddressLocations {
        std::mutex mutex;
        std::map<std::string, std::optional<std::pair<std::string, int>>> locations;
    };
    std::shared_ptr<AddressLocations> sourceAddresses = std::make_shared<AddressLocations>();
    int64_t sourcePid = 0;
    std::string sourceProject;

    std::future<std::string> openingFile;
    std::future<projectOps::Result> operation; // Join before releasing its handle/log state.
    std::string createdPath;
    bool duplicateOperation = false;
    // A failed Duplicate opens the partial copy: its reason and the operation's
    // log (CMake output) carry over instead of being cleared by the switch.
    struct SelectionDiagnostic { fs::path path; std::string reason; std::string log; };
    std::optional<SelectionDiagnostic> selectionDiagnostic;
    std::string inlineStatus;
    // After Pack: an Open link next to inlineStatus, and why revealing failed.
    bool packedLink = false;
    std::string packNote;
    void revealPack() {
        auto problem = projectHub::revealFolder(utf8ToPath(project.path) / "pack");
        if (!problem.empty()) log(problem);
        packNote = problem.empty() ? "" : text("export.reveal_failed");
    }
    bool graphicsUpdate = false, graphicsSdkWarning = false;
    std::string driftRevision, editorWarning;
    const bool androidHome = hasSetupEnvironment("ANDROID_HOME");
    const bool javaHome = hasSetupEnvironment("JAVA_HOME");
    std::vector<projectOps::AddonEntry> addons, beforeAdd;
    std::vector<projectOps::RegistryEntry> official, clones;
    projectOps::RegistryList registry;
    bool picker = false, focusSearch = false, addonOperation = false, addingAddon = false, showUnsupported = false;
    std::future<projectOps::Result> registryFuture;
    char addonSearch[256] = {};
    std::optional<projectOps::RegistryEntry> confirmation;
    std::string tagKey;
    std::optional<projectOps::AddonTagsResult> tagError;
    std::string tagErrorKey;
    std::map<std::string, projectOps::AddonTagsResult> tagCache;
    std::future<projectOps::AddonTagsResult> tagFuture;
    bool inlineOperation = false;
    bool versionInputOpen = false, focusVersionInput = false;
    char versionInput[256] = {};
    bool clearInlineLog = false;
    enum class Presentation { Monitor, Inline };
    struct ProjectLoad {
        fs::path path;
        projectHub::Snapshot selected;
        bool adb = false;
        std::vector<projectOps::AddonEntry> addons;
        std::vector<projectOps::RegistryEntry> official, clones;
        projectOps::RegistryList registry;
        std::string addonError, sourceError;
    };
    std::future<ProjectLoad> projectLoad;
    std::optional<fs::path> pendingSelect;
    fs::path loadingPath;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    Clock::time_point loadStarted{};
    bool openingShown = false;
    bool folderShift = false; // Shift as the Open folder button last showed it.
    bool loadingProject() const { return projectLoad.valid(); }
    // Off the UI thread, so a slow editor CLI does not stall the Hub. The result is
    // reported from update(). terminal: CMakeOnly opens a terminal instead of the folder.
    void openProjectAsync(IdeType ide, bool terminal) {
        if (openingProject.valid() || Clock::now() - openStarted < std::chrono::milliseconds(1500)) return;
        openStarted = Clock::now();
        const auto lifetime = alive;
        openingProject = detachedFuture("hub-open", [ide, terminal, path = project.path, lifetime, this] {
            std::string problem;
            try {
                problem = ide != IdeType::CMakeOnly || terminal ? IdeHelper::openInIde(ide, path)
                                                                : projectHub::revealFolder(utf8ToPath(path));
            } catch (const std::exception& e) { problem = e.what(); }
            runOnMainThread([lifetime, this] { if (lifetime->load()) redraw(2); });
            return problem;
        });
    }
    void launchSelect(const fs::path& path) {
        const auto framework = root;
        const auto lifetime = alive;
        loadStarted = Clock::now();
        openingShown = false;
        loadingPath = path;
        projectLoad = detachedFuture("hub-load", [path, framework, lifetime, this] {
            ProjectLoad result;
            result.path = path;
            try {
                result.selected = projectHub::inspect(path, framework);
                if (result.selected.error.empty()) {
                    result.adb = !projectOps::findAndroidAdb().empty();
                    const auto frameworkRoot = result.selected.root.empty() ? framework : result.selected.root;
                    try { result.addons = projectOps::listAddons(result.selected.path, frameworkRoot); }
                    catch (const std::exception& e) { result.addonError = e.what(); }
                    catch (...) { result.addonError = "Unknown error"; }
                    if (!frameworkRoot.empty()) {
                        try {
                            result.official = projectOps::officialAddons(frameworkRoot);
                            result.clones = projectOps::clonedAddons(frameworkRoot);
                        } catch (const std::exception& e) {
                            result.official.clear();
                            result.clones.clear();
                            result.sourceError = e.what();
                        } catch (...) {
                            result.official.clear();
                            result.clones.clear();
                            result.sourceError = "Unknown error";
                        }
                    }
                    result.registry = projectOps::readRegistryCache();
                }
            } catch (const std::exception& e) { result.selected.error = e.what(); }
            catch (...) { result.selected.error = "Unknown error"; }
            runOnMainThread([lifetime, this] { if (lifetime->load()) redraw(2); });
            return result;
        });
    }
    void reloadAddons() {
        try { addons = projectOps::listAddons(project.path, project.root.empty() ? root : project.root); }
        catch (const std::exception& e) { error(e.what()); }
    }
    void reloadAddonSources() {
        official.clear();
        clones.clear();
        const auto frameworkRoot = project.root.empty() ? root : project.root;
        if (frameworkRoot.empty()) return;
        try {
            official = projectOps::officialAddons(frameworkRoot);
            clones = projectOps::clonedAddons(frameworkRoot);
        } catch (const std::exception& e) {
            official.clear();
            clones.clear();
            log(e.what());
        }
    }
    void addonAction(std::function<projectOps::Result(const projectOps::UpdateInput&)> action) {
        if (loadingProject()) return;
        useFallback();
        auto input = updateInput();
        addonOperation = true;
        status = text("addons.updating");
        start([action, input] { return action(input); }, Presentation::Inline);
    }
    void versionAction(std::function<projectOps::Result(const projectOps::UpdateInput&)> action) {
        if (loadingProject()) return;
        useFallback();
        auto input = updateInput();
        addonOperation = true;
        status = text("project.updating");
        start([action, input] { return action(input); }, Presentation::Inline);
    }
    void chooseLocalFolder(const char* title, std::function<void(const std::string&)> action) {
        if (loadingProject()) return;
        dialogOpen = true;
        loadDialogAsync(title, "", {}, true, [this, action](const FileDialogResult& result) {
            dialogOpen = false;
            redraw();
            if (!result.success) return;
            action(pathToUtf8(result.filePath));
        });
    }


    bool busy() const { return operation.valid() || dialogOpen; }
    void log(const std::string& message, projectOps::MessageKind kind = projectOps::MessageKind::Log) {
        // Build output arrives in fragments (progress dots, "50", "%"). Echo it to the terminal
        // log one complete line at a time instead of one notice per fragment.
        const bool output = kind == projectOps::MessageKind::Output || kind == projectOps::MessageKind::ErrorOutput;
        std::vector<std::string> echo;
        {
            std::lock_guard<std::mutex> lock(logMutex);
            if (output) pendingEcho += message;
            else {
                if (!pendingEcho.empty()) pendingEcho += "\n";
                pendingEcho += message + "\n";
            }
            for (size_t end; (end = pendingEcho.find('\n')) != std::string::npos; pendingEcho.erase(0, end + 1)) {
                if (end > 0) {
                    auto line = pendingEcho.substr(0, end);
                    if (sdkAcquiring) {
                        const int percent = gui2::sdkDownloadPercent(line);
                        if (sdkProgress.update(line)) ++progressRevision;
                        if (percent >= 0) { sdkProgress.percent = percent; ++progressRevision; }
                    }
                    echo.push_back(std::move(line));
                }
            }
        }
        for (const auto& line : echo) logNotice("TrussC Hub") << line;
        std::lock_guard<std::mutex> lock(logMutex);
        if (clearInlineLog) {
            details.clear();
            clearInlineLog = false;
        }
        details += message;
        if (kind != projectOps::MessageKind::Output && kind != projectOps::MessageKind::ErrorOutput) details += "\n";
        trimLogFront(details, logMaxBytes, logKeepBytes);
        ++logRevision;
    }
    void refreshDrift() {
        driftRevision.clear();
        // The banner says this binary is older than the checkout it was built from, like the CLI's
        // note: compare against that checkout, not the saved default framework (another worktree
        // or version picked for new projects says nothing about this binary).
        const auto source = projectOps::detectTcRoot(getExecutablePath());
        if (source.empty()) return;
        if (trusscVersion::hasTrusscliSourceDrift(source, TRUSSCLI_VERSION, TRUSSCLI_SOURCE_ID)) {
            auto revision = trusscVersion::commitAt(utf8ToPath(source));
            if (revision != "unknown") driftRevision = revision;
        }
    }
    // Shared yellow banner for source drift and editor launch failures.
    bool warningBanner(const char* message, const char* id) {
        const auto pos = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float textWidth = (std::max)(1.0f, width - ImGui::GetTextLineHeight() - 40);
        const float height = ImGui::CalcTextSize(message, nullptr, false, textWidth).y + 16;
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(theme().palette.warningSoft), gui2::corner(10));
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(pos.x + 12, pos.y + 8), ImGui::GetColorU32(theme().palette.warningText), message, nullptr, textWidth);
        ImGui::SetCursorScreenPos(ImVec2(pos.x + width - ImGui::GetTextLineHeight() - 16, pos.y));
        ImGui::PushID(id);
        const bool dismissed = removeButton(ImGui::GetTextLineHeight() + 16);
        ImGui::PopID();
        ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + height));
        ImGui::Dummy(ImVec2(width, 0));
        if (!home)
            ImGui::SetCursorScreenPos({pos.x, pos.y + height + gui2::draftSpacing::cardGap});
        return dismissed;
    }
    void driftBanner() {
        if (!editorWarning.empty()) {
            if (warningBanner(editorWarning.c_str(), "editor-dismiss")) editorWarning.clear();
            return;
        }
        if (monitor || driftRevision.empty()) return;
        if (preferences.contains("dismissedDrift") && preferences["dismissedDrift"].is_string() && preferences["dismissedDrift"] == driftRevision) return;
        if (warningBanner(text("setup.drift"), "drift-dismiss")) {
            preferences["dismissedDrift"] = driftRevision;
            savePreferences();
        }
    }
    // Consume only on the main thread. No persisted dismissal: each failure
    // replaces the message, including another attempt with the same error.
    void editorOpenFailed(const std::string& problem) {
        editorWarning = problem;
        log(problem);
        openStarted = {};
    }
    void savePreferences() {
        try {
            if (buildJobs() == 0) preferences.erase("buildJobs");
            preferences["uiZoom"] = uiZoom();
            preferences["structureShowFramework"] = structurePaneState.showFramework;
            preferences["structureAllLinks"] = structurePaneState.allLinks;
            // The monitor tab is kept for the session only: the Hub always starts on CONSOLE.
            preferences.erase("monitorTab");
            preferences.erase("profilerTab");
            preferences["profilerSplit"] = profilerSplit;
            preferences["recents"] = recents;
            // Older builds saved a light/dark choice; the Hub has one look now.
            preferences.erase("appearance");
            preferences["framework"] = root;
            // Older builds saved a per-project HEALTH state; it is no longer used.
            preferences.erase("healthOpen");
            auto path = projectHub::preferencesPath();
            fs::create_directories(path.parent_path());
            writeGeneratedFile(path, preferences.dump(2));
        } catch (const std::exception& e) { log(e.what()); }
    }
    // `logged` replaces `message` in the console when it differs (the closing line of a failed build).
    void error(const std::string& message, const std::string& logged = {}) {
        updateAdvice = {};
        log(logged.empty() ? message : logged);
        failed = true;
        status = text("monitor.failed");
        if (!monitor) { hubDiagnostic = message; hubWarning = false; }
    }
    void select(const fs::path& path) {
        if (loadingProject()) {
            // Latest request wins; selecting the folder already loading drops any queued one.
            if (path == loadingPath) pendingSelect.reset();
            else pendingSelect = path;
            return;
        }
        if (busy()) { log(text("project.busy")); return; }
        launchSelect(path);
    }
    void applyProjectLoad(ProjectLoad result) {
        auto& selected = result.selected;
        if (!selected.error.empty()) { error(pathToUtf8(result.path) + "\n" + selected.error); return; }
        if (project.path != selected.path) {
            lastStatus.clear();
            lastMonitorStatus.clear();
            lastFailed = false;
            lastSeconds = 0;
            runMonitor.reset();
            const bool showFramework = structurePaneState.showFramework;
            const bool allLinks = structurePaneState.allLinks;
            const int classLinks = structurePaneState.classLinks;
            const bool classLinksUserPicked = structurePaneState.classLinksUserPicked;
            const bool classLinksDefaultDecided = structurePaneState.classLinksDefaultDecided;
            structurePaneState = {};
            structurePaneState.classLinks = classLinks;
            structurePaneState.classLinksUserPicked = classLinksUserPicked;
            structurePaneState.classLinksDefaultDecided = classLinksDefaultDecided;
            structurePaneState.showFramework = showFramework;
            structurePaneState.allLinks = allLinks;
            profilerExecutable.clear();
            graphRanges.clear();
            failureMessage.clear();
            diagnostic.clear();
            diagnosticSource.clear();
            ranApp = false;
            runSeconds = 0;
            runStarted.reset();
            buildOnlyResult = false;
            std::lock_guard<std::mutex> lock(logMutex);
            buildProgress = {};
            details.clear();
            clearInlineLog = false;
            ++logRevision;
        }
        project = std::move(selected);
        const auto classProjectDir = utf8ToPath(project.path);
#if defined(__APPLE__)
        const auto classPreset = "macos";
#elif defined(_WIN32)
        const auto classPreset = "windows";
#else
        const auto classPreset = "linux";
#endif
        includeGraphMonitor.buildFinished(classProjectDir, classProjectDir / ProjectGenerator::buildDirForPreset(classPreset),
            sanitizeProjectName(classProjectDir.filename().string()));
        inlineStatus.clear();
        packedLink = false;
        adbAvailable = result.adb;
        picker = false;
        versionInputOpen = false;
        confirmation.reset();
        if (result.addonError.empty()) addons = std::move(result.addons);
        else error(result.addonError);
        official = std::move(result.official);
        clones = std::move(result.clones);
        if (!result.sourceError.empty()) log(result.sourceError);
        registry = std::move(result.registry);
        for (const auto& message : project.diagnostics) log(message);
        hubDiagnostic.clear();
        for (const auto& message : project.diagnostics) {
            if (!hubDiagnostic.empty()) hubDiagnostic += "\n";
            hubDiagnostic += message;
        }
        hubWarning = true;
        if (selectionDiagnostic && selectionDiagnostic->path == result.path) {
            if (!hubDiagnostic.empty()) hubDiagnostic += "\n";
            hubDiagnostic += selectionDiagnostic->reason;
            {
                std::lock_guard<std::mutex> lock(logMutex);
                details = selectionDiagnostic->log + details;
                ++logRevision;
            }
            // The captured log already ends with the reason: error() logged it.
            hubWarning = false;
        }
        selectionDiagnostic.reset();
        mcp = true;
        if (preferences.contains("monitor") && preferences["monitor"].is_object()) {
            auto saved = preferences["monitor"].find(project.path);
            if (saved != preferences["monitor"].end() && saved->is_boolean()) mcp = saved->get<bool>();
        }
        healthOpen = defaultHealthOpen();
        recents.erase(std::remove(recents.begin(), recents.end(), project.path), recents.end());
        recents.insert(recents.begin(), project.path);
        if (recents.size() > 20) recents.resize(20);
        home = false;
        monitor = false;
        failed = false;
        updateAdvice = {};
        status = text("hub.ready");
        savePreferences();
    }
    void pick(bool framework) {
        dialogOpen = true;
        loadDialogAsync(text(framework ? "home.choose_root" : "home.open"), "", {}, true,
            [this, framework](const FileDialogResult& result) {
                dialogOpen = false;
                redraw();
                if (!result.success) return;
                if (framework) {
                    if (!projectHub::usableFramework(result.filePath)) { error(text("home.root_missing")); return; }
                    hubDiagnostic.clear();
                    root = pathToUtf8(result.filePath);
                    refreshDrift();
                    savePreferences();
                } else select(result.filePath);
            });
    }
    void newProject() {
        if (loadingProject()) return;
        try {
            if (!projectHub::usableFramework(utf8ToPath(root))) { error(text("home.root_missing")); return; }
            auto directory = projectHub::documentsDirectory() / "trussc-projects";
            if (preferences.contains("projectParent") && preferences["projectParent"].is_string()) {
                auto saved = utf8ToPath(preferences["projectParent"].get<std::string>());
                if (fs::is_directory(saved)) directory = saved;
            }
            const bool checkout = projectHub::defaultIsFramework(directory);
            if (checkout) log(text("home.framework_folder"));
            else fs::create_directories(directory);
            dialogOpen = true;
            saveDialogAsync(text("home.new"), checkout ? text("home.framework_folder") : "",
                directory, text("home.default_name"), [this](const FileDialogResult& result) {
                    dialogOpen = false;
                    redraw();
                    if (!result.success) return;
                    createdPath = pathToUtf8(result.filePath);
                    ProjectSettings settings;
                    settings.tcRoot = root;
                    if (preferences.contains("setup") && preferences["setup"].is_object()) {
                        const auto& saved = preferences["setup"];
                        if (saved.contains("ide") && saved["ide"].is_string()) IdeHelper::parseIdeId(saved["ide"].get<std::string>(), settings.ideType);
                        if (saved.contains("web") && saved["web"].is_boolean()) settings.generateWebBuild = saved["web"].get<bool>();
                        if (saved.contains("android") && saved["android"].is_boolean()) settings.generateAndroidBuild = saved["android"].get<bool>();
                        if (saved.contains("ios") && saved["ios"].is_boolean()) settings.generateIosBuild = saved["ios"].get<bool>();
                        if (saved.contains("webBackend") && saved["webBackend"].is_number_integer()) settings.webBackend = saved["webBackend"].get<int>();
                        if (saved.contains("graphics") && saved["graphics"].is_string()) settings.graphics = saved["graphics"].get<std::string>();
                    }
                    status = text("home.creating");
                    start([this, path = result.filePath, settings] {
                        return projectHub::create(path, settings, callback());
                    });
                });
        } catch (const std::exception& e) { error(e.what()); }
    }
    void duplicateProject() {
        if (busy() || loadingProject()) return;
        try {
            const auto source = utf8ToPath(project.path);
            const auto directory = source.parent_path();
            const auto base = project.name + "-copy";
            auto name = base;
            for (int suffix = 2; fs::exists(directory / utf8ToPath(name)); ++suffix) {
                name = base + std::to_string(suffix);
            }
            dialogOpen = true;
            saveDialogAsync(text("project.duplicate_title"), "", directory, name,
                [this, source](const FileDialogResult& result) {
                    dialogOpen = false;
                    redraw();
                    if (!result.success) return;
                    useFallback();
                    projectOps::CopyInput input;
                    input.sourcePath = pathToUtf8(source);
                    input.destinationPath = pathToUtf8(result.filePath);
                    input.executablePath = getExecutablePath();
                    input.keepSettings = true;
                    duplicateOperation = true;
                    monitor = false;
                    createdPath = fs::exists(result.filePath) ? std::string{} : input.destinationPath;
                    status = text("project.duplicating");
                    cancel = std::make_unique<projectOps::CancelHandle>();
                    start([this, input] { return projectOps::copyProject(input, callback(), cancel.get()); }, Presentation::Inline);
                });
        } catch (const std::exception& e) { error(e.what()); }
    }
    projectOps::LogCallback callback() {
        return [this](const std::string& message, projectOps::MessageKind kind) { log(message, kind); };
    }
    void start(std::function<projectOps::Result()> action, Presentation presentation = Presentation::Monitor) {
        if (loadingProject()) return;
        redraw();
        inlineOperation = presentation == Presentation::Inline;
        inlineStatus.clear();
        packedLink = false;
        failed = false;
        updateAdvice = {};
        forceDeclined = false;
        sdkPrompt.reset();
        sdkAcquiring = false;
        sdkCancelled = false;
        hubDiagnostic.clear();
        operationStarted = std::chrono::steady_clock::now();
        queueSince.reset();
        if (!inlineOperation) {
            failureMessage.clear();
            diagnostic.clear();
            diagnosticSource.clear();
            monitor = true;
            home = false;
            followLatest = true;
            consoleBytes = 0;
            consoleScrollbarDrag = false;
            consoleAway = false;
            {
                std::lock_guard<std::mutex> lock(logMutex);
                details.clear();
                ++logRevision;
                buildProgress = {};
                sdkProgress = {};
                phase = projectOps::OperationPhase::Building;
                runStarted.reset();
                runSeconds = 0;
                ranApp = false;
            }
        } else {
            std::lock_guard<std::mutex> lock(logMutex);
            clearInlineLog = true;
        }
        const auto lifetime = alive;
        operation = std::async(std::launch::async, [action, lifetime, this] {
            setCurrentThreadName("hub-operation");
            projectOps::Result result;
            try { result = action(); }
            catch (const std::exception& e) { result.failureReason = e.what(); }
            // The Hub is event-driven: wake it so the finished state shows without a pointer move.
            runOnMainThread([lifetime, this] { if (lifetime->load()) redraw(2); });
            return result;
        });
    }
    projectOps::UpdateInput updateInput() {
        projectOps::UpdateInput input;
        input.projectPath = project.path;
        input.executablePath = getExecutablePath();
        // Fallback is detection context, never an implicit use-local write.
        input.fetchVersion = false;
        return input;
    }
    int buildJobs() const {
        const auto saved = preferences.find("buildJobs");
        if (saved == preferences.end() || !saved->is_number_integer() || *saved < 1 || *saved > 256) return 0;
        return saved->get<int>();
    }
    void setBuildJobs(int jobs) {
        if (jobs > 0 && jobs <= 256) preferences["buildJobs"] = jobs;
        else preferences.erase("buildJobs");
        savePreferences();
    }
    projectOps::BuildInput buildInput() {
        projectOps::BuildInput input;
        input.update = updateInput();
        input.jobs = buildJobs();
        return input;
    }
    void useFallback() {
        if (!projectHub::usableFramework(utf8ToPath(root))) return;
        const char* current = std::getenv("TRUSSC_DIR");
        if (current && root == current) return;
#ifdef _WIN32
        _putenv_s("TRUSSC_DIR", root.c_str());
#else
        setenv("TRUSSC_DIR", root.c_str(), 1);
#endif
    }
    void run(bool buildOnly, Target target = Target::Native) {
        if (loadingProject()) return;
        // Build and run output is what matters next: show CONSOLE (#1854 follow-up).
        monitorTab = 0;
        activeTarget = target;
        profilerExecutable = sanitizeProjectName(fs::canonical(utf8ToPath(project.path)).filename().string());
        completionMessage.clear();
        healthManualDuringRun = false;
        useFallback();
        projectOps::RunInput input;
        input.build = buildInput();
        input.build.mcp = target == Target::Native && mcp;
        if (target == Target::Web) input.target = projectOps::RunTarget::Web;
        if (target == Target::Android) input.target = projectOps::RunTarget::Android;
        if (target == Target::Ios) input.build.targetPreset = "ios";
        if (target == Target::Native && mcp && !buildOnly) {
            if (!runMonitor) runMonitor = std::make_shared<projectOps::RunMonitor>();
        } else runMonitor.reset();
        graphRanges.clear();
        input.monitor = runMonitor;
        if (target == Target::Native) {
#if defined(__APPLE__)
            const auto preset = "macos";
#elif defined(_WIN32)
            const auto preset = "windows";
#else
            const auto preset = "linux";
#endif
            const auto projectDir = utf8ToPath(project.path);
            const auto buildDir = projectDir / ProjectGenerator::buildDirForPreset(preset);
            const auto appTarget = profilerExecutable;
            input.build.finished = [this, projectDir, buildDir, appTarget] {
                includeGraphMonitor.buildFinished(projectDir, buildDir, appTarget);
            };
        }
        input.build.progress = [this](const BuildOutputFilter::Progress& progress) {
            std::lock_guard<std::mutex> lock(logMutex);
            buildProgress = progress;
            ++progressRevision;
        };
        input.build.phase = [this](projectOps::OperationPhase next) {
            sdkAcquiring = false;
            std::lock_guard<std::mutex> lock(logMutex);
            phase = next;
            ++progressRevision;
            if (next == projectOps::OperationPhase::Running) {
                runStarted = std::chrono::steady_clock::now();
                ranApp = true;
            }
        };
        input.build.confirmFetch = [this](const std::vector<std::string>& missing) {
            for (const auto& spec : missing) log(spec);
            return false;
        };
        input.build.confirmSdkDownload = [this](const emscriptenSdk::DownloadInfo& info) {
            { std::lock_guard<std::mutex> lock(logMutex); sdkProgress.count = info.archiveCount; }
            const bool approved = sdkPrompt.request(info);
            sdkAcquiring = approved;
            if (!approved) cancel->requestStop();
            return approved;
        };
        cancel = std::make_unique<projectOps::CancelHandle>();
        input.build.cancel = cancel.get();
        status = text("monitor.building");
        start([this, input, buildOnly] {
            auto result = buildOnly ? projectOps::build(input.build, callback()) :
                projectOps::run(input, callback(), cancel.get());
            return result;
        });
        buildOnlyResult = buildOnly;
    }
    projectOps::UpdateAdvice updateAdvice;
    bool buildOnlyResult = false;
    void shortcutTooltip(const char* kind) {
        if (!ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled | ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay)) return;
        const bool mac = ImGui::GetIO().ConfigMacOSXBehaviors;
        const std::string id = kind;
        // A label (empty = the hovered button itself) and its alternative shortcuts.
        struct Shortcut { const char* label; std::vector<const char*> keys; };
        std::vector<Shortcut> shortcuts;
        if (id == "open") shortcuts = {{"", {mac ? "⌘O" : "Ctrl+O"}}};
        else if (id == "new") shortcuts = {{"", {mac ? "⌘N" : "Ctrl+N"}}};
        else if (id == "run") shortcuts = {{"Run", {mac ? "⌘R" : "Ctrl+R", "F5"}}, {"Build", {mac ? "⇧⌘R" : "Ctrl+Shift+R"}}};
        else shortcuts = {{"", mac ? std::vector<const char*>{"⌘.", "⇧F5"} : std::vector<const char*>{"Shift+F5"}}};
        if (id == "run" || id == "stop") shortcuts.push_back({text("profiler.toggle"), {mac ? "⌘I" : "Ctrl+I"}});
        float labelWidth = 0;
        for (const auto& shortcut : shortcuts) labelWidth = (std::max)(labelWidth, tipTextWidth(shortcut.label));
        // Labels dim, keys in the primary color 12 px right of them; alternatives 8 px apart.
        std::vector<TipRow> rows;
        for (const auto& shortcut : shortcuts) {
            TipRow row;
            float x = 0;
            if (labelWidth > 0) {
                row.push_back({shortcut.label, 0, true});
                x = labelWidth + 12;
            }
            for (const char* keys : shortcut.keys) {
                row.push_back({keys, x});
                x += tipTextWidth(keys) + 8;
            }
            rows.push_back(std::move(row));
        }
        tooltipRows(rows);
    }
    void shortcuts() {
        const auto zoomFlags = ImGuiInputFlags_RouteGlobal;
        int nextZoom = zoomIndex;
        if (ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_Equal, zoomFlags) ||
            ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiMod_Shift | ImGuiKey_Equal, zoomFlags) ||
            ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_KeypadAdd, zoomFlags)) ++nextZoom;
        if (ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_Minus, zoomFlags) ||
            ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_KeypadSubtract, zoomFlags)) --nextZoom;
        if (ImGui::Shortcut(ImGuiMod_Shortcut | ImGuiKey_0, zoomFlags)) nextZoom = 2;
        nextZoom = (std::clamp)(nextZoom, 0, 5);
        if (nextZoom != zoomIndex) {
            zoomIndex = nextZoom;
            applyUiZoom();
            savePreferences();
            redraw(3);
        }
        auto* state = ImGui::GetInputTextState(ImGui::GetActiveID());
        if (dialogOpen || (state && !(state->Flags & ImGuiInputTextFlags_ReadOnly))) return;
        const auto flags = ImGuiInputFlags_RouteGlobal;
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_O, flags) && !busy()) pick(false);
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_N, flags) && !busy()) newProject();
        const bool build = ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_R, flags);
        const bool startRun = ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_R, flags) || ImGui::Shortcut(ImGuiKey_F5, flags);
        const bool stopKey = ImGui::Shortcut(ImGuiMod_Shift | ImGuiKey_F5, flags) ||
            (ImGui::GetIO().ConfigMacOSXBehaviors && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Period, flags));
        if (!busy() && !home && !project.path.empty() && (build || startRun)) run(build);
        if (operation.valid() && stopKey) stop();
        if (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_I, flags) && monitor && operation.valid())
            gui2::toggleProfiler(profilerPaneState, runMonitor.get(), frameMonitor.get(), activeTarget == Target::Native && !buildOnlyResult);
    }
    void hubMessage() {
        if (openingShown && loadingProject()) ImGui::TextDisabled("%s", text("hub.opening"));
        if (hubDiagnostic.empty()) return;
        const auto& color = hubWarning ? theme().palette.warning : theme().palette.failure;
        const ImVec2 padding(12, 7);
        // The dismiss "x" sits right of the banner's first line, not on a line of its own.
        const float dismissSize = ImGui::GetTextLineHeight() + 4;
        const float dismissGap = 4;
        const float width = ImGui::GetContentRegionAvail().x - dismissSize - dismissGap - padding.x - ImGui::GetStyle().ScrollbarSize;
        const float height = (std::min)(5, (std::max)(1, inputTextLines(hubDiagnostic, width))) * ImGui::GetTextLineHeight() + padding.y * 2;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, theme().shape.insetRounding);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, hubWarning ? theme().palette.warningSoft : theme().palette.failureSoft);
        ImGui::PushStyleColor(ImGuiCol_Border, color);
        auto* child = readOnlyText("##hub-diagnostic", hubDiagnostic, ImVec2(-(dismissSize + dismissGap), height));
        if (child) {
            const auto p = child->Pos;
            child->DrawList->AddRectFilled(ImVec2(p.x + 3, p.y + theme().shape.insetRounding),
                ImVec2(p.x + 7, p.y + height - theme().shape.insetRounding), ImGui::GetColorU32(color), gui2::corner(2));
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        ImGui::SameLine(0, dismissGap);
        ImGui::PushID("##dismiss-diagnostic");
        const bool dismiss = removeButton(dismissSize);
        if (ImGui::IsItemHovered()) tooltip(text("hub.dismiss"));
        ImGui::PopID();
        if (dismiss) {
            hubDiagnostic.clear();
            return;
        }
        if (!hubWarning) {
            ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.accentText);
            if (logButton(theme().shape.captionScale)) monitor = true;
            ImGui::PopStyleColor();
        }
        if (updateAdvice && !monitor) recovery();
    }
    void card(bool headerOnly = false, bool skipHeader = false) {
        if (!skipHeader) {
        // One header row on every screen: the icon buttons sit rowTop below the window top,
        // and the body frame's line sits rowTop below them.
        const float rowTop = gui2::draftSpacing::outer * frameZoom();
        gui2::pushMono(gui2::buttonScale, true);
        const float rowHeight = ImGui::GetFrameHeight();
        ImGui::PopFont();
        const float frameTop = std::ceil(rowTop + rowHeight + rowTop - gui2::captionOffset());
        ImGui::SetCursorPosY(rowTop + (rowHeight - ImGui::GetTextLineHeight()) * .5f);
        // The window title already says TrussC Hub; the header names the screen only.
        ImGui::TextColored(theme().palette.accentText, "%s", text(home ? "nav.home" : monitor ? "nav.monitor" : "nav.hub"));
        const auto textSizeToggle = [&](float iconSize) {
            if (textSizeButton(iconSize, largeText)) {
                largeText = !largeText;
                applyUiZoom();
                redraw(3);
            }
        };
        if (home) {
            ImGui::SameLine(ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - rowHeight);
            ImGui::SetCursorPosY(rowTop);
            textSizeToggle(rowHeight);
            ImGui::SetCursorPosY(frameTop);
        }
        if (!home) {
            const float iconSize = rowHeight;
            const bool wide = ImGui::GetWindowWidth() >= monitorSplitWidth * frameZoom();
            const float buttonX = ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x - 3 * iconSize - 2 * ImGui::GetStyle().ItemSpacing.x;
            if (monitor) {
                const float gap = ImGui::CalcTextSize(" ").x;
                const float available = ImGui::GetWindowPos().x + buttonX - ImGui::GetItemRectMax().x - gap - ImGui::GetStyle().ItemSpacing.x;
                const std::string name = std::string(text("monitor.project")) + project.name;
                const bool wrapProject = ImGui::CalcTextSize(name.c_str()).x > available;
                if (wrapProject && available > 0) {
                    const ImVec2 start(ImGui::GetItemRectMax().x + gap, ImGui::GetItemRectMin().y);
                    ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.textDim);
                    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), start,
                        {start.x + available, start.y + ImGui::GetTextLineHeight()}, start.x + available,
                        name.c_str(), nullptr, nullptr);
                    ImGui::PopStyleColor();
                }
                if (!wrapProject) {
                    ImGui::SameLine(0, gap);
                    ImGui::TextColored(theme().palette.textDim, "%s", name.c_str());
                }
            }
            ImGui::SameLine(buttonX);
            ImGui::SetCursorPosY(rowTop);
            textSizeToggle(iconSize);
            ImGui::SameLine();
            ImGui::SetCursorPosY(rowTop);
            if (layoutButton(iconSize, wide))
                if (auto* window = getWindow()) window->setSize(wide ? int(400 * uiZoom() * (largeText ? 1.25f : 1.f)) : (std::max)(window->getWidth(), int(960 * frameZoom())), window->getHeight());
            ImGui::SameLine();
            ImGui::SetCursorPosY(rowTop); // SameLine would reuse the breadcrumb's text offset.
            const bool monitorDisabled = !monitor && !operation.valid() && lastStatus.empty();
            ImGui::BeginDisabled(monitorDisabled);
            const char* navLabel = monitor ? "monitor.back" : "nav.monitor_short";
            if (navIconButton(navLabel, iconSize, !monitor)) {
                if (monitor) { monitor = false; home = project.path.empty(); }
                else {
                    if (!operation.valid()) { status = lastMonitorStatus; failed = lastFailed; }
                    monitor = true;
                }
            }
            ImGui::EndDisabled();
            if (monitorDisabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                tooltip((std::string(text(navLabel)) + "\n" + text("nav.monitor_tip")).c_str());
            ImGui::SetCursorPosY(frameTop);
        }
        driftBanner();
        if (monitor) return;
        }
        if (headerOnly || project.path.empty()) return;
        beginCard("##project");
        // The project name is the card's title; no "Project:" prefix (the header
        // already names the screen).
        ImGui::PushFont(headingFont, ImGui::GetStyle().FontSizeBase * theme().shape.titleScale);
        wrapped(project.name);
        ImGui::PopFont();
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
        const std::string shownPath = homeShortened(project.path);
        std::string path = shownPath;
        const float pathWidth = ImGui::GetContentRegionAvail().x - 12;
        while (path.size() > 8 && ImGui::CalcTextSize(path.c_str()).x > pathWidth) path.erase(path.size() / 2, 1);
        if (path != shownPath && path.size() > 3) path.replace(path.size() / 2 - 1, 3, "...");
        const auto pathPos = ImGui::GetCursorScreenPos();
        const auto pathSize = ImGui::CalcTextSize(path.c_str());
        if (ImGui::InvisibleButton("##project-path", ImVec2(pathSize.x + 12, pathSize.y + 4))) copyText(project.path);
        const bool pathHover = ImGui::IsItemHovered();
        if (pathHover) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            tooltip(shownPath.c_str());
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(pathPos.x - 6, pathPos.y), ImVec2(pathPos.x + pathSize.x + 6, pathPos.y + pathSize.y + 4), ImGui::GetColorU32(theme().palette.inset), theme().shape.insetRounding);
        }
        ImGui::GetWindowDrawList()->AddText(ImVec2(pathPos.x, pathPos.y + 2), ImGui::GetColorU32(pathHover ? theme().palette.text : theme().palette.textDim), path.c_str());
        ImGui::PopFont();
        const float rowRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const auto nextControl = [&](float width) {
            if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= rowRight) ImGui::SameLine();
        };
        ImGui::BeginDisabled(busy() || loadingProject());
        // Same tight 6 px gap as the Edit / Open folder / Pack row.
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * frameZoom(), theme().shape.itemSpacing.y));
        if (button("project.new_short")) newProject();
        shortcutTooltip("new");
        nextControl(secondaryWidth("project.choose_short"));
        if (button("project.choose_short")) home = true;
        shortcutTooltip("open");
        nextControl(secondaryWidth("project.duplicate"));
        if (button("project.duplicate")) duplicateProject();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(text("project.duplicate_tip"));
        ImGui::PopStyleVar();
        ImGui::EndDisabled();
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .8f);
        if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + ImGui::CalcTextSize(text("project.or_drop")).x <= rowRight) {
            ImGui::SameLine();
            const char* hint = text("project.or_drop");
            const float height = ImGui::GetItemRectSize().y;
            const auto pos = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddText({pos.x, pos.y + (height - ImGui::GetTextLineHeight()) * .5f},
                ImGui::GetColorU32(theme().palette.textDim), hint);
            ImGui::Dummy({ImGui::CalcTextSize(hint).x, height});
        }
        ImGui::PopFont();
        if (inlineOperation && operation.valid() && duplicateOperation) inlineProgress();
        // "TrussC · <label> (<source>)": the default framework, a pinned version or a local checkout.
        const std::string trusscLabel = std::string(text("app.title")) + " · ";
        std::string summary;
        if (!project.localRoot.empty()) summary = trusscLabel + homeShortened(project.localRoot) + text("project.source_local");
        else if (!project.pin.empty()) summary = trusscLabel + project.pin + text("project.source_pinned");
        else {
            summary = trusscLabel + (project.root.empty() ? std::string(text("project.source_default_name")) : homeShortened(project.root) + text("project.source_default"));
            if (!project.commit.empty()) summary += " · " + project.commit.substr(0, 7);
        }
        const std::string fullSummary = summary;
        // Room for the version menu's triangle after the text.
        const float arrowSize = ImGui::GetStyle().FontSizeBase * theme().shape.captionScale * .6f;
        const float arrowGap = 5;
        const float summaryWidth = pathWidth - arrowSize - arrowGap;
        while (summary.size() > 8 && ImGui::CalcTextSize(summary.c_str()).x > summaryWidth) summary.erase(summary.size() / 2, 1);
        if (summary != fullSummary && summary.size() > 3) summary.replace(summary.size() / 2 - 1, 3, "...");
        const auto captionStart = ImGui::GetCursorScreenPos();
        ImGui::BeginGroup();
        captionText(summary);
        ImGui::EndGroup();
        const auto textSize = ImGui::GetItemRectSize();
        const ImVec2 captionSize(textSize.x + arrowGap + arrowSize, textSize.y);
        ImGui::SetCursorScreenPos(captionStart);
        const bool versionClick = ImGui::InvisibleButton("##trussc-version-menu", captionSize);
        {
            // A small down triangle, so the click-to-open menu is discoverable.
            const float cx = captionStart.x + textSize.x + arrowGap + arrowSize * .5f, cy = captionStart.y + textSize.y * .5f;
            ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx - arrowSize * .5f, cy - arrowSize * .3f), ImVec2(cx + arrowSize * .5f, cy - arrowSize * .3f),
                ImVec2(cx, cy + arrowSize * .3f), ImGui::GetColorU32(ImGuiCol_TextDisabled));
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::GetWindowDrawList()->AddLine(ImVec2(captionStart.x, captionStart.y + captionSize.y), ImVec2(captionStart.x + textSize.x, captionStart.y + captionSize.y), ImGui::GetColorU32(theme().palette.textDim));
        }
        if (versionClick) ImGui::OpenPopup("##version-popup");
        if (beginCompactContextMenu("##version-popup")) {
            ImGui::BeginDisabled(busy());
            // A local checkout overrides any version: pinning applies once it is cleared.
            const bool local = !project.localRoot.empty();
            if (!local && project.pin.empty() && !project.commit.empty() && ImGui::MenuItem((std::string(text("project.pin_current")) + project.commit.substr(0, 7) + ")").c_str())) {
                auto commit = project.commit;
                versionAction([this, commit](const auto& input) { return projectOps::use({input, commit, false}, callback()); });
            }
            if (!local && ImGui::MenuItem(project.pin.empty() ? text("project.use_version") : (std::string(text("project.use_version")) + " (" + project.pin + ")").c_str(), nullptr, !local && !project.pin.empty())) {
                versionInputOpen = true;
                focusVersionInput = true;
                versionInput[0] = '\0';
            }
            if (ImGui::MenuItem(text("project.use_local"), nullptr, local)) {
                chooseLocalFolder(text("project.use_local_title"), [this](const std::string& path) {
                    versionAction([this, path](const auto& input) { return projectOps::useLocal({input, path, false}, callback()); });
                });
            }
            if (ImGui::MenuItem(text("project.follow_installed"), nullptr, project.pin.empty() && !local)) {
                const bool pinned = !project.pin.empty();
                const bool local = !project.localRoot.empty();
                // Clear both in one operation: a local checkout would keep
                // overriding an unpinned project otherwise.
                versionAction([this, pinned, local](const auto& input) {
                    projectOps::Result result;
                    result.success = true;
                    result.exitCode = 0;
                    if (local) result = projectOps::useLocal({input, "", true}, callback());
                    if (result.success && pinned) result = projectOps::use({input, "", true}, callback());
                    return result;
                });
            }
            ImGui::Separator();
            if (ImGui::MenuItem(text("addons.open_folder"))) {
                auto problem = projectHub::revealFolder(utf8ToPath(project.root.empty() ? root : project.root));
                if (!problem.empty()) error(problem);
            }
            ImGui::EndDisabled();
            endCompactContextMenu(true);
        }
        if (versionInputOpen) {
            ImGui::BeginDisabled(busy());
            if (focusVersionInput) {
                ImGui::SetKeyboardFocusHere();
                focusVersionInput = false;
            }
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##trussc-version", text("project.version_hint"), versionInput, sizeof(versionInput));
            ImGui::BeginDisabled(std::string(versionInput).find_first_not_of(" \t\r\n") == std::string::npos);
            if (button("project.use")) {
                std::string spec = versionInput;
                versionInputOpen = false;
                versionAction([this, spec](const auto& input) { return projectOps::use({input, spec, false}, callback()); });
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (button("project.cancel")) versionInputOpen = false;
            ImGui::EndDisabled();
        }
        if (!project.missing.empty()) {
            label("advanced.cache");
            ImGui::SameLine();
            gui2::warningBadge(text("advanced.missing"));
        }
        endCard();
    }
    void homeView() {
        ImGui::BeginDisabled(busy());
        // Height from the content: the logo's apex gets a little less room than the
        // buttons below, which reads as the same margin.
        const bool narrowDrop = ImGui::GetContentRegionAvail().x < 550;
        // The card's padding grows with the zoom; the fixed spacing constant does not.
        const float dropTop = theme().shape.cardPadding.y;
        const float dropBottom = dropTop;
        const float logoGap = 10;
        const float logoExtra = gui2::logoHeight(96) + logoGap;
        const float lineHeight = ImGui::GetTextLineHeight();
        const float spacing = ImGui::GetStyle().ItemSpacing.y;
        // primaryButton: its own font plus 8 px padding above and below.
        gui2::pushMono(gui2::buttonScale, true);
        const float buttonHeight = ImGui::GetFontSize() + 16;
        ImGui::PopFont();
        const float dropContent = logoExtra + lineHeight + spacing + buttonHeight + (narrowDrop ? spacing + buttonHeight : 0);
        beginCard("##drop", dropTop + dropContent + dropBottom);
        const auto origin = ImGui::GetWindowPos();
        const auto size = ImGui::GetWindowSize();
        auto* draw = ImGui::GetWindowDrawList();
        gui2::drawLogo(draw, ImVec2(origin.x + (size.x - 96) * .5f, origin.y + dropTop), 96,
            ImGui::GetColorU32(theme().palette.text));
        ImGui::SetCursorPosY(dropTop + logoExtra);
        ImGui::SetCursorPosX((std::max)(0.0f, (size.x - ImGui::CalcTextSize(text("project.drop")).x) / 2));
        label("project.drop");
        // Measure in the buttons' font, then pop it: pushMono scales the current size,
        // so primaryButton inside it would shrink the labels a second time.
        gui2::pushMono(gui2::buttonScale, true);
        // Both buttons take the wider label's width, so they line up when stacked.
        const float buttonWidth = (std::max)(ImGui::CalcTextSize(text("home.open")).x, ImGui::CalcTextSize(text("home.new")).x) + 40;
        ImGui::PopFont();
        const float actionsWidth = 2 * buttonWidth + ImGui::GetStyle().ItemSpacing.x;
        const float buttonX = (std::max)(0.0f, (size.x - (size.x >= 550 ? actionsWidth : buttonWidth)) / 2);
        ImGui::SetCursorPosX(buttonX);
        if (primaryButton("home.open", false, buttonWidth)) pick(false);
        shortcutTooltip("open");
        if (size.x >= 550) ImGui::SameLine();
        else ImGui::SetCursorPosX(buttonX);
        if (primaryButton("home.new", false, buttonWidth)) newProject();
        shortcutTooltip("new");
        endCard();
        if (!projectHub::usableFramework(utf8ToPath(root))) {
            wrapped(text("home.root_missing"));
            if (button("home.choose_root")) pick(true);
        }
        gui2::prepareStackedCaption();
        gui2::beginCaptionCard("##recents");
        sectionHeader("home.recents");
        if (recents.empty()) wrapped(text("home.empty"));
        // select() updates recents, so render a stable copy of this list.
        auto rows = recents;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 3));
        for (const auto& path : rows) {
            ImGui::PushID(path.c_str());
            // 5 px above and below the name: the hover underlay keeps clear of the text.
            const float height = ImGui::GetTextLineHeight() + 10;
            const float width = ImGui::GetContentRegionAvail().x;
            const float removeSize = height;
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const bool missing = !fs::is_directory(utf8ToPath(path));
            // Same as the addon rows: one underlay for the whole row, the "x" on top of it.
            ImGui::SetNextItemAllowOverlap();
            const bool clicked = ImGui::InvisibleButton("##open", ImVec2(width, height));
            const bool rowHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            const bool active = ImGui::IsItemActive();
            if (ImGui::IsItemHovered()) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay)) tooltip(homeShortened(path).c_str());
            }
            auto* draw = ImGui::GetWindowDrawList();
            if (rowHovered || active) draw->AddRectFilled(ImVec2(pos.x - 4, pos.y), ImVec2(pos.x + width, pos.y + height),
                ImGui::GetColorU32(active ? theme().palette.insetHovered : theme().palette.inset), gui2::rowRounding());
            const std::string name = pathToUtf8(utf8ToPath(path).filename());
            float nameEnd = pos.x + width - removeSize - 4;
            if (missing) {
                ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
                const ImVec2 labelSize = ImGui::CalcTextSize(text("home.missing"));
                nameEnd -= labelSize.x + 8;
                draw->AddText(ImVec2(nameEnd + 8, pos.y + (height - labelSize.y) * .5f), ImGui::GetColorU32(theme().palette.failure), text("home.missing"));
                ImGui::PopFont();
            }
            draw->PushClipRect(pos, ImVec2(nameEnd, pos.y + height), true);
            draw->AddText(ImVec2(pos.x, pos.y + 5), ImGui::GetColorU32(missing ? theme().palette.textDim : theme().palette.text), name.c_str());
            draw->PopClipRect();
            bool removed = false;
            if (rowHovered) {
                ImGui::SetCursorScreenPos(ImVec2(pos.x + width - removeSize, pos.y));
                removed = ImGui::InvisibleButton("##remove", ImVec2(removeSize, height));
                const bool removeHovered = ImGui::IsItemHovered();
                const ImVec2 c(pos.x + width - removeSize * .5f, pos.y + height * .5f);
                if (removeHovered) {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    // A soft red disc, a size smaller than the row: reads as "remove", not as another row.
                    draw->AddCircleFilled(c, (height - 8) * .5f, ImGui::GetColorU32(theme().palette.failureSoft));
                    tooltip(text("home.recent_remove"));
                }
                // The same drawn cross as removeButton (the banner's dismiss), red while hovered.
                const float r = height * .16f;
                const ImU32 cross = ImGui::GetColorU32(removeHovered ? theme().palette.failure : gui2::alpha(theme().palette.textDim, .8f));
                draw->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), cross, 1.5f);
                draw->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), cross, 1.5f);
                // The "x" shares the row's line, so the cursor is already back under the row.
            }
            if (removed) {
                // Drops only the list entry; the project folder is untouched.
                recents.erase(std::remove(recents.begin(), recents.end(), path), recents.end());
                savePreferences();
            }
            else if (clicked) select(utf8ToPath(path));
            ImGui::PopID();
        }
        ImGui::PopStyleVar();
        endCard();
        ImGui::EndDisabled();
    }
    void runSection(bool inMonitor, bool fillColumn = false) {
        beginCard(inMonitor ? "##operation-summary" : "##actions", fillColumn ? gui2::fillHeight() : 0);
        if (inMonitor || (operation.valid() && !inlineOperation)) monitorSummary();
        const bool shift = ImGui::GetIO().KeyShift;
        // The label (and so the ImGui ID) changes with Shift. Hold it while the mouse button is down, so
        // a Shift+click whose Shift lands in the same frame as the press still hits this button; the
        // action reads Shift at the click itself.
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseReleased(ImGuiMouseButton_Left)) folderShift = shift;
        const char* folderLabel = folderShift ? "hub.open_terminal" : "hub.open_folder";
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * frameZoom(), theme().shape.itemSpacing.y));
        gui2::pushMono(gui2::buttonScale, true);
        const float mcpWidth = ImGui::CalcTextSize(text("hub.mcp")).x + ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemInnerSpacing.x;
        ImGui::PopFont();
        const auto ide = project.presets.hasIde ? project.presets.ide : IdeType::CMakeOnly;
        const char* editLabel = ide == IdeType::VSCode ? "setup.edit_vscode" : ide == IdeType::Cursor ? "setup.edit_cursor" : ide == IdeType::Xcode ? "setup.edit_xcode" : ide == IdeType::VisualStudio ? "setup.edit_vs" : "setup.edit_none";
        const float editWidth = suffixButtonWidth(editLabel);
        const float folderWidth = secondaryWidth(folderLabel);
        const float exportWidth = secondaryWidth("hub.export");
        const float rowRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        const auto nextControl = [&](float width) {
            if (ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + width <= rowRight) ImGui::SameLine();
        };
        const float runWidth = (std::max)(ImGui::CalcTextSize(text("monitor.stop")).x, ImGui::CalcTextSize(text("hub.build")).x) + 40;
        bool indicatorVisible = false;
        const float indicatorGap = 14 * frameZoom();
        if (operation.valid() && !inlineOperation) {
            ImGui::BeginDisabled(!cancel || cancel->stopRequested());
            if (dangerButton("monitor.stop", true, runWidth)) stop();
            shortcutTooltip("stop");
            ImGui::EndDisabled();
            if (profilingStarted) {
                gui2::pushMono(theme().shape.captionScale);
                char label[96];
                std::snprintf(label, sizeof(label), text("profiler.indicator"), profilingSeconds);
                float available = rowRight - ImGui::GetItemRectMax().x
                    - ImGui::GetStyle().ItemSpacing.x - indicatorGap - mcpWidth;
                // Reserve Monitor's space before adding anything to the STOP row.
                // Also keep the Edit group on this row if it fits without the indicator.
                const float groupWidth = theme().shape.itemSpacing.x * 1.5f
                    + editWidth + folderWidth + exportWidth + 2 * ImGui::GetStyle().ItemSpacing.x;
                if (inMonitor && ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x
                    + mcpWidth + groupWidth <= rowRight) available -= groupWidth;
                if (ImGui::CalcTextSize(label).x > available)
                    std::snprintf(label, sizeof(label), "● %llds", profilingSeconds);
                if (ImGui::CalcTextSize(label).x <= available) {
                    ImGui::SameLine();
                    ImGui::TextColored(theme().palette.accent, "●");
                    ImGui::SameLine(0, 0);
                    ImGui::TextColored(theme().palette.textDim, "%s", label + sizeof("●") - 1);
                    indicatorVisible = true;
                }
                ImGui::PopFont();
            }
        } else {
            const bool disabled = busy() || project.path.empty();
            // Disabled run actions stay blue and fade, like the per-target buttons.
            ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, gui2::runDisabledAlpha);
            ImGui::BeginDisabled(disabled);
            gui2::pushMono(gui2::buttonScale, true);
            const char* runLabel = text(shift ? "hub.build" : "hub.run");
            const std::string suffix = project.presets.buildType == "RelWithDebInfo" ? "" : " (" + project.presets.buildType + ")";
            const float fontSize = ImGui::GetFontSize();
            const float suffixSize = fontSize * theme().shape.suffixScale;
            const ImVec2 labelSize = ImGui::CalcTextSize(runLabel);
            const ImVec2 suffixExtent = ImGui::GetFont()->CalcTextSizeA(suffixSize, FLT_MAX, 0, suffix.c_str());
            const float width = (std::max)(runWidth, labelSize.x + suffixExtent.x + 40);
            const bool clicked = primaryButton("hub.run_button", true, width);
            const auto a = ImGui::GetItemRectMin();
            const auto b = ImGui::GetItemRectMax();
            const ImVec2 pos(a.x + (b.x - a.x - labelSize.x - suffixExtent.x) * .5f,
                a.y + (b.y - a.y - labelSize.y) * .5f);
            auto* draw = ImGui::GetWindowDrawList();
            const ImU32 color = ImGui::GetColorU32(theme().palette.textOnAccent);
            draw->AddText(pos, color, runLabel);
            const float baselineOffset = ImGui::GetFont()->GetFontBaked(fontSize)->Ascent
                - ImGui::GetFont()->GetFontBaked(suffixSize)->Ascent;
            draw->AddText(ImGui::GetFont(), suffixSize,
                ImVec2(pos.x + labelSize.x, pos.y + baselineOffset), color, suffix.c_str());
            ImGui::PopFont();
            if (clicked && !disabled) run(shift);
            ImGui::EndDisabled();
            ImGui::PopStyleVar();
            shortcutTooltip("run");
        }
        if (indicatorVisible) ImGui::SameLine(0, indicatorGap);
        else nextControl(mcpWidth);
        ImGui::BeginDisabled(busy());
        if (checkbox("hub.mcp", &mcp, ImGui::GetFrameHeight())) {
            if (!preferences["monitor"].is_object()) preferences["monitor"] = Json::object();
            preferences["monitor"][project.path] = mcp;
            savePreferences();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(text("hub.mcp_tooltip"));
        ImGui::EndDisabled();
        const auto choices = graphicsChoices(graphicsPlatform());
        const auto displayName = [](std::string name) {
            if (name == "d3d11") return std::string("D3D11");
            if (name == "opengl") return std::string("OpenGL");
            if (name == "gles") return std::string("GLES");
            if (!name.empty()) name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
            return name;
        };
        std::string target = graphicsPlatform();
        std::string nativeOptions;
        if (project.presets.graphics != "default") nativeOptions = displayName(project.presets.graphics);
        if (project.presets.buildType != "RelWithDebInfo") {
            if (!nativeOptions.empty()) nativeOptions += ", ";
            nativeOptions += project.presets.buildType;
        }
        if (!nativeOptions.empty()) target += " (" + nativeOptions + ")";
        if (project.presets.web) {
            target += project.presets.webBackend ? " · Web (WebGL)" : " · Web";
        }
        if (project.presets.android) target += " · Android";
        if (project.presets.ios) target += " · iOS";
        if (!inMonitor) {
            const float size = ImGui::GetFrameHeight();
            if (ImGui::GetItemRectMax().x + 6 + size <= rowRight) {
                ImGui::SameLine(rowRight - ImGui::GetWindowPos().x - size);
            } else {
                ImGui::SetCursorScreenPos(ImVec2(rowRight - size, ImGui::GetCursorScreenPos().y));
            }
            ImGui::BeginDisabled(busy());
            const auto pos = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##setup-anchor", ImVec2(size, size)) || ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                setupPopupPos = ImVec2(ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y + 4);
                setupPopupPivot = ImVec2(1, 0);
                ImGui::OpenPopup("##setup-popup");
            }
            const bool hovered = ImGui::IsItemHovered();
            auto* draw = ImGui::GetWindowDrawList();
            if (hovered) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                tooltip(std::string(text("setup.settings")) + "\n" + target);
            }
            // A spanner: TrussC is a steel truss, so the setup tool is a spanner.
            // No outline; hovering tints a round underlay.
            const ImVec2 center(pos.x + size * .5f, pos.y + size * .5f - 2.0f);
            const ImU32 fill = ImGui::GetColorU32(hovered ? theme().palette.buttonHovered : theme().palette.card);
            const ImU32 ink = ImGui::GetColorU32(hovered ? theme().palette.text : theme().palette.textDim);
            if (hovered) draw->AddCircleFilled(center, size * .5f, fill);
            {
                // Outline of the original filled spanner: grip from bottom-right to top-left, the open jaw
                // turned 25 degrees off the grip (real spanners use 15; 25 reads better at icon size).
                const float rad = 3.14159265f / 180.0f;
                const float gripAngle = 225.0f * rad, jawAngle = (225.0f - 25.0f) * rad;
                const ImVec2 grip(std::cos(gripAngle), std::sin(gripAngle));
                const ImVec2 jaw(std::cos(jawAngle), std::sin(jawAngle));
                // Same proportions as the filled glyph, so the outline keeps its silhouette.
                const float headR = size * .2f, gripHalf = size * .08f, slotHalf = headR * .45f;
                const ImVec2 head(center.x + grip.x * size * .17f, center.y + grip.y * size * .17f);
                const ImVec2 tail(center.x - grip.x * size * .32f, center.y - grip.y * size * .32f);
                const ImVec2 jawIn(head.x + jaw.x * headR * .1f, head.y + jaw.y * headR * .1f);
                const float handleAngle = gripAngle - 180.0f * rad;  // 45 degrees: keeps the arcs below increasing
                const float gripSpread = std::asin(gripHalf / headR), slotSpread = std::asin(slotHalf / headR);
                const auto at = [](ImVec2 c, float r, float a) { return ImVec2(c.x + std::cos(a) * r, c.y + std::sin(a) * r); };
                draw->PathClear();
                // Head rim from the grip's upper edge round to the jaw's first side.
                draw->PathArcTo(head, headR, handleAngle + gripSpread, jawAngle - slotSpread, 16);
                // Into the slot, round its inner end, back out.
                draw->PathArcTo(jawIn, slotHalf, jawAngle - 90.0f * rad, jawAngle - 270.0f * rad, 10);
                // Rest of the rim down to the grip's lower edge.
                draw->PathArcTo(head, headR, jawAngle + slotSpread, handleAngle - gripSpread + 360.0f * rad, 16);
                // Down the grip, round the tail, back up.
                draw->PathArcTo(tail, gripHalf, handleAngle - 90.0f * rad, handleAngle + 90.0f * rad, 8);
                draw->PathStroke(ink, ImDrawFlags_Closed, 1.2f);
            }
            ImGui::EndDisabled();
        }
        bool targetRow = false;
        if (!inMonitor) {
            const auto targetButton = [&](const char* id, const char* tip, Target target, bool build) {
                if (targetRow) nextControl(secondaryWidth(id));
                ImGui::PushStyleVar(ImGuiStyleVar_DisabledAlpha, gui2::runDisabledAlpha);
                ImGui::BeginDisabled(busy());
                if (smallPrimaryButton(id)) run(build, target);
                if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(text(tip));
                ImGui::EndDisabled();
                ImGui::PopStyleVar();
                targetRow = true;
            };
            if (project.presets.web) targetButton(project.presets.webBackend ? "hub.run_web_gl" : "hub.run_web_gpu", "hub.web_tip", Target::Web, false);
            if (project.presets.android) targetButton(adbAvailable ? "hub.run_android" : "hub.build_android", adbAvailable ? "hub.android_tip" : "hub.android_build_tip", Target::Android, false);
#ifdef __APPLE__
            if (project.presets.ios) targetButton("hub.build_ios", "hub.ios_tip", Target::Ios, true);
#endif
        }
        // Edit, Open folder and Pack wrap together.
        if (!targetRow) {
            // Sharing the RUN / STOP row, the Edit group sits a section gap away from the Monitor check.
            const float groupGap = theme().shape.itemSpacing.x * 1.5f;
            const float groupWidth = editWidth + folderWidth + exportWidth + 2 * ImGui::GetStyle().ItemSpacing.x;
            if (ImGui::GetItemRectMax().x + groupGap + groupWidth <= rowRight) ImGui::SameLine(0, groupGap);
        }
        ImGui::BeginDisabled(busy());
        if (suffixButton(editLabel)) {
            if (!project.presets.hasIde && (!preferences.contains("setup") || !preferences["setup"].is_object() || !preferences["setup"].contains("ide"))) {
                setupPopupPos = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4);
                setupPopupPivot = ImVec2(0, 0);
                ImGui::OpenPopup("##setup-popup");
            }
            else {
                openProjectAsync(ide, false);
            }
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
            // Below the Edit button, left edges aligned.
            setupPopupPos = ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4);
            setupPopupPivot = ImVec2(0, 0);
            ImGui::OpenPopup("##setup-popup");
        }
        ImGui::SetNextWindowPos(setupPopupPos, ImGuiCond_Appearing, setupPopupPivot);
        if (beginCompactContextMenu("##setup-popup")) {
            // Keep the anchored menu inside short Hub windows as its contents grow.
            const auto* viewport = ImGui::GetWindowViewport();
            const auto menuPos = ImGui::GetWindowPos();
            const float bottom = viewport->WorkPos.y + viewport->WorkSize.y - 4;
            if (menuPos.y + ImGui::GetWindowHeight() > bottom)
                ImGui::SetWindowPos(ImVec2(menuPos.x, (std::max)(viewport->WorkPos.y, bottom - ImGui::GetWindowHeight())));
            GenerationFlags flags;
            bool changed = false;
            bool fetch = false;
            ImGui::TextDisabled("%s", text("setup.editor"));
            const auto editor = [&](const char* label, IdeType value) {
                if (ImGui::MenuItem(text(label), nullptr, ide == value) && (ide != value || !project.presets.hasIde)) { flags.ide = value; changed = true; }
            };
            editor("setup.none", IdeType::CMakeOnly);
            editor("setup.vscode", IdeType::VSCode);
            editor("setup.cursor", IdeType::Cursor);
#ifdef __APPLE__
            editor("setup.xcode", IdeType::Xcode);
#endif
#ifdef _WIN32
            const auto versions = VsDetector::detectInstalledVersions();
            if (!versions.empty() && ImGui::MenuItem(versions.front().displayName.c_str(), nullptr, ide == IdeType::VisualStudio) && (ide != IdeType::VisualStudio || !project.presets.hasIde)) {
                flags.ide = IdeType::VisualStudio;
                changed = true;
            }
#endif
            if (choices.size() > 1) {
                ImGui::Separator();
                std::string platform = graphicsPlatform();
                std::transform(platform.begin(), platform.end(), platform.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
                ImGui::TextDisabled("%s", platform.c_str());
                std::vector<std::string> items = {"default"};
                items.insert(items.end(), choices.begin() + 1, choices.end());
                if (std::find(items.begin(), items.end(), project.presets.graphics) == items.end()) items.push_back(project.presets.graphics);
                for (const auto& choice : items) {
                    std::string label = choice == "default" ? std::string("Default (") + displayName(choices.front()) + ")" : displayName(choice);
                    if (choice != "default" && !validateGraphics(choice).empty()) label += " (not available here)";
                    else if (choice == "vulkan" && graphicsPlatform() == "Windows" && !hasVulkanSdk()) label += " (needs Vulkan SDK)";
                    else if (choice != "default" && choice != choices.front()) label += " (experimental)";
                    if (ImGui::MenuItem(label.c_str(), nullptr, choice == project.presets.graphics) && choice != project.presets.graphics) {
                        flags.graphics = choice;
                        changed = true;
                        graphicsUpdate = true;
                        graphicsSdkWarning = choice == "vulkan" && graphicsPlatform() == "Windows" && !hasVulkanSdk();
                    }
                }
            }
            ImGui::Separator();
            ImGui::TextDisabled("%s", text("setup.build_type"));
            ImGui::BeginDisabled(busy() || loadingProject());
            const auto buildTypeItem = [&](const char* id, const char* value, bool defaultItem = false) {
                const bool shortLabel = defaultItem && ImGui::CalcTextSize(text(id)).x + ImGui::GetFrameHeight() > ImGui::GetContentRegionAvail().x;
                if (ImGui::MenuItem(text(shortLabel ? "setup.build_relwithdebinfo" : id), nullptr, project.presets.buildType == value)) {
                    try {
                        trusscliBuild::storeNativeBuildType(utf8ToPath(project.path), value);
                        project.presets.buildType = value;
                    } catch (const std::exception& e) { error(e.what()); }
                }
                if (shortLabel && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(text("setup.build_default_tip"));
            };
            buildTypeItem("setup.build_debug", "Debug");
            buildTypeItem("setup.build_default", "RelWithDebInfo", true);
            buildTypeItem("setup.build_release", "Release");
            ImGui::Separator();
            const int jobs = buildJobs();
            const std::string jobsLabel = std::string(text("setup.build_jobs")) + "  " +
                (jobs == 0 ? text("setup.build_jobs_auto") : std::to_string(jobs));
            if (ImGui::BeginMenu(jobsLabel.c_str())) {
                if (ImGui::MenuItem(text("setup.build_jobs_auto"), nullptr, jobs == 0)) setBuildJobs(0);
                if (ImGui::IsItemHovered()) tooltip(text("setup.build_jobs_auto_tip"));
                const unsigned cpus = std::thread::hardware_concurrency();
                const unsigned limit = cpus == 0 ? 8 : cpus;
                bool listed = jobs == 0;
                for (const int count : {1, 2, 3, 4, 6, 8, 12, 16, 24, 32}) {
                    if (static_cast<unsigned>(count) > limit) continue;
                    listed = listed || jobs == count;
                    if (ImGui::MenuItem(std::to_string(count).c_str(), nullptr, jobs == count)) setBuildJobs(count);
                }
                if (!listed && ImGui::MenuItem(std::to_string(jobs).c_str(), nullptr, true)) setBuildJobs(jobs);
                gui2::dialogFrame();
                ImGui::EndMenu();
            }
            ImGui::EndDisabled();
            ImGui::Separator();
            if (ImGui::MenuItem(text("setup.web"), nullptr, project.presets.web)) { flags.web = !project.presets.web; changed = true; }
            if (project.presets.web) {
                ImGui::Indent();
                if (ImGui::MenuItem(text("setup.webgpu"), nullptr, project.presets.webBackend == 0) && project.presets.webBackend != 0) { flags.webBackend = 0; changed = true; }
                if (ImGui::MenuItem(text("setup.webgl"), nullptr, project.presets.webBackend == 1) && project.presets.webBackend != 1) { flags.webBackend = 1; changed = true; }
                ImGui::Unindent();
            }
            if (ImGui::MenuItem(text("setup.android"), nullptr, project.presets.android)) { flags.android = !project.presets.android; changed = true; }
            if (!androidHome || !javaHome) {
                ImGui::SameLine();
                ImGui::TextColored(theme().palette.warning, "!");
                if (ImGui::IsItemHovered()) {
                    std::string message;
                    if (!androidHome) message = text("setup.android_home");
                    if (!javaHome) {
                        if (!message.empty()) message += "\n";
                        message += text("setup.java_home");
                    }
                    tooltip(message.c_str());
                }
            }
#ifdef __APPLE__
            if (ImGui::MenuItem(text("setup.ios"), nullptr, project.presets.ios)) { flags.ios = !project.presets.ios; changed = true; }
#endif
            ImGui::Separator();
            if (ImGui::MenuItem(text("setup.update"))) { changed = true; fetch = true; }
            if (ImGui::IsItemHovered()) tooltip(text("setup.update_tip"));
            if (ImGui::MenuItem(text("setup.clean")) && !loadingProject()) {
                auto input = updateInput();
                cleanOperation = true;
                status = text("setup.cleaning");
                start([this, input] { return projectOps::clean(input, true, callback(), cancel.get()); }, Presentation::Inline);
            }
            if (ImGui::IsItemHovered()) tooltip(text("setup.clean_tip"));
            if (changed && !loadingProject()) {
                useFallback();
                auto input = updateInput();
                input.flags = flags;
                input.fetchVersion = fetch;
                auto& saved = preferences["setup"];
                saved["ide"] = IdeHelper::getIdeId(flags.ide.value_or(ide));
                saved["web"] = flags.web.value_or(project.presets.web);
                saved["android"] = flags.android.value_or(project.presets.android);
                saved["ios"] = flags.ios.value_or(project.presets.ios);
                saved["webBackend"] = flags.webBackend.value_or(project.presets.webBackend);
                saved["graphics"] = flags.graphics.value_or(project.presets.graphics);
                savePreferences();
                status = text("update.status");
                updateOperation = true;
                start([this, input] { return projectOps::update(input, callback()); }, Presentation::Inline);
            }
            endCompactContextMenu(true);
        }
        ImGui::EndDisabled();
        nextControl(folderWidth);
        if (button(folderLabel)) {
            openProjectAsync(IdeType::CMakeOnly, shift);
        }
        nextControl(exportWidth);
        ImGui::BeginDisabled(busy() || project.path.empty());
        if (button("hub.export") && !loadingProject()) {
            // Same work as `trusscli pack --release`: output goes to <project>/pack.
            projectOps::DistInput input;
            input.release = true;
            input.build = buildInput();
            input.build.confirmFetch = [](const std::vector<std::string>&) { return false; };
            useFallback();
            status = text("export.status");
            exportOperation = true;
            start([this, input] { return projectOps::dist(input, callback()); }, Presentation::Inline);
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(text("hub.export_tooltip"));
        ImGui::EndDisabled();
        ImGui::PopStyleVar();
        if (!inMonitor) hubMessage();
        if (!inMonitor && inlineOperation && operation.valid() && runCardOperation()) inlineProgress();
        if (!inMonitor && !operation.valid() && !inlineStatus.empty()) {
            ImGui::TextColored(theme().palette.textDim, "%s", inlineStatus.c_str());
            if (packedLink) {
                ImGui::SameLine(0, 0);
                ImGui::TextColored(theme().palette.textDim, " · ");
                ImGui::SameLine(0, 0);
                if (ImGui::TextLink((std::string(text("export.open")) + "##pack-open").c_str())) revealPack();
                if (!packNote.empty()) {
                    ImGui::SameLine();
                    ImGui::TextColored(theme().palette.textDim, "%s", packNote.c_str());
                }
            }
        }
        if (!inMonitor && !operation.valid() && !lastStatus.empty()) {
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .8f);
            ImGui::TextColored(theme().palette.textDim, "%s", text(lastBuildFailed || (lastWasBuild && lastTarget != Target::Native) ? "hub.last_build" : "hub.last_run"));
            if (lastTarget != Target::Native) {
                ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
                const char* targetId = lastTarget == Target::Web ? "hub.target_web" : lastTarget == Target::Android ? "hub.target_android" : "hub.target_ios";
                ImGui::TextColored(theme().palette.textDim, "%s ·", text(targetId));
            }
            ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
            ImGui::TextColored(lastFailed ? theme().palette.failure : theme().palette.textDim, "%s", lastStatus.c_str());
            ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
            ImGui::TextColored(theme().palette.textDim, "· %s ·", formatElapsed(lastSeconds).c_str());
            ImGui::SameLine(0, ImGui::CalcTextSize(" ").x);
            ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.accentText);
            if (logButton(theme().shape.captionScale)) { status = lastMonitorStatus; failed = lastFailed; monitor = true; }
            ImGui::PopStyleColor();
            ImGui::PopFont();
        }
        if (!inMonitor) {
            endCard();
            return;
        }
        endCard(!fillColumn);
    }
    static std::string joined(const std::vector<std::string>& values) {
        std::string out;
        for (const auto& v : values) {
            if (!out.empty()) out += ", ";
            out += v;
        }
        return out;
    }
    static std::string lower(std::string value) {
        for (char& c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return value;
    }
    // Status chips never wear the title's colors: the default state is the quietest,
    // a deliberate pin is the one colored non-error chip.
    enum class Chip { Latest, Origin, Pinned, Warning, Failure };
    void chip(const std::string& value, Chip kind) {
        const auto& palette = theme().palette;
        const float lineHeight = ImGui::GetTextLineHeight();
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
        const auto p = ImGui::GetCursorScreenPos();
        const auto size = ImGui::CalcTextSize(value.c_str());
        const float y = p.y + (std::max)(0.0f, (lineHeight - size.y - 4) * .5f);
        const ImVec2 a(p.x, y), b(p.x + size.x + 12, y + size.y + 4);
        ImVec4 foreground = palette.textDim;
        auto* draw = ImGui::GetWindowDrawList();
        switch (kind) {
            case Chip::Latest:
                draw->AddRect(a, b, ImGui::GetColorU32(palette.hairline), gui2::corner(5), 0, 1.0f);
                break;
            case Chip::Origin:
                draw->AddRectFilled(a, b, ImGui::GetColorU32(palette.divider), gui2::corner(5));
                break;
            case Chip::Pinned:
                draw->AddRectFilled(a, b, ImGui::GetColorU32(gui2::over(palette.accent2Soft, palette.card)), gui2::corner(5));
                foreground = palette.accent2Text;
                break;
            case Chip::Warning:
                draw->AddRectFilled(a, b, ImGui::GetColorU32(palette.warningSoft), gui2::corner(5));
                foreground = palette.warningText;
                break;
            case Chip::Failure:
                draw->AddRectFilled(a, b, ImGui::GetColorU32(palette.failureSoft), gui2::corner(5));
                foreground = palette.failure;
                break;
        }
        draw->AddText(ImVec2(p.x + 6, y + 2), ImGui::GetColorU32(foreground), value.c_str());
        ImGui::Dummy(ImVec2(size.x + 12, lineHeight));
        ImGui::PopFont();
    }
    void addSelection(const std::string& spec) {
        if (loadingProject()) return;
        beforeAdd = addons;
        addingAddon = true;
        confirmation.reset();
        addonAction([this, spec](const auto& input) { return projectOps::addAddons(input, {spec}, true, callback()); });
    }
    bool addonPullEnabled = false;
    std::string addonPullReason;
    bool cleanOperation = false, updateOperation = false, exportOperation = false;
    void addonMenu(const projectOps::AddonEntry& a) {
        if (loadingProject()) return;
        if (!beginCompactContextMenu("##addon-popup")) return;
        const auto key = a.owner + "/" + a.name;
        if (ImGui::IsWindowAppearing()) {
            tagError.reset();
            addonPullEnabled = projectOps::canPullAddon(project.root.empty() ? root : project.root, a.name, &addonPullReason);
        }
        if (a.explicitSelection && a.kind == projectOps::AddonEntry::Kind::External && !tagCache.count(key) && !(tagError && tagErrorKey == key) && !tagFuture.valid()) {
            tagKey = key;
            tagFuture = detachedFuture("hub-tags", [a] { return projectOps::listAddonTags(a.owner, a.name); });
        }
        ImGui::BeginDisabled(busy());
        auto open = [&] {
            auto problem = projectHub::revealFolder(utf8ToPath(a.path));
            if (!problem.empty()) error(problem);
        };
        auto pullItem = [&] {
            if (ImGui::MenuItem(text("addons.pull"), nullptr, false, addonPullEnabled)) {
                const auto frameworkRoot = project.root.empty() ? root : project.root;
                addonAction([this, frameworkRoot, a](const auto&) {
                    return projectOps::pullAddon(frameworkRoot, a.name, callback(), cancel.get());
                });
                status = text("addons.pulling");
                status.replace(status.find("%s"), 2, a.name);
            }
            if (!addonPullEnabled && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
                tooltip(text(addonPullReason == "Git not found" ? "addons.no_git" : "addons.not_git"));
        };
        if (!a.explicitSelection) {
            if (a.kind == projectOps::AddonEntry::Kind::Cloned) pullItem();
            if (!a.path.empty() && ImGui::MenuItem(text("addons.open_folder"))) open();
            ImGui::MenuItem((std::string(text("addons.required_by")) + joined(a.requiredBy)).c_str(), nullptr, false, false);
        } else {
            if (a.kind == projectOps::AddonEntry::Kind::Official) {
                ImGui::TextColored(theme().palette.textDim, "%s", text("addons.version_follows"));
                if (ImGui::MenuItem(text("addons.open_folder"), nullptr, false, !a.path.empty())) open();
            } else if (a.kind == projectOps::AddonEntry::Kind::Cloned) {
                pullItem();
                if (!a.path.empty() && ImGui::MenuItem(text("addons.open_folder"))) open();
            } else if (a.kind == projectOps::AddonEntry::Kind::Local) {
                // A local folder overrides any version: only undo it or open it.
                if (ImGui::MenuItem(text("addons.stop_local"))) addonAction([this, a](const auto& input) { return projectOps::setAddonLocal(input, a.name, "", callback()); });
                if (!a.path.empty() && fs::exists(utf8ToPath(a.path)) && ImGui::MenuItem(text("addons.open_folder"))) open();
            } else {
                if (!a.pinned && !a.resolvedCommit.empty() && ImGui::MenuItem((std::string(text("addons.pin_current")) + a.resolvedCommit.substr(0, 7) + ")").c_str()))
                    addonAction([this, a](const auto& input) { return projectOps::setAddonRef(input, a.name, a.resolvedCommit, callback()); });
                auto found = tagCache.find(key);
                if (tagError && tagErrorKey == key) {
                    ImGui::MenuItem(text("addons.pin_tag"), nullptr, false, false);
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(tagError->failureReason.c_str());
                } else if (found == tagCache.end()) {
                    ImGui::MenuItem(text("addons.pin_loading"), nullptr, false, false);
                } else if (!found->second.success || found->second.tags.empty()) {
                    ImGui::MenuItem(text("addons.pin_tag"), nullptr, false, false);
                    if (!found->second.success && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) tooltip(found->second.failureReason.c_str());
                } else if (ImGui::BeginMenu(text("addons.pin_tag"))) {
                    const auto& tags = found->second.tags;
                    for (size_t i = 0; i < tags.size() && i < 30; ++i) {
                        if (ImGui::MenuItem(tags[i].c_str())) {
                            auto tag = tags[i];
                            addonAction([this, a, tag](const auto& input) { return projectOps::setAddonRef(input, a.name, tag, callback()); });
                        }
                    }
                    if (tags.size() > 30) ImGui::TextDisabled("...");
                    gui2::dialogFrame();
                    ImGui::EndMenu();
                }
                if (a.pinned && ImGui::MenuItem(text("addons.follow_latest"))) addonAction([this, a](const auto& input) { return projectOps::setAddonRef(input, a.name, "", callback()); });
                if (!a.pinned && ImGui::MenuItem(text("addons.update_now"))) addonAction([this, a](const auto& input) { return projectOps::refreshAddons(input, {a.name}, callback()); });
                ImGui::Separator();
                if (ImGui::MenuItem(text("addons.use_local"))) {
                    chooseLocalFolder(text("addons.use_local_title"), [this, a](const std::string& path) {
                        addonAction([this, a, path](const auto& input) { return projectOps::setAddonLocal(input, a.name, path, callback()); });
                    });
                }
                if (!a.path.empty() && fs::exists(utf8ToPath(a.path)) && ImGui::MenuItem(text("addons.open_folder"))) open();
            }
            ImGui::Separator();
            if (ImGui::MenuItem(text("addons.remove"))) {
                addonAction([this, a](const auto& input) {
                    log(std::string(text("addons.removing")) + a.name);
                    return projectOps::removeAddons(input, {a.name}, callback());
                });
            }
        }
        ImGui::EndDisabled();
        endCompactContextMenu(true);
    }
    // Clean, Update and Pack start from the Run card and report there;
    // Duplicate reports on the Project card. Only addon changes report under ADDONS.
    bool runCardOperation() const { return cleanOperation || updateOperation || exportOperation; }

    void inlineProgress() {
        const auto p = ImGui::GetCursorScreenPos();
        const float radius = 5.0f;
        const float angle = static_cast<float>(ImGui::GetTime() * 6.0);
        auto* draw = ImGui::GetWindowDrawList();
        draw->PathArcTo(ImVec2(p.x + radius, p.y + ImGui::GetTextLineHeight() * 0.5f), radius, angle, angle + 4.5f, 16);
        draw->PathStroke(ImGui::GetColorU32(theme().palette.textDim), 0, 2.0f);
        ImGui::Dummy(ImVec2(radius * 2, ImGui::GetTextLineHeight()));
        ImGui::SameLine();
        ImGui::TextDisabled("%s", status.c_str());
    }

    void addonsCard() {
        gui2::beginCaptionCard("##addons", gui2::fillHeight(120.0f));
        ImGui::BeginGroup();
        sectionHeader("addons.title");
        ImGui::EndGroup();
        ImGui::BeginDisabled(busy());
        if (headerButton(picker ? "addons.done" : "addons.add", picker, 0, true) && !loadingProject()) {
            picker = !picker;
            focusSearch = picker;
            confirmation.reset();
            if (picker) {
                // Rescan on every open: an addon cloned into TrussC/addons a moment
                // ago appears after closing and reopening the picker.
                reloadAddonSources();
                registry = projectOps::readRegistryCache();
            }
            if (picker && !registryFuture.valid() && (registry.mtime == fs::file_time_type{} || fs::file_time_type::clock::now() - registry.mtime > std::chrono::hours(24))) {
                registryFuture = detachedFuture("hub-registry", [] { return projectOps::refreshRegistry(); });
            }
        }
        ImGui::EndDisabled();
        ImGui::SetCursorPosY(gui2::contentTopY());
        if (picker && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            picker = false;
            confirmation.reset();
        }
        if (inlineOperation && operation.valid() && !runCardOperation() && !duplicateOperation) inlineProgress();
        if (!picker) {
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 2));
            ImGui::BeginChild("##installed", ImVec2(0, 0));
            if (addons.empty()) captionText(text("addons.empty"));
            for (const auto& a : addons) {
                ImGui::PushID(a.name.c_str());
                if (!a.supportedHere || !a.explicitSelection) ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.textDim);
                const auto rowPos = ImGui::GetCursorScreenPos();
                const float rowWidth = ImGui::GetContentRegionAvail().x;
                // Narrow one-line rows get the recents' row height so they breathe; wide two-line
                // rows already have their description and gap, and keep the tighter line.
                const bool wideRows = ImGui::GetWindowWidth() >= 450;
                const float namePad = wideRows ? 2.0f : 4.0f;
                const float rowHeight = ImGui::GetTextLineHeight() + namePad * 2;
                // The "..." button is submitted on top of the row later, so the row lets it take the click.
                ImGui::SetNextItemAllowOverlap();
                ImGui::InvisibleButton("##row", ImVec2(rowWidth, rowHeight));
                // Also while "..." is held: it is drawn only on a hovered row, and must stay alive until release.
                const bool rowHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenOverlappedByItem | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) ImGui::OpenPopup("##addon-popup");
                auto* rowDraw = ImGui::GetWindowDrawList();
                if (rowHovered) {
                    // The list child clips at the text column; the underlay reaches 4 px past it.
                    rowDraw->PushClipRect(ImVec2(rowPos.x - 4, rowPos.y), ImVec2(rowPos.x + rowWidth, rowPos.y + rowHeight), false);
                    rowDraw->AddRectFilled(ImVec2(rowPos.x - 4, rowPos.y), ImVec2(rowPos.x + rowWidth, rowPos.y + rowHeight), ImGui::GetColorU32(theme().palette.inset), gui2::rowRounding());
                    rowDraw->PopClipRect();
                }
                ImGui::SetCursorScreenPos(ImVec2(rowPos.x, rowPos.y + namePad));
                ImGui::TextUnformatted(a.name.c_str());
                if (!a.supportedHere || !a.explicitSelection) ImGui::PopStyleColor();
                // Everything after the name stays on its line; an Official addon
                // has nothing more, so its row must not leave a SameLine pending.
                std::string kindChip;
                Chip kindStyle = Chip::Origin;
                if (a.kind == projectOps::AddonEntry::Kind::Local) kindChip = text("addons.local");
                else if (a.kind == projectOps::AddonEntry::Kind::Cloned) kindChip = text("addons.clone");
                else if (a.kind == projectOps::AddonEntry::Kind::External) {
                    kindChip = a.pinned ? a.displayRef : text("addons.latest");
                    kindStyle = a.pinned ? Chip::Pinned : Chip::Latest;
                }
                const bool stateChip = a.state != projectOps::AddonEntry::State::Ready;
                if (!a.supportedHere) {
                    ImGui::SameLine();
                    ImGui::TextColored(theme().palette.warning, "!");
                    if (ImGui::IsItemHovered()) {
                        char message[512];
                        std::snprintf(message, sizeof(message), text("addons.unsupported"), graphicsPlatform().c_str(), joined(a.platforms).c_str());
                        tooltip(message);
                    }
                }
                if (!kindChip.empty()) {
                    ImGui::SameLine();
                    chip(kindChip, kindStyle);
                }
                if (stateChip) {
                    ImGui::SameLine();
                    const bool missing = a.state == projectOps::AddonEntry::State::Missing;
                    chip(missing ? text("addons.missing") : text("addons.not_downloaded"), missing ? Chip::Failure : Chip::Warning);
                }
                const auto rowEnd = ImGui::GetCursorScreenPos();
                // The name sits namePad into the row: what follows starts below the whole row,
                // and a wide row's description 2 px further. A Dummy (not a bare cursor move)
                // takes that room, so ImGui never sees the cursor extend the child by itself.
                const float rowRemainder = namePad + (wideRows ? 2.0f : 0.0f) - ImGui::GetStyle().ItemSpacing.y;
                if (rowHovered) {
                    const float size = rowHeight;
                    ImGui::SetCursorScreenPos(ImVec2(rowPos.x + rowWidth - size, rowPos.y));
                    if (ImGui::InvisibleButton("##more", ImVec2(size, size))) ImGui::OpenPopup("##addon-popup");
                    const bool hoverMore = ImGui::IsItemHovered();
                    if (hoverMore) rowDraw->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(theme().palette.buttonHovered), theme().shape.frameRounding * .5f);
                    const auto glyph = ImGui::CalcTextSize("...");
                    rowDraw->AddText(ImVec2(rowPos.x + rowWidth - size + (size - glyph.x) * .5f, rowPos.y + (size - glyph.y) * .5f), ImGui::GetColorU32(hoverMore ? theme().palette.text : gui2::alpha(theme().palette.textDim, .8f)), "...");
                }
                addonMenu(a);
                ImGui::SetCursorScreenPos(rowEnd);
                ImGui::Dummy(ImVec2(0, (std::max)(0.0f, rowRemainder)));
                if (ImGui::GetWindowWidth() >= 450 && !a.description.empty()) {
                    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
                    std::string description = a.description;
                    while (description.size() > 3 && ImGui::CalcTextSize(description.c_str()).x > rowWidth - 16) description.pop_back();
                    if (description != a.description && description.size() > 3) description.replace(description.size() - 3, 3, "...");
                    ImGui::TextColored(theme().palette.textDim, "%s", description.c_str());
                    ImGui::PopFont();
                }
                if (!a.explicitSelection) captionText(std::string(text("addons.via")) + joined(a.requiredBy));
                if (a.kind == projectOps::AddonEntry::Kind::Local) {
                    ImGui::Indent(12);
                    localPathText(a.localPath);
                    ImGui::Unindent(12);
                    ImGui::Dummy(ImVec2(0, 3));
                }
                if (ImGui::GetWindowWidth() >= 450 && !a.description.empty()) ImGui::Dummy(ImVec2(0, 4));
                ImGui::PopID();
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
        } else {
            if (focusSearch) {
                ImGui::SetKeyboardFocusHere();
                focusSearch = false;
            }
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_Border, theme().palette.hairline);
            ImGui::InputTextWithHint("##search", text("addons.search"), addonSearch, sizeof(addonSearch));
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            const auto missingDependencies = [&](const projectOps::RegistryEntry& entry) {
                std::vector<std::string> missing;
                for (const auto& dep : entry.dependencies) {
                    if (std::none_of(addons.begin(), addons.end(), [&](const auto& addon) { return addon.name == dep.name; })) missing.push_back(dep.name);
                }
                return missing;
            };
            if (confirmation) {
                const auto missing = missingDependencies(*confirmation);
                if (missing.empty()) ImGui::TextWrapped(text("addons.download"), confirmation->name.c_str(), confirmation->url.c_str());
                else ImGui::TextWrapped(text("addons.download_deps"), confirmation->name.c_str(), static_cast<int>(missing.size()), joined(missing).c_str());
                ImGui::BeginDisabled(busy());
                if (button("addons.confirm")) addSelection(confirmation->owner + "/" + confirmation->name);
                ImGui::SameLine();
                if (button("addons.cancel")) confirmation.reset();
                ImGui::EndDisabled();
            }
            const float footer = ImGui::GetFrameHeightWithSpacing();
            ImGui::BeginChild("##picker-list", ImVec2(0, (std::max)(40.0f, ImGui::GetContentRegionAvail().y - footer)));
            auto supported = [&](const auto& entry) {
                return projectOps::addonSupportsCurrentPlatform(entry.platforms);
            };
            auto visible = [&](const auto& entry) {
                return lower(entry.name + " " + entry.description).find(lower(addonSearch)) != std::string::npos && (showUnsupported || supported(entry));
            };
            auto row = [&](const projectOps::RegistryEntry& entry, bool local) {
                if (!visible(entry)) return;
                const bool unsupported = !supported(entry);
                const auto missing = missingDependencies(entry);
                const bool added = std::any_of(addons.begin(), addons.end(), [&](const auto& a) { return a.name == entry.name && (entry.owner.empty() || a.owner == entry.owner); });
                ImGui::PushID((entry.owner + "/" + entry.name).c_str());
                const float width = ImGui::GetContentRegionAvail().x;
                const float nameHeight = ImGui::GetTextLineHeight();
                ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
                const float captionHeight = ImGui::GetTextLineHeight();
                std::string description = entry.description;
                if (wrapped(description, true, width - 24) > 2) {
                    std::vector<size_t> ends = {0};
                    for (size_t i = 1; i < description.size(); ++i)
                        if ((static_cast<unsigned char>(description[i]) & 0xc0) != 0x80) ends.push_back(i);
                    ends.push_back(description.size());
                    size_t low = 0, high = ends.size() - 1;
                    while (low < high) {
                        const size_t mid = (low + high + 1) / 2;
                        if (wrapped(description.substr(0, ends[mid]) + "...", true, width - 24) <= 2) low = mid;
                        else high = mid - 1;
                    }
                    description = description.substr(0, ends[low]) + "...";
                }
                const int lines = wrapped(description, true, width - 24);
                ImGui::PopFont();
                const float height = 10 + nameHeight + (description.empty() ? 0 : 5) + lines * captionHeight * 1.25f + (unsupported ? captionHeight + 5 : 0) + (missing.empty() ? 0 : captionHeight + 5);
                ImGui::BeginDisabled(busy() || added);
                const auto pos = ImGui::GetCursorScreenPos();
                const bool clicked = ImGui::InvisibleButton("##card", ImVec2(width, height));
                const bool hovered = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled);
                ImGui::EndDisabled();
                auto* draw = ImGui::GetWindowDrawList();
                draw->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + height), ImGui::GetColorU32(added ? theme().palette.successSoft : (hovered ? theme().palette.insetHovered : theme().palette.inset)), gui2::rowRounding());
                ImGui::SetCursorScreenPos(ImVec2(pos.x + 8, pos.y + 5));
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 5));
                // A group keeps every line at the card's inner left edge.
                ImGui::BeginGroup();
                if (unsupported) ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.textDim);
                wrapped(entry.name, false, width - 32);
                ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
                ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.textDim);
                if (!description.empty()) wrapped(description, false, width - 24);
                if (!missing.empty()) ImGui::TextColored(theme().palette.accentText, "%s%s", text("addons.also_adds"), joined(missing).c_str());
                if (unsupported) {
                    auto platforms = entry.platforms;
                    for (auto& platform : platforms) {
                        if (lower(platform) == "macos") platform = "macOS";
                        else if (!platform.empty()) platform[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(platform[0])));
                    }
                    // Stands out among the rows "Show unsupported" adds (warning ink, not a fill).
                    // The light theme's warning ink is a dark brown; a vivid amber of the same family stands out.
                    ImGui::TextColored(theme().palette.light ? ImVec4(0.85f, 0.45f, 0.0f, 1) : theme().palette.warning, text("addons.platforms_only"), joined(platforms).c_str());
                }
                ImGui::PopStyleColor();
                ImGui::PopFont();
                if (unsupported) ImGui::PopStyleColor();
                ImGui::EndGroup();
                ImGui::PopStyleVar();
                if (added) {
                    const float x = pos.x + 8 + ImGui::CalcTextSize(entry.name.c_str()).x + 8;
                    const float y = pos.y + 5 + nameHeight * .5f;
                    const auto color = ImGui::GetColorU32(theme().palette.success);
                    draw->AddLine(ImVec2(x, y), ImVec2(x + 4, y + 4), color, 2.0f);
                    draw->AddLine(ImVec2(x + 4, y + 4), ImVec2(x + 11, y - 4), color, 2.0f);
                }
                // Close the card with a real item (ImGui rejects a bare cursor move
                // at the end of a window): a 3 px gap below the card.
                ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + height));
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 4));
                ImGui::Dummy(ImVec2(width, 0));
                ImGui::PopStyleVar();
                if (clicked) {
                    if (local) addSelection(entry.name);
                    // Registry entries download code: keep the inline confirmation.
                    else confirmation = entry;
                }
                ImGui::PopID();
            };
            for (const auto& e : official) row(e, true);
            if (std::any_of(clones.begin(), clones.end(), visible)) {
                ImGui::SeparatorText(text("addons.clones"));
                for (const auto& e : clones) row(e, true);
            }
            auto entries = registry.entries;
            std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.stars != b.stars ? a.stars > b.stars : a.name < b.name; });
            auto registryVisible = [&](const auto& e) {
                return visible(e) && std::none_of(official.begin(), official.end(), [&](const auto& o) { return o.name == e.name; }) && std::none_of(clones.begin(), clones.end(), [&](const auto& c) { return c.name == e.name; });
            };
            if (std::any_of(entries.begin(), entries.end(), registryVisible)) ImGui::SeparatorText(text("addons.registry"));
            if (registry.mtime == fs::file_time_type{} && registryFuture.valid()) captionText(text("addons.loading_list"));
            for (const auto& e : entries) if (registryVisible(e)) row(e, false);
            ImGui::EndChild();
            checkbox("addons.show_unsupported", &showUnsupported, ImGui::GetTextLineHeight(), theme().shape.captionScale);
        }
        endCard(false);
    }
    void hubView() {
        runSection(false);
        gui2::prepareStackedCaption();
        addonsCard();
    }
    void stop() {
        if (cancel) {
            if (sdkAcquiring) sdkCancelled = true;
            cancel->requestStop();
            sdkPrompt.cancel();
            status = text("monitor.stopping");
        }
    }
    void profilerSplitIcon(bool canSplit, bool split) {
        if (!canSplit) return;
        const float size = gui2::headerRowHeight();
        ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - size);
        ImGui::SetCursorPosY(gui2::headerRowY());
        const auto p = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::InvisibleButton("##profiler-split-toggle", ImVec2(size, size));
        const bool hovered = ImGui::IsItemHovered();
        auto* draw = ImGui::GetWindowDrawList();
        if (hovered) draw->AddRectFilled(p, ImVec2(p.x + size, p.y + size), ImGui::GetColorU32(theme().palette.buttonHovered), theme().shape.frameRounding * .5f);
        const ImU32 color = ImGui::GetColorU32(hovered ? theme().palette.text : theme().palette.textDim);
        const ImVec2 a(p.x + size * .16f, p.y + size * .24f), b(p.x + size * .84f, p.y + size * .76f);
        const float mid = (a.x + b.x) * .5f;
        draw->AddRect(a, b, color, gui2::corner(size * .1f), 0, 1.2f);
        draw->AddLine(ImVec2(mid, a.y), ImVec2(mid, b.y), color, 1.2f);
        if (hovered) tooltip(text(split ? "profiler.tabs_tip" : "profiler.split_tip"));
        if (clicked) { profilerSplit = !profilerSplit; savePreferences(); redraw(); }
    }
    void console(bool split = false, bool canSplit = false) {
        gui2::beginCaptionCard("##console-card", gui2::fillHeight());
        if (split) sectionHeader("monitor.console");
        else {
            const char* tabs[] = {"monitor.console", "profiler.title", "structure.title"};
            const int clicked = gui2::tabbedSectionHeader(tabs, 3, monitorTab);
            if (clicked >= 0 && clicked != monitorTab) { monitorTab = clicked; savePreferences(); redraw(); }
        }
        // Follow sits 12 px right of the tab, on the actions' row; when the tabs leave no room for
        // its label before Copy, only the box shows (the label becomes its tooltip).
        ImGui::SameLine(0, 12);
        ImGui::SetCursorPosY(gui2::headerRowY());
        const float copyInset = canSplit && !split ? gui2::headerRowHeight() + 6 : 0;
        const float copyLeft = ImGui::GetWindowContentRegionMax().x - copyInset
            - (secondaryWidth("monitor.copy") - ImGui::GetStyle().FramePadding.x * 2 + 20);
        gui2::pushMono(gui2::buttonScale, true);
        const float followWidth = ImGui::GetTextLineHeight() + ImGui::GetStyle().ItemInnerSpacing.x + ImGui::CalcTextSize(text("monitor.follow")).x;
        ImGui::PopFont();
        ImGui::SetCursorPosX((std::max)(theme().shape.cardPadding.x, copyLeft - followWidth - 8));
        const bool followLabel = ImGui::GetCursorPosX() + followWidth + 8 <= copyLeft;
        // With no room even for the box (three tabs at 400 px) it is left out: scrolling back
        // to the bottom resumes following anyway.
        const bool followBox = ImGui::GetCursorPosX() + gui2::headerRowHeight() + 8 <= copyLeft;
        // At the narrowest widths three tabs leave no room for the Copy label: it becomes an icon.
        const bool copyLabel = ImGui::GetCursorPosX() - 12 + 8 <= copyLeft;
        const bool resumed = followBox && checkbox("monitor.follow", &followLatest, gui2::headerRowHeight(), gui2::buttonScale, followLabel) && followLatest;
        {
            std::lock_guard lock(logMutex);
            if (consoleRevision != logRevision) {
                auto updated = asciiQuotes(homeShortened(details));
                consoleSelection.update(consoleText, updated);
                consoleText = std::move(updated);
                consoleRevision = logRevision;
            }
        }
        bool openCopy = false;
        ImVec2 copyAnchor;
        ImGui::BeginDisabled(consoleText.empty());
        openCopy = copyLabel ? headerButton("monitor.copy", false, copyInset) : copyIconButton(copyInset);
        const bool copyPressed = ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        copyAnchor = ImVec2(ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y + 4);
        ImGui::EndDisabled();
        const bool interactingWithCopy = copyPressed || openCopy || ImGui::IsPopupOpen("##console-copy");
        if (!split) profilerSplitIcon(canSplit, false);
        // The console starts 8 px below the tab, like every card.
        ImGui::SetCursorPosY(gui2::afterHeaderActionsY());
        ImGui::PushStyleColor(ImGuiCol_ChildBg, theme().palette.console);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, theme().palette.scrollbarGrab);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, theme().palette.textDim);
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, theme().palette.textDim);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, theme().shape.insetRounding);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, theme().shape.cardPadding);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        gui2::pushMono(.8f);
        ImGui::BeginChild("##console", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
        const float width = (std::max)(1.0f, ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize);
        if (wrappedConsoleRevision != consoleRevision || width != wrappedConsoleWidth) {
            consoleLines.clear();
            size_t begin = 0, logical = 0;
            while (begin < consoleText.size()) {
                const size_t end = consoleText.find('\n', begin);
                const size_t lineEnd = end == std::string::npos ? consoleText.size() : end;
                const std::string line = consoleText.substr(begin, lineEnd - begin);
                const int severity = line.find("[ERROR]") != std::string::npos || line.find("error:") != std::string::npos ? 2 : line.find("[WARNING]") != std::string::npos ? 1 : 0;
                const size_t prefix = line.size() >= 14 && line[0] == '[' && line[13] == ']' ? begin + 14 : begin;
                size_t pos = begin;
                do {
                    const char* first = consoleText.c_str() + pos;
                    const char* last = consoleText.c_str() + lineEnd;
                    const char* wrap = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), first, last, width);
                    size_t next = size_t(wrap - consoleText.c_str());
                    if (next <= pos && pos < lineEnd) next = pos + 1;
                    consoleLines.push_back({pos, next, prefix, logical, severity});
                    pos = next;
                    while (pos < lineEnd && consoleText[pos] == ' ') ++pos;
                } while (pos < lineEnd);
                begin = lineEnd + 1;
                ++logical;
            }
            wrappedConsoleRevision = consoleRevision;
            wrappedConsoleWidth = width;
        }
        const float lineHeight = ImGui::GetTextLineHeight() * 1.3f;
        const auto logDim = theme().palette.light ? gui2::rgb(0x8fa0b0) : theme().palette.textDim;
        const auto logError = gui2::rgb(0xff9393);
        const auto logWarning = gui2::rgb(0xe8c08a);
        auto selectionBand = theme().palette.consoleText;
        selectionBand.w = .14f;
        const auto& io = ImGui::GetIO();
        const auto origin = ImGui::GetCursorScreenPos();
        const auto windowPos = ImGui::GetWindowPos();
        const auto windowSize = ImGui::GetWindowSize();
        const bool hovered = ImGui::IsWindowHovered();
        const bool overScrollbar = io.MousePos.x >= windowPos.x + windowSize.x - ImGui::GetStyle().ScrollbarSize;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            consoleScrollbarDrag = hovered && overScrollbar && ImGui::GetScrollMaxY() > 0;
            if (hovered && !overScrollbar) {
                ImGui::SetWindowFocus();
                const auto row = hubConsole::Selection::hitTest(io.MousePos.y - origin.y, lineHeight, consoleLines.size(), false);
                if (row) {
                    followLatest = false;
                    consoleSelection.select(consoleLines[*row].logical, io.KeyShift);
                    consoleSelection.dragging = true;
                } else consoleSelection.clear();
            } else if (!consoleScrollbarDrag && !interactingWithCopy) consoleSelection.clear();
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            consoleScrollbarDrag = false;
            consoleSelection.dragging = false;
        }
        if (consoleSelection.dragging) {
            const auto row = hubConsole::Selection::hitTest(io.MousePos.y - origin.y, lineHeight, consoleLines.size(), true);
            if (row) consoleSelection.select(consoleLines[*row].logical, true);
            const float top = windowPos.y + ImGui::GetStyle().WindowPadding.y;
            const float bottom = windowPos.y + windowSize.y - ImGui::GetStyle().WindowPadding.y;
            const float distance = io.MousePos.y < top ? io.MousePos.y - top : io.MousePos.y > bottom ? io.MousePos.y - bottom : 0;
            if (distance != 0) {
                if (distance < 0) followLatest = false;
                ImGui::SetScrollY(ImGui::GetScrollY() + distance * io.DeltaTime * 10);
                redraw();
            }
        }
        if (ImGui::IsWindowFocused() && !io.WantTextInput) {
#ifdef __APPLE__
            const bool shortcut = io.KeySuper;
#else
            const bool shortcut = io.KeyCtrl;
#endif
            if (shortcut && ImGui::IsKeyPressed(ImGuiKey_A, false)) {
                consoleSelection.selectAll();
                if (consoleSelection.exists()) followLatest = false;
            }
            if (shortcut && ImGui::IsKeyPressed(ImGuiKey_C, false) && consoleSelection.exists())
                copyText(hubConsole::copyText(consoleText, consoleSelection.range()));
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) consoleSelection.clear();
        }
        if (consoleText.empty()) ImGui::TextColored(logDim, "%s", text("common.no_operations"));
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(consoleLines.size()), lineHeight);
        while (clipper.Step()) for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
            const auto& line = consoleLines[i];
            const auto color = line.severity == 2 ? logError : line.severity == 1 ? logWarning : theme().palette.consoleText;
            const auto pos = ImGui::GetCursorScreenPos();
            auto* draw = ImGui::GetWindowDrawList();
            if (consoleSelection.contains(line.logical))
                draw->AddRectFilled(pos, ImVec2(pos.x + ImGui::GetContentRegionAvail().x, pos.y + lineHeight),
                                    ImGui::GetColorU32(selectionBand));
            const char* first = consoleText.c_str() + line.begin;
            const char* last = consoleText.c_str() + line.end;
            if (line.prefix > line.begin) {
                const char* prefixEnd = consoleText.c_str() + (std::min)(line.prefix, line.end);
                draw->AddText(pos, ImGui::GetColorU32(logDim), first, prefixEnd);
                const float offset = ImGui::CalcTextSize(first, prefixEnd).x;
                draw->AddText(ImVec2(pos.x + offset, pos.y), ImGui::GetColorU32(color), prefixEnd, last);
            } else draw->AddText(pos, ImGui::GetColorU32(color), first, last);
            ImGui::Dummy(ImVec2(0, lineHeight));
        }
        const bool scrolledUp = (ImGui::IsWindowHovered() && io.MouseWheel > 0)
            || (consoleScrollbarDrag && ImGui::IsMouseDragging(ImGuiMouseButton_Left) && io.MouseDelta.y < 0);
        if (!resumed && scrolledUp) followLatest = false;
        // Scrolling back down to the end resumes following, like a terminal.
        if (followLatest) consoleAway = false;
        else if (ImGui::GetScrollY() < ImGui::GetScrollMaxY() - 1) consoleAway = true;
        else if (consoleAway && !scrolledUp) { followLatest = true; consoleAway = false; }
        if (followLatest) ImGui::SetScrollHereY(1.0f);
        ImGui::EndChild();
        ImGui::PopFont();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(4);
        if (openCopy) ImGui::OpenPopup("##console-copy");
        ImGui::SetNextWindowPos(copyAnchor, ImGuiCond_Appearing, ImVec2(1, 0));
        if (beginCompactContextMenu("##console-copy", false)) {
            ImGui::TextColored(theme().palette.textDim, "%s", text("monitor.copy"));
            if (consoleSelection.exists()) {
                char label[128];
                std::snprintf(label, sizeof(label), text("monitor.copy_selection"), consoleSelection.lineCount());
                if (ImGui::Selectable(label)) copyText(hubConsole::copyText(consoleText, consoleSelection.range()));
            }
            if (ImGui::Selectable(text("monitor.copy_10"))) copyText(hubConsole::lastLines(consoleText, 10));
            if (ImGui::Selectable(text("monitor.copy_100"))) copyText(hubConsole::lastLines(consoleText, 100));
            if (ImGui::Selectable(text("monitor.copy_all"))) copyText(hubConsole::copyText(consoleText, {0, consoleText.size()}));
            endCompactContextMenu(true);
        }
        endCard(false);
    }
    void recovery() {
        if (!updateAdvice) return;
        wrapped(updateAdvice.detail.c_str());
        wrapped(text("common.recovery"));
        ImGui::BeginDisabled(busy() || project.path.empty());
        if (button("common.update") && !loadingProject()) {
            useFallback();
            auto input = updateInput();
            input.fetchVersion = true;
            status = text("update.status");
            start([this, input] { return projectOps::update(input, callback()); });
        }
        ImGui::EndDisabled();
        caption("advanced.update_hint");
    }
    static std::string sampleText(std::optional<double> value) {
        if (!value) return text("monitor.unavailable_value");
        char buffer[64];
        std::snprintf(buffer, sizeof(buffer), "%.1f", *value);
        return buffer;
    }
    static std::string growthText(const projectOps::MemoryGrowthAlert& growth) {
        char buffer[128];
        std::snprintf(buffer, sizeof(buffer), text("monitor.compact_growth"), growth.riseMB, growth.windowMinutes);
        std::string result = buffer;
        if (growth.hoursToExhaust && *growth.hoursToExhaust < 24) {
            if (*growth.hoursToExhaust < 1)
                std::snprintf(buffer, sizeof(buffer), text("monitor.free_minutes"), *growth.hoursToExhaust * 60);
            else std::snprintf(buffer, sizeof(buffer), text("monitor.free_hours"), *growth.hoursToExhaust);
            result += buffer;
        }
        return result;
    }
    static void growthBadge(const projectOps::MemoryGrowthAlert& growth) {
        const auto label = growthText(growth);
        gui2::warningBadge(label.c_str(), growth.hoursToExhaust && *growth.hoursToExhaust < 1);
    }
    enum class GraphMetric { Cpu, Memory, Fps, User };
    static constexpr double frameHitchWarningMs = 50.0;
    void graph(const std::string& name, const projectOps::MonitorSeries& series, double elapsed,
               GraphMetric metric, std::optional<projectOps::MemoryGrowthAlert> growth = {}, bool timeAxis = false,
               std::optional<double> maxFrameMs = {}, const std::map<uint64_t, projectOps::MonitorSeries>* threads = nullptr) {
        gui2::pushMono(1.f);
        const auto latest = series.empty() ? std::nullopt : series.back().value;
        const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
        ImGui::PushFont(gui2::draftSans, ImGui::GetStyle().FontSizeBase * .85f);
        ImGui::TextColored(theme().palette.textDim, "%s", name.c_str());
        ImGui::PopFont();
        if (metric == GraphMetric::Memory && ImGui::IsItemHovered()) tooltip(text("monitor.memory_tip"));
        if (metric == GraphMetric::Cpu && ImGui::IsItemHovered()) tooltip(text("monitor.cpu_tip"));
        if (maxFrameMs) {
            ImGui::SameLine();
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .8f);
            ImGui::TextColored(*maxFrameMs > frameHitchWarningMs ? theme().palette.warning : theme().palette.textDim,
                               text("monitor.max_frame"), *maxFrameMs);
            if (ImGui::IsItemHovered()) tooltip(text("monitor.max_frame_tooltip"));
            ImGui::PopFont();
        }
        const auto value = latest ? sampleText(latest) : std::string(text("monitor.compact_missing"));
        ImGui::SameLine(right - ImGui::CalcTextSize(value.c_str()).x);
        if (latest) ImGui::TextUnformatted(value.c_str());
        else {
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
            ImGui::TextColored(theme().palette.textDim, "%s", value.c_str());
            ImGui::PopFont();
        }
        // The badge gets its own row so it never collides with the value in a narrow column.
        if (growth) {
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
            growthBadge(*growth);
            ImGui::PopFont();
        }
        const auto origin = ImGui::GetCursorScreenPos();
        const float fontSize = ImGui::GetFontSize() * theme().shape.graphLabelScale;
        const ImVec2 size(ImGui::GetContentRegionAvail().x, graphHeight);
        ImGui::InvisibleButton(((metric == GraphMetric::User ? "##user-plot-" : "##plot-") + (metric == GraphMetric::Memory ? std::string("memory") : name)).c_str(), ImVec2(size.x, size.y + (timeAxis ? fontSize + 5 : 0)));
        auto* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y),
            ImGui::GetColorU32(theme().palette.inset),
            theme().shape.insetRounding);
        std::optional<double> lowValue, highValue;
        for (const auto& point : series) if (point.value) {
            lowValue = lowValue ? (std::min)(*lowValue, *point.value) : *point.value;
            highValue = highValue ? (std::max)(*highValue, *point.value) : *point.value;
        }
        double lo = 0, hi = 0;
        if (metric == GraphMetric::Cpu) hi = (std::max)(100.0, std::ceil(highValue.value_or(0) / 100) * 100);
        else if (metric == GraphMetric::Fps) hi = (std::max)(60.0, std::ceil(highValue.value_or(0) / 30) * 30);
        else if (metric == GraphMetric::Memory) hi = (std::max)(50.0, std::ceil(highValue.value_or(0) * 1.25 / 50) * 50);
        else {
            lo = (std::min)(0.0, lowValue.value_or(0));
            hi = highValue.value_or(0);
            const double pad = hi > lo ? (hi - lo) * .1 : (std::max)(.1, std::abs(hi) * .1);
            lo -= pad;
            hi += pad;
            auto [it, inserted] = graphRanges.try_emplace(name, lo, hi);
            if (!inserted) {
                it->second.first = (std::min)(it->second.first, lo);
                it->second.second = (std::max)(it->second.second, hi);
            }
            lo = it->second.first;
            hi = it->second.second;
        }
        // Keep the metric's range rule, rounding user ranges outward to integer steps.
        double step = metric == GraphMetric::Fps ? 30 : 50;
        if (metric == GraphMetric::User) {
            const double raw = (std::max)(1.0, (hi - lo) / 2);
            const double scale = std::pow(10.0, std::floor(std::log10(raw)));
            const double unit = raw / scale;
            step = (unit <= 1 ? 1 : unit <= 2 ? 2 : unit <= 5 ? 5 : 10) * scale;
            lo = std::floor(lo / step) * step;
            hi = std::ceil(hi / step) * step;
        }
        const auto axisText = [](double v) {
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "%.0f", v == 0 ? 0 : v);
            return std::string(buffer);
        };
        const auto textWidth = [&](const std::string& label) {
            return ImGui::GetFont()->CalcTextSizeA(fontSize, FLT_MAX, 0, label.c_str()).x;
        };
        const float gutter = (std::max)(32.0f, (std::max)(textWidth(axisText(lo)), textWidth(axisText(hi))) + 12);
        const float left = origin.x + gutter;
        const float rightEdge = origin.x + size.x - 6;
        const auto y = [&](double v) { return origin.y + size.y - fontSize * .5f - 2
            - float((v - lo) / (hi - lo)) * (size.y - fontSize - 4); };
        const auto guideColor = ImGui::GetColorU32(theme().palette.graphGuide);
        const auto labelColor = ImGui::GetColorU32(gui2::alpha(theme().palette.textDim, .8f));
        const auto tick = [&](double v) {
            const auto label = axisText(v);
            draw->AddText(ImGui::GetFont(), fontSize,
                ImVec2(left - 6 - textWidth(label), y(v) - fontSize * .5f), labelColor, label.c_str());
            draw->AddLine(ImVec2(left, y(v)), ImVec2(rightEdge, y(v)), guideColor, 1);
        };
        tick(lo);
        // CPU above one core keeps its guide at 100: one thread reaching it is the thing to see.
        const double middle = metric == GraphMetric::Cpu ? (hi > 100 ? 100 : 50) : std::round((lo + hi) / (2 * step)) * step;
        if (middle > lo && middle < hi) tick(middle);
        tick(hi);
        const double end = (std::max)(1.0, elapsed);
        const double span = (std::min)(120.0, end);
        // Elapsed seconds stay at fixed 30-second boundaries as the window scrolls.
        for (double time = std::ceil((end - span) / 30) * 30; time <= end; time += 30) {
            const float x = left + float((time - end + span) / span) * (rightEdge - left);
            draw->AddLine(ImVec2(x, y(hi)), ImVec2(x, y(lo)), guideColor, 1);
            if (!timeAxis) continue;
            const auto label = axisText(time) + "s";
            const float labelX = (std::clamp)(x - textWidth(label) * .5f, left, rightEdge - textWidth(label));
            draw->AddLine(ImVec2(x, origin.y + size.y - 2), ImVec2(x, origin.y + size.y + 2), guideColor, 1);
            draw->AddText(ImGui::GetFont(), fontSize, ImVec2(labelX, origin.y + size.y + 4),
                labelColor, label.c_str());
        }
        const auto xAt = [&](double time) { return left + float((time - end + span) / span) * (rightEdge - left); };
        if (threads) {
            // The busiest thread at each poll, filled from 0: how close one thread is to a
            // whole core. Spans at or near 100 turn the warning colour, so a thread pinned at
            // a core stays visible even on the 100 guide.
            std::map<double, double> busiest;
            for (const auto& [id, thread] : *threads)
                for (const auto& point : thread)
                    if (point.value) {
                        auto& value = busiest[point.time];
                        value = (std::max)(value, (std::min)(*point.value, hi));
                    }
            constexpr double pinned = 95;
            const auto calmFill = ImGui::GetColorU32(gui2::alpha(theme().palette.text, .10f));
            const auto pinnedFill = ImGui::GetColorU32(gui2::alpha(theme().palette.warning, .45f));
            const float base = y(lo);
            // Without fill antialiasing, neighbouring quads meet without a visible seam.
            const auto drawFlags = draw->Flags;
            draw->Flags &= ~ImDrawListFlags_AntiAliasedFill;
            for (auto it = busiest.begin(); it != busiest.end() && std::next(it) != busiest.end(); ++it) {
                const auto next = std::next(it);
                const float x0 = xAt(it->first), x1 = xAt(next->first);
                if (x1 <= left) continue;
                const bool hot = it->second >= pinned && next->second >= pinned;
                draw->AddQuadFilled(ImVec2(x0, y(it->second)), ImVec2(x1, y(next->second)),
                    ImVec2(x1, base), ImVec2(x0, base), hot ? pinnedFill : calmFill);
            }
            draw->Flags = drawFlags;
            // Each thread as a thin faint line over the fill.
            const auto threadColor = ImGui::GetColorU32(gui2::alpha(theme().palette.text, .28f));
            for (const auto& [id, thread] : *threads) {
                // Idle threads would stack into one bright line at 0.
                if (std::none_of(thread.begin(), thread.end(), [](const auto& point) { return point.value && *point.value >= 1; })) continue;
                std::optional<ImVec2> last;
                for (const auto& point : thread) {
                    if (!point.value) { last.reset(); continue; }
                    const ImVec2 position(xAt(point.time), y((std::min)(*point.value, hi)));
                    if (last) draw->AddLine(*last, position, threadColor, 1);
                    last = position;
                }
            }
        }
        bool previousValid = false, started = false;
        ImVec2 previous;
        for (const auto& point : series) {
            if (!point.value) { previousValid = false; continue; }
            const ImVec2 position(left + float((point.time - end + span) / span) * (rightEdge - left), y(*point.value));
            if (previousValid) draw->AddLine(previous, position, ImGui::GetColorU32(theme().palette.graphLine), 2);
            // Only the first sample reaches back to the left edge; after a gap (a reload, a stall)
            // the line resumes at the sample.
            else if (!started && position.x > left) draw->AddLine(ImVec2(left, position.y), position, ImGui::GetColorU32(theme().palette.graphLine), 2);
            started = true;

            previous = position;
            previousValid = true;
        }
        if (previousValid) draw->AddCircleFilled(previous, 3, ImGui::GetColorU32(theme().palette.graphLine));
        ImGui::PopFont();
    }
    // HEALTH is not remembered: it starts open, except on a low, narrow window.
    bool defaultHealthOpen() {
        auto* window = getWindow();
        return !(window && window->getWidth() < monitorSplitWidth * frameZoom() && window->getHeight() < 640);
    }
    void monitorGraphs(bool wide = false) {
        if (!frameMonitor) { caption("monitor.off"); return; }
        gui2::prepareStackedCaption();
        const auto& data = *frameMonitor;
        bool appStarted = false;
        {
            std::lock_guard<std::mutex> lock(logMutex);
            appStarted = runStarted.has_value();
        }
        const bool waiting = operation.valid() && !appStarted;
        // Narrow: collapsed while building, then the project's default once the app runs.
        if (!wide && operation.valid() && !healthManualDuringRun) healthOpen = appStarted && defaultHealthOpen();
        // No run has produced a sample (e.g. the build failed): show the one-line form, not two empty plots.
        const bool healthShown = healthOpen && (data.lastSample || operation.valid());
        using State = projectOps::MonitorSnapshot::State;
        const char* state = waiting ? "monitor.waiting_app" : data.state == State::Connected ? "monitor.connected" :
            data.state == State::Unavailable ? "monitor.unavailable" :
            data.state == State::Exited ? "monitor.exited" : "monitor.connecting";
        const auto color = waiting ? theme().palette.textDim : data.state == State::Connected ? theme().palette.success :
            data.state == State::Unavailable ? theme().palette.failure :
            data.state == State::Exited ? theme().palette.textDim : theme().palette.warning;
        const auto fontHeight = [](float scale) {
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * scale);
            const float height = ImGui::GetTextLineHeight();
            ImGui::PopFont();
            return height;
        };
        const float spacing = 3.0f, graphGap = 10.0f;
        const float valueHeight = ImGui::GetTextLineHeight();
        const float titleHeight = fontHeight(.85f);
        const float captionHeight = fontHeight(.8f);
        const float axisHeight = fontHeight(theme().shape.graphLabelScale);
        const float headerHeightMeasured = gui2::headerRowHeight();
        const bool showState = waiting || data.state == State::Connecting || data.state == State::Unavailable;
        const bool stale = data.lastSample && data.state != State::Exited && data.elapsed - *data.lastSample > 3;
        const float stateHeight = showState ? valueHeight : (stale ? captionHeight : 0);
        const float graphTitleHeight = (std::max)(titleHeight, valueHeight);
        const float memoryTitleHeight = graphTitleHeight
            + (data.memoryGrowth ? fontHeight(theme().shape.captionScale) + 6 + spacing : 0);
        if (data.queue && *data.queue > 0) { if (!queueSince) queueSince = ImGui::GetTime(); }
        else queueSince.reset();
        const bool showQueue = queueSince && ImGui::GetTime() - *queueSince >= 1.0;
        const float count = float(2 + data.graphs.size() + (data.cpuSeen ? 1 : 0));
        // Graphs grow with the frames, so axis labels in large text keep their room.
        const float minGraph = 60.0f * frameZoom();
        float rowsHeight = theme().shape.cardPadding.y * 2 + headerHeightMeasured + spacing
            + (stateHeight > 0 ? stateHeight + spacing : 0)
            + memoryTitleHeight + (count - 1) * graphTitleHeight
            + count * (minGraph + spacing * 2) + axisHeight + 5
            + (count - 1) * (graphGap - spacing) + (showQueue ? captionHeight + spacing : 0);
        for (const auto& entry : data.values) {
            if (!entry.contains("value")) continue;
            const auto value = entry["value"].is_string() ? entry["value"].get<std::string>() : entry["value"].dump();
            const auto line = entry["name"].get<std::string>() + "  " + value;
            const float width = (std::max)(1.0f, ImGui::GetContentRegionAvail().x - theme().shape.cardPadding.x * 2);
            rowsHeight += ImGui::CalcTextSize(line.c_str(), nullptr, false, width).y + spacing;
        }
        const bool inlineActions = healthShown;
        rowsHeight += (inlineActions ? gui2::contentTopY() : gui2::afterHeaderActionsY()) - theme().shape.cardPadding.y - headerHeightMeasured;
        graphHeight = wide ? (std::clamp)(minGraph + (ImGui::GetContentRegionAvail().y - rowsHeight) / count, minGraph, 180.0f * frameZoom()) : minGraph;
        const float height = wide ? gui2::fillHeight() : 0;
        gui2::beginCaptionCard("##monitor-graphs", height);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 3));
        const auto header = ImGui::GetCursorScreenPos();
        const float headerWidth = ImGui::GetContentRegionAvail().x;
        ImGui::BeginGroup();
        sectionHeader("monitor.health");
        ImGui::EndGroup();
        const float labelWidth = ImGui::GetItemRectSize().x;
        const bool captionClicked = inlineActions && ImGui::IsItemClicked();
        const auto logPath = projectOps::runMonitorLogPath(project.path);
        std::error_code logError;
        const bool showLog = (!operation.valid() || appStarted) && fs::is_regular_file(logPath, logError);
        const float scale = gui2::buttonScale;
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        gui2::pushMono(scale, true);
        const float logWidth = showLog ? ImGui::CalcTextSize(text("hub.last_log")).x
            + 2 * logButtonPadding + gap : 0;
        ImGui::PopFont();
        auto healthActions = [&](float right, float rowY, float hitTop, float rowHeight) {
            const float hitHeight = rowY + rowHeight - hitTop;
            const float linkX = right - 18 - logWidth;
            bool toggleHealth = captionClicked;
            if (!inlineActions) {
                ImGui::SetCursorScreenPos({header.x, hitTop});
                toggleHealth = ImGui::InvisibleButton("##health-toggle", {showLog ? labelWidth : headerWidth, hitHeight});
            }
            if (showLog) {
                gui2::pushMono(scale, true);
                ImGui::SetCursorScreenPos({linkX, rowY + (rowHeight - ImGui::GetTextLineHeight()) * .5f});
                ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.accentText);
                if (logButton(scale) && !openLog.valid())
                    openLog = detachedFuture("hub-log", [logPath] { return projectHub::openFile(logPath); });
                ImGui::PopStyleColor();
                ImGui::PopFont();
            }
            if (showLog || inlineActions) {
                ImGui::SetCursorScreenPos({right - 18, hitTop});
                toggleHealth |= ImGui::InvisibleButton("##health-toggle-right", {18, hitHeight});
            }
            if (toggleHealth) {
                if (operation.valid()) healthManualDuringRun = true;
                if (!healthShown) healthOpen = false; // Collapsed for lack of a sample: a click opens it.
                healthOpen = !healthOpen;
            }
            const ImVec2 chevron(right - 7, rowY + rowHeight * .5f - 2);
            auto* draw = ImGui::GetWindowDrawList();
            const auto chevronColor = ImGui::GetColorU32(theme().palette.textDim);
            if (healthShown) {
                draw->AddLine(ImVec2(chevron.x - 4, chevron.y - 2), ImVec2(chevron.x, chevron.y + 2), chevronColor, 1.5f);
                draw->AddLine(ImVec2(chevron.x, chevron.y + 2), ImVec2(chevron.x + 4, chevron.y - 2), chevronColor, 1.5f);
            } else {
                draw->AddLine(ImVec2(chevron.x - 2, chevron.y - 4), ImVec2(chevron.x + 2, chevron.y), chevronColor, 1.5f);
                draw->AddLine(ImVec2(chevron.x + 2, chevron.y), ImVec2(chevron.x - 2, chevron.y + 4), chevronColor, 1.5f);
            }
        };
        if (!inlineActions) {
            healthActions(header.x + headerWidth, ImGui::GetWindowPos().y + gui2::headerRowY(),
                ImGui::GetWindowPos().y + theme().shape.childBorder, headerHeightMeasured);
        }
        ImGui::SetCursorPosY(inlineActions ? gui2::contentTopY() : gui2::afterHeaderActionsY());
        if (!healthShown) gui2::pushMono(theme().shape.captionScale);
        if (!healthShown || showState) {
            const auto dot = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(dot.x + 4, dot.y + ImGui::GetTextLineHeight() * .5f), 4, ImGui::GetColorU32(waiting ? gui2::alpha(color, .6f) : color));
            ImGui::Dummy(ImVec2(8, ImGui::GetTextLineHeight()));
            if (showState) {
                ImGui::SameLine();
                ImGui::TextColored(color, "%s", text(state));
            }
        }
        if (!healthShown) {
            const auto integer = [](const projectOps::MonitorSeries& series) {
                if (series.empty() || !series.back().value) return std::string(text("monitor.compact_missing"));
                char value[32];
                std::snprintf(value, sizeof(value), "%.0f", *series.back().value);
                return std::string(value);
            };
            ImGui::SameLine();
            if (data.cpuSeen) {
                ImGui::Text(text("monitor.compact_cpu"), integer(data.cpu).c_str());
                ImGui::SameLine(0, 0);
            }
            ImGui::Text(text("monitor.compact_metrics"), integer(data.memory).c_str(), integer(data.fps).c_str());
            if (auto growth = data.memoryGrowth) {
                ImGui::SameLine();
                growthBadge(*growth);
            }
            ImGui::PopFont();
            ImGui::PopStyleVar();
            endCard(!wide);
            return;
        }
        if (stale) {
            if (showState) ImGui::SameLine();
            ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .8f);
            ImGui::TextColored(theme().palette.textDim, "%s %.0fs", text("monitor.sample_age"), data.elapsed - *data.lastSample);
            ImGui::PopFont();
        }
        if (data.cpuSeen) {
            graph(text("monitor.cpu"), data.cpu, data.elapsed, GraphMetric::Cpu, {}, false, {}, &data.cpuThreads);
            ImGui::Dummy(ImVec2(0, graphGap - 2 * spacing));
        }
        std::string memoryTitle = text("monitor.memory_mb");
        if (data.memoryKind != projectOps::MonitorSnapshot::MemoryKind::Unknown)
            memoryTitle += std::string(" · ") + text(data.memoryKind == projectOps::MonitorSnapshot::MemoryKind::Private ? "monitor.memory_private" : "monitor.memory_rss");
        if (inlineActions) {
            const auto start = ImGui::GetCursorScreenPos();
            gui2::pushMono(1.f);
            const auto latest = data.memory.empty() ? std::nullopt : data.memory.back().value;
            const auto value = latest ? sampleText(latest) : std::string(text("monitor.compact_missing"));
            const float right = start.x + ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(value.c_str()).x - gap;
            ImGui::PopFont();
            ImGui::PushFont(gui2::draftSans, ImGui::GetStyle().FontSizeBase * .85f);
            const bool fits = start.x + ImGui::CalcTextSize(memoryTitle.c_str()).x + gap <= right - 18 - logWidth;
            ImGui::PopFont();
            healthActions(fits ? right : start.x + ImGui::GetContentRegionAvail().x, start.y, start.y, graphTitleHeight);
            ImGui::SetCursorScreenPos({start.x, fits ? start.y : start.y + graphTitleHeight + spacing});
        }
        graph(memoryTitle, data.memory, data.elapsed, GraphMetric::Memory, data.memoryGrowth);
        ImGui::Dummy(ImVec2(0, graphGap - 2 * spacing));
        graph(text("monitor.fps"), data.fps, data.elapsed, GraphMetric::Fps, {}, data.graphs.empty(), data.maxFrameMs);
        ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * .8f);
        ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.textDim);
        if (showQueue) ImGui::Text("%s %.0f", text("monitor.queue"), *data.queue);
        ImGui::PopStyleColor();
        ImGui::PopFont();
        for (const auto& [name, series] : data.graphs) {
            ImGui::Dummy(ImVec2(0, graphGap - 2 * spacing));
            graph(name, series, data.elapsed, GraphMetric::User, {}, name == data.graphs.rbegin()->first);
        }
        for (const auto& entry : data.values) {
            if (!entry.contains("value")) continue;
            const auto value = entry["value"].is_string() ? entry["value"].get<std::string>() : entry["value"].dump();
            ImGui::TextWrapped("%s  %s", entry["name"].get<std::string>().c_str(), value.c_str());
        }
        ImGui::PopStyleVar();
        endCard(!wide);
    }
    void monitorSummary() {
        BuildOutputFilter::Progress progress;
        projectOps::OperationPhase current;
        std::optional<std::chrono::steady_clock::time_point> started;
        {
            std::lock_guard<std::mutex> lock(logMutex);
            progress = buildProgress;
            current = phase;
            started = runStarted;
        }
        ImGui::PushFont(gui2::draftSans, ImGui::GetStyle().FontSizeBase * theme().shape.titleScale);
        if (failed) ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.failure);
        const int headlineLines = wrapped(openingShown && loadingProject() ? text("hub.opening") : status);
        if (failed) ImGui::PopStyleColor();
        const float headlineY = ImGui::GetItemRectMin().y;
        const float headlineHeight = ImGui::GetItemRectSize().y;
        ImGui::PopFont();
        if (operation.valid() && current == projectOps::OperationPhase::Running && started && cancel && !cancel->stopRequested()) {
            const auto elapsed = formatElapsed(std::chrono::duration<double>(std::chrono::steady_clock::now() - *started).count());
            gui2::pushMono(theme().shape.captionScale);
            const float timeWidth = ImGui::CalcTextSize(elapsed.c_str()).x;
            ImGui::PopFont();
            const float nextX = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x;
            const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            if (headlineLines == 1 && nextX + timeWidth <= right) {
                ImGui::SameLine();
                ImGui::SetCursorScreenPos(ImVec2(nextX, headlineY + (headlineHeight - ImGui::GetStyle().FontSizeBase * theme().shape.captionScale) * .5f));
            }
            gui2::pushMono(theme().shape.captionScale);
            ImGui::TextColored(theme().palette.textDim, "%s", elapsed.c_str());
            ImGui::PopFont();
        }
        if (operation.valid() && sdkPrompt.pending() && cancel && !cancel->stopRequested()) {
            // Consent is still part of starting the build, before SDK progress.
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, gui2::corner(5));
            ImGui::ProgressBar(0.f, ImVec2(-1, 10), "");
            ImGui::PopStyleVar();
        } else if (operation.valid() && sdkAcquiring && cancel && !cancel->stopRequested()) {
            gui2::SdkProgress progress;
            { std::lock_guard<std::mutex> lock(logMutex); progress = sdkProgress; }
            // CMake reports no extraction percentage. Count only fully
            // unpacked archives, without estimating work inside this archive.
            const float fraction = progress.unpacking ? float(progress.archive - 1) / progress.count
                                                      : progress.percent / 100.f;
            ImGui::ProgressBar(fraction, ImVec2(-1, 10), "");
            char label[256];
            std::snprintf(label, sizeof(label), text(progress.unpacking ? "sdk.unpacking" : "sdk.downloading"), progress.archive, progress.count);
            captionText(label);
        } else if (operation.valid() && cancel && current == projectOps::OperationPhase::Building && !cancel->stopRequested()) {
            // Follow the build tool's own percent, as the CLI's dots do: an
            // incremental build compiles a few of totalFiles, so a file ratio
            // would sit near zero until the end. The file ratio is only the
            // fallback for tools without a percent (Xcode).
            const bool toolPercent = progress.percent >= 0;
            if (toolPercent || progress.totalFiles > 0) {
                // Unknown total: say only how many files compiled.
                const char* countsKey = !toolPercent ? "monitor.progress" : progress.totalFiles > 0 ? "monitor.progress_percent"
                    : progress.compiledFiles == 1 ? "monitor.progress_percent_one" : "monitor.progress_percent_unknown";
                std::string counts = text(countsKey);
                const auto fill = [&](const char* key, long value) {
                    const auto at = counts.find(key);
                    if (at != std::string::npos) counts.replace(at, std::strlen(key), std::to_string(value));
                };
                fill("{percent}", progress.percent);
                fill("{compiledFiles}", progress.compiledFiles);
                fill("{totalFiles}", progress.totalFiles);
                const float fraction = toolPercent ? progress.percent / 100.0f
                                                   : float(progress.compiledFiles) / float(progress.totalFiles);
                ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, gui2::corner(5));
                ImGui::ProgressBar((std::min)(1.0f, fraction), ImVec2(-1, 10), "");
                ImGui::PopStyleVar();
                captionText(counts);
            } else {
                // Unknown totals stay indeterminate; never infer counts from screen dots.
                const char* frames[] = {"|", "/", "-", "\\"};
                ImGui::TextUnformatted(frames[int(ImGui::GetTime() * 5) % 4]);
            }
        }
        if (operation.valid()) {
            if (!cancel) wrapped(text("update.no_cancel"));
            if (cancel && cancel->state() == projectOps::ProcessState::StillRunning) {
                if (!forceDeclined) {
                    wrapped(text("monitor.force_prompt"));
                    if (button("monitor.wait")) {
                        forceDeclined = true;
                        status = text("monitor.waiting");
                    }
                    ImGui::SameLine();
                }
                if (dangerButton("monitor.force")) cancel->forceStop();
            }
        } else {
            if (ranApp) {
                std::string summary = text("monitor.run_time");
                summary += formatElapsed(runSeconds);
                if (frameMonitor) {
                    const auto& data = *frameMonitor;
                    summary = formatElapsed(runSeconds) + " | " + sampleText(data.firstMemory)
                        + " -> " + sampleText(data.lastMemory) + " MB";
                    // No valid sample (e.g. ended during startup): no fps part at all.
                    if (data.averageFps) summary += " | " + sampleText(data.averageFps) + " " + text("monitor.average_fps");
                }
                ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * theme().shape.captionScale);
                ImGui::PushStyleColor(ImGuiCol_Text, theme().palette.textDim);
                size_t start = 0;
                while (start < summary.size()) {
                    const size_t separator = summary.find(" | ", start);
                    const std::string part = summary.substr(start, separator == std::string::npos ? separator : separator - start);
                    if (start > 0 && ImGui::GetItemRectMax().x + ImGui::CalcTextSize((std::string(" | ") + part).c_str()).x <= ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x) {
                        ImGui::SameLine(0, 0);
                        ImGui::TextUnformatted(" | ");
                        ImGui::SameLine(0, 0);
                    }
                    ImGui::TextUnformatted(part.c_str());
                    if (separator == std::string::npos) break;
                    start = separator + 3;
                }
                ImGui::PopStyleColor();
                ImGui::PopFont();
            }
        }
        if (!completionMessage.empty()) {
            const float height = (std::min)(5, (std::max)(1, inputTextLines(completionMessage, ImGui::GetContentRegionAvail().x - 24))) * ImGui::GetTextLineHeight() + 14;
            readOnlyText("##completion", completionMessage, ImVec2(-FLT_MIN, height));
        }
        if (failed) {
            const auto& message = activeTarget == Target::Native && !progress.firstError.empty() ? progress.firstError : failureMessage;
            // Display only: build.log keeps the full paths.
            if (diagnosticSource != message) {
                diagnosticSource = message;
                diagnostic = asciiQuotes(homeShortened(message));
                diagnosticFile.clear();
                diagnosticLine = 0;
                // The error's file and line, from the original (not the home-shortened) text.
                if (const auto location = diagnosticLocation(message); location.line > 0) {
                    fs::path file = utf8ToPath(location.path);
                    if (file.is_relative()) file = utf8ToPath(project.path) / file;
                    std::error_code exists;
                    if (fs::is_regular_file(file, exists)) { diagnosticFile = pathToUtf8(file); diagnosticLine = location.line; }
                }
            }
            const ImVec2 padding(12, 7);
            // InputText reserves scrollbar width even when the scrollbar is hidden.
            const float wrapWidth = ImGui::GetContentRegionAvail().x - padding.x - ImGui::GetStyle().ScrollbarSize;
            const int lines = inputTextLines(diagnostic, wrapWidth);
            const float height = (std::min)(5, (std::max)(1, lines)) * ImGui::GetTextLineHeight() + padding.y * 2;
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, theme().shape.insetRounding);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, theme().palette.failureSoft);
            ImGui::PushStyleColor(ImGuiCol_Border, theme().palette.failure);
            auto* child = readOnlyText("##failure", diagnostic, ImVec2(-FLT_MIN, height));
            if (child) {
                const auto p = child->Pos;
                child->DrawList->AddRectFilled(ImVec2(p.x + 3, p.y + theme().shape.insetRounding),
                    ImVec2(p.x + 7, p.y + height - theme().shape.insetRounding),
                    ImGui::GetColorU32(theme().palette.failure), gui2::corner(2));
            }
            ImGui::PopStyleColor(2);
            ImGui::PopStyleVar(3);
            if (child && !message.empty() && !diagnosticFile.empty() && diagnosticLine > 0
                && ImGui::IsMouseHoveringRect(child->Pos, ImVec2(child->Pos.x + child->Size.x, child->Pos.y + child->Size.y))
                && ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
                // A click opens the file at the error's line; a drag selects text instead, and a
                // double-click opens it once. MouseClickedCount is set only on the press frame, so
                // the release frame reads LastCount.
                const auto ide = project.presets.hasIde ? project.presets.ide : IdeType::CMakeOnly;
                const bool atLine = ide == IdeType::VSCode || ide == IdeType::Cursor;
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                tooltip(ide == IdeType::CMakeOnly ? std::string(text("profiler.open_source"))
                    : std::string(text("monitor.open_at_line")) + IdeHelper::getIdeName(ide) + (atLine ? " at line " + std::to_string(diagnosticLine) : ""));
                if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::GetIO().MouseClickedLastCount[0] == 1 && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left))
                    pendingOpens.emplace_back(diagnosticFile, diagnosticLine);
            }
            if (updateAdvice) recovery();
        }
    }
    void profilerCard(bool split, bool canSplit) {
        gui2::beginCaptionCard("##profiler-card", gui2::fillHeight());
        const char* tabs[] = {"monitor.console", "profiler.title", "structure.title"};
        const int active = split ? (monitorTab == 2 ? 1 : 0) : monitorTab;
        const int clicked = gui2::tabbedSectionHeader(tabs + (split ? 1 : 0), split ? 2 : 3, active);
        if (clicked >= 0) {
            const int next = clicked + (split ? 1 : 0);
            if (next != monitorTab) { monitorTab = next; savePreferences(); redraw(); }
        }
        profilerSplitIcon(canSplit, split);
        ImGui::SetCursorPosY(canSplit ? gui2::afterHeaderActionsY() : gui2::contentTopY());
        if (monitorTab == 2) {
            const auto& snapshot = frameMonitor;
            const auto files = includeGraphMonitor.snapshot();
            const bool previousFramework = structurePaneState.showFramework;
            const bool previousAllLinks = structurePaneState.allLinks;
            std::vector<std::string> overviewAddons;
            for (const auto& addon : addons) if (addon.explicitSelection) overviewAddons.push_back(addon.name);
            gui2::structurePane(structurePaneState, snapshot.get(), files.graph, files.classes, files.lifecycle,
                files.graph.status == projectOps::IncludeGraph::Status::ok || fs::exists(utf8ToPath(project.path) / ProjectGenerator::buildDirForPreset(
#if defined(__APPLE__)
                    "macos"
#elif defined(_WIN32)
                    "windows"
#else
                    "linux"
#endif
                )),
                files.revision, files.details, overviewAddons,
                [this](const std::string& id) {
                    if (runMonitor) {
                        profilerPaneState.view = 0; // Nodes
                        profilerPaneState.typeFilter.clear();
                        profilerPaneState.selected = id;
                        runMonitor->selectProfileNode(id);
                        monitorTab = 1;
                        savePreferences();
                        redraw();
                    }
                },
                [this](const std::string& path, int line) {
                    pendingOpens.emplace_back((utf8ToPath(project.path) / path).string(), line);
                },
                [this](const std::string& type) {
                    profilerPaneState.view = 1;
                    profilerPaneState.typeFilter.clear();
                    profilerPaneState.selected = type;
                    profilerPaneState.expandedClasses.insert(type);
                    monitorTab = 1;
                    savePreferences();
                    redraw();
                });
            if (previousFramework != structurePaneState.showFramework || previousAllLinks != structurePaneState.allLinks) savePreferences();
        } else {
            const auto files = includeGraphMonitor.snapshot();
            const auto pid = frameMonitor ? frameMonitor->pid : 0;
            if (sourcePid != pid || sourceProject != project.path) {
                sourceJobs.clear();
                sourceAddresses = std::make_shared<AddressLocations>();
                sourcePid = pid;
                sourceProject = project.path;
            }
            const auto ide = project.presets.hasIde ? project.presets.ide : IdeType::CMakeOnly;
            gui2::ProfilerSourceContext source;
            source.classFiles = &files.classes;
            source.openLabel = ide == IdeType::CMakeOnly ? text("profiler.open_source")
                : std::string(text("profiler.open_in")) + IdeHelper::getIdeName(ide);
            source.resolve = [this](gui2::SourceOpenRequest request) -> std::optional<gui2::SourceLocations> {
                if (request.files.empty() && (request.pid <= 0 || request.address.empty())) return gui2::SourceLocations{};
                const SourceKey key{request.pid, request.address + '\n' + request.module, request.files};
                auto [entry, inserted] = sourceJobs.try_emplace(key);
                if (inserted) entry->second.future = detachedFuture("hub-source", [request, projectPath = project.path, cache = sourceAddresses] {
                    gui2::SourceLocations result;
                    std::optional<std::pair<std::string, int>> location;
                    if (request.pid > 0 && !request.address.empty()) {
                        std::lock_guard lock(cache->mutex);
                        auto [address, fresh] = cache->locations.try_emplace(request.address + '\n' + request.module);
                        if (fresh) address->second = projectOps::locateAddress(request.pid, request.address);
                        location = address->second;
                    }
                    if (location) {
                        auto path = projectOps::findProjectSource(utf8ToPath(projectPath), location->first, request.files);
                        if (!path.empty()) result.emplace_back((utf8ToPath(projectPath) / path).string(), location->second);
                    }
                    if (result.empty()) for (const auto& path : request.files)
                        result.emplace_back((utf8ToPath(projectPath) / path).string(), 0);
                    return result;
                });
                return entry->second.result;
            };
            source.open = [this](const gui2::SourceLocations& locations) {
                for (const auto& location : locations) pendingOpens.push_back(location);
            };
            gui2::profilerPane(profilerPaneState, runMonitor.get(), frameMonitor.get(), activeTarget == Target::Native && !buildOnlyResult, profilerExecutable, source);
        }
        endCard(false);
    }
    void monitorView() {
        constexpr float monitorColumnWidth = 360.0f;
        const bool wide = ImGui::GetWindowWidth() >= monitorSplitWidth * frameZoom();
        const bool canSplit = wide && ImGui::GetWindowWidth() >= 1600;
        const bool split = canSplit && profilerSplit;
        if (split && monitorTab == 0) monitorTab = 1;
        if (runMonitor) {
            runMonitor->profileVisible(monitor && (monitorTab == 1 || (monitorTab == 2 && frameMonitor && frameMonitor->profile.running.value_or(false))), profilerPaneState.window, monitorTab == 2);
            runMonitor->profileTreeVisible(monitor && monitorTab == 1 && profilerPaneState.view == 2);
            runMonitor->profileThreadTrees(monitor && monitorTab == 1 && profilerPaneState.view == 2 ? profilerPaneState.openThreads : std::vector<std::string>{});
            runMonitor->structureVisible(monitor && monitorTab == 2 && structurePaneState.view != gui2::kStructureFiles);
        }
#if defined(__APPLE__)
        const auto preset = "macos";
#elif defined(_WIN32)
        const auto preset = "windows";
#else
        const auto preset = "linux";
#endif
        const auto projectDir = utf8ToPath(project.path);
        const auto target = profilerExecutable.empty() ? sanitizeProjectName(projectDir.filename().string()) : profilerExecutable;
        includeGraphMonitor.filesVisible(monitor && monitorTab == 2,
            projectDir, projectDir / ProjectGenerator::buildDirForPreset(preset), target);
        if (wide) ImGui::BeginChild("##monitor-column", ImVec2(monitorColumnWidth, 0));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + gui2::captionOffset());
        const bool hasGraphs = activeTarget == Target::Native && !buildOnlyResult && runMonitor;
        runSection(true, wide && !hasGraphs);
        if (wide) {
            if (hasGraphs) monitorGraphs(true);
            ImGui::EndChild();
            ImGui::SameLine(0, 0);
            gui2::bodyColumnRule(ImGui::GetCursorScreenPos().x);
            ImGui::BeginChild("##console-column", ImVec2(0, 0));
            if (split) {
                const float left = (std::max)(420.0f, (std::min)(ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x - 460.0f, (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * .5f));
                ImGui::BeginChild("##console-split", ImVec2(left, 0));
                console(true);
                ImGui::EndChild();
                ImGui::SameLine(0, 0);
                gui2::bodyColumnRule(ImGui::GetCursorScreenPos().x);
                ImGui::BeginChild("##profiler-split", ImVec2(0, 0));
                profilerCard(true, canSplit);
                ImGui::EndChild();
            } else if (monitorTab != 0) profilerCard(false, canSplit);
            else console(false, canSplit);
            ImGui::EndChild();
        } else {
            if (activeTarget == Target::Native && !buildOnlyResult) monitorGraphs();
            gui2::prepareStackedCaption();
            if (monitorTab != 0) profilerCard(false, canSplit);
            else console(false, canSplit);
        }
    }
    std::string failureMessage, diagnostic, diagnosticSource, diagnosticFile;
    int diagnosticLine = 0;

public:
    void setup() override {
        tcx::imgui::setup();
        exitListener = events().exitRequested.listen([this](ExitRequestEventArgs& args) {
            if (!busy()) return;
            args.cancel = true;
            closing = true;
            monitor = true;
            home = false;
            stop();
            if (!cancel) log(text("update.no_cancel"));
        });
        setIndependentFps(10, EVENT_DRIVEN);
        if (auto* window = getWindow()) window->setDrawWhileHidden(false);
        redrawListener = events().rawEvent.listen([this](const sapp_event& event) {
            if (event.type == SAPP_EVENTTYPE_MOUSE_MOVE || event.type == SAPP_EVENTTYPE_MOUSE_ENTER ||
                event.type == SAPP_EVENTTYPE_MOUSE_LEAVE) {
                if (hoverTimer) cancelAsyncTimer(hoverTimer);
                hoverTimer = 0;
                if (event.type != SAPP_EVENTTYPE_MOUSE_LEAVE)
                    hoverTimer = callAfterAsync(gui2::tooltipDelay + 0.02, [this] { runOnMainThread([this] { redraw(2); }); });
            }
            // ImGui spreads a batch (move, press, release) over frames, and a click
            // changes state that only the next frame shows: draw a few frames per event.
            const bool pressLike = event.type == SAPP_EVENTTYPE_MOUSE_DOWN || event.type == SAPP_EVENTTYPE_MOUSE_UP ||
                event.type == SAPP_EVENTTYPE_KEY_DOWN || event.type == SAPP_EVENTTYPE_KEY_UP ||
                event.type == SAPP_EVENTTYPE_CHAR || event.type == SAPP_EVENTTYPE_MOUSE_SCROLL;
            const bool layoutEvent = event.type == SAPP_EVENTTYPE_RESIZED || event.type == SAPP_EVENTTYPE_RESTORED;
            if (auto* window = getWindow(); window && !window->isOccluded()) redraw(pressLike || layoutEvent ? 3 : 2);
        });
        visibilityListener = events().occludedChanged.listen([](OccludedEventArgs& event) {
            if (!event.occluded) redraw(3);
        });
        ImGui::GetIO().IniFilename = nullptr;
        auto font = projectHub::japaneseFont();
        if (!font.empty()) {
            if (auto loaded = ImGui::GetIO().Fonts->AddFontFromFileTTF(font.c_str(), 16.0f)) ImGui::GetIO().FontDefault = loaded;
        }
        {
            auto& io = ImGui::GetIO();
            headingFont = io.FontDefault ? io.FontDefault : io.Fonts->AddFontDefault();
#if defined(__APPLE__)
            const char* paths[] = {"/System/Library/Fonts/Menlo.ttc", "/System/Library/Fonts/SFNSMono.ttf"};
#elif defined(_WIN32)
            const char* paths[] = {"C:/Windows/Fonts/consola.ttf"};
#else
            const char* paths[] = {
                "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
                "/usr/share/fonts/dejavu-sans-mono-fonts/DejaVuSansMono.ttf",
                "/usr/share/fonts/truetype/liberation2/LiberationMono-Regular.ttf",
                "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf"
            };
#endif
            auto mergeFallback = [&](ImFont* face) -> ImFont* {
                if (face && !font.empty()) {
                    ImFontConfig fallback;
                    fallback.MergeMode = true;
                    io.Fonts->AddFontFromFileTTF(font.c_str(), 16.f, &fallback);
                }
                return face;
            };
            auto bundled = [&](gui2::embeddedFonts::Face source) -> ImFont* {
                if (!source.data || source.size == 0) return nullptr;
                ImFontConfig config;
                config.FontDataOwnedByAtlas = false;
                // ImGui takes void*, but the read-only bytes live for the life of the binary.
                return mergeFallback(io.Fonts->AddFontFromMemoryTTF(
                    const_cast<unsigned char*>(source.data), source.size, 16.f, &config));
            };
            ImFont* osSans = headingFont;
            gui2::draftSans = bundled(gui2::embeddedFonts::InterRegular);
            if (!gui2::draftSans) gui2::draftSans = osSans;
            headingFont = bundled(gui2::embeddedFonts::InterSemiBold);
            if (!headingFont) headingFont = osSans;
            io.FontDefault = gui2::draftSans;
            gui2::draftMono = bundled(gui2::embeddedFonts::JetBrainsMonoRegular);
            gui2::draftControl = bundled(gui2::embeddedFonts::JetBrainsMonoMedium);
            ImFont* osMono = nullptr;
            if (!gui2::draftMono || !gui2::draftControl) {
                for (const char* path : paths) {
                    if (!std::ifstream(utf8ToPath(path)).good()) continue;
                    if ((osMono = mergeFallback(io.Fonts->AddFontFromFileTTF(path, 16.f)))) break;
                }
            }
            if (!gui2::draftMono) gui2::draftMono = osMono ? osMono : osSans;
            if (!gui2::draftControl) gui2::draftControl = osMono ? osMono : osSans;
        }
        try {
            std::ifstream file(projectHub::preferencesPath());
            if (file) {
                auto data = Json::parse(file);
                if (data.is_object()) preferences = std::move(data);
            }
            if (preferences.contains("recents") && preferences["recents"].is_array())
                for (const auto& item : preferences["recents"]) if (item.is_string()) recents.push_back(item.get<std::string>());
            if (recents.size() > 20) recents.resize(20);
            if (preferences.contains("uiZoom") && preferences["uiZoom"].is_number()) {
                const float saved = preferences["uiZoom"].get<float>();
                for (int i = 0; i < 6; ++i) if (std::abs(saved - zoomSteps[i]) < .001f) zoomIndex = i;
            }
            profilerSplit = preferences.value("profilerSplit", false);
            structurePaneState.showFramework = preferences.value("structureShowFramework", false);
            structurePaneState.allLinks = preferences.value("structureAllLinks", false);
            root = preferences.value("framework", std::string{});
            if (!projectHub::usableFramework(utf8ToPath(root))) root = projectOps::detectTcRoot(getExecutablePath());
        } catch (const std::exception& e) { log(e.what()); }
        refreshDrift();
        applyUiZoom();
        ProjectGenerator::runChildrenHidden = true;
        filesOpenedListener = runtime().events().filesOpened.listen([this](FilesOpenedEventArgs& args) {
            if (!args.files.empty()) select(args.files.front());
            redraw();
        });
        if (!initialProjectPath.empty()) select(initialProjectPath);
        redraw(3);
    }
    void update() override {
        const auto now = Clock::now();
        bool changed = false;
        {
            std::lock_guard<std::mutex> lock(logMutex);
            if (observedLogRevision != logRevision || observedProgressRevision != progressRevision) {
                observedLogRevision = logRevision;
                observedProgressRevision = progressRevision;
                changed = true;
            }
        }
        frameMonitor = runMonitor ? runMonitor->snapshot() : nullptr;
        updateProfilingIndicator(now);
        if (runMonitor.get() != observedMonitor) {
            observedMonitor = runMonitor.get();
            observedSample.reset();
            observedMonitorState.reset();
            changed = true;
        }
        if (runMonitor) {
            if (!monitor) {
                runMonitor->profileVisible(false, profilerPaneState.window);
                runMonitor->profileTreeVisible(false);
                runMonitor->profileThreadTrees({});
                runMonitor->structureVisible(false);
            }
            const auto& snapshot = *frameMonitor;
            if (snapshot.lastSample != observedSample || snapshot.state != observedMonitorState || snapshot.profileRevision != observedProfileRevision || snapshot.classGraphRevision != observedClassGraphRevision) {
                observedProfileRevision = snapshot.profileRevision;
                observedClassGraphRevision = snapshot.classGraphRevision;
                observedSample = snapshot.lastSample;
                observedMonitorState = snapshot.state;
                changed = true;
            }
        }
        if (!monitor) includeGraphMonitor.filesVisible(false, {}, {}, {});
        const auto includeSnapshot = includeGraphMonitor.snapshot();
        if (includeSnapshot.revision != observedIncludeGraphRevision) {
            observedIncludeGraphRevision = includeSnapshot.revision;
            changed = true;
        }
        // The run clock also refreshes the profiling indicator once a second.
        if (operation.valid() && now - lastSecond >= std::chrono::seconds(1)) {
            lastSecond = now;
            changed = true;
        }
        if (operation.valid() && now - lastAnimation >= std::chrono::milliseconds(200)) {
            std::lock_guard<std::mutex> lock(logMutex);
            if (inlineOperation || (cancel && phase == projectOps::OperationPhase::Building && buildProgress.percent < 0 && buildProgress.totalFiles <= 0)) changed = true;
            lastAnimation = now;
        }
        if (copiedDeadline != Clock::time_point{} && now >= copiedDeadline) {
            copiedDeadline = {};
            changed = true;
        }
        for (auto& [key, job] : sourceJobs) {
            if (job.future.valid() && job.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                try { job.result = job.future.get(); }
                catch (...) { job.result = gui2::SourceLocations{}; }
                changed = true;
            }
        }
        if (openingFile.valid() && openingFile.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            changed = true;
            std::string problem;
            try { problem = openingFile.get(); }
            catch (const std::exception& e) { problem = e.what(); }
            catch (...) { problem = "Unknown error opening the editor"; }
            if (!problem.empty()) editorOpenFailed(problem);
        }
        if (!openingFile.valid() && !pendingOpens.empty()) {
            const auto ide = project.presets.hasIde ? project.presets.ide : IdeType::CMakeOnly;
            openingFile = detachedFuture("hub-openfile", [ide, projectPath = project.path, file = pendingOpens.front()] {
                return IdeHelper::openFileInProject(ide, projectPath, file.first, file.second);
            });
            pendingOpens.pop_front();
        }
        if (openingProject.valid() && openingProject.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            changed = true;
            std::string problem;
            try { problem = openingProject.get(); }
            catch (const std::exception& e) { problem = e.what(); }
            catch (...) { problem = "Unknown error opening the editor"; }
            if (!problem.empty()) editorOpenFailed(problem);
        }
        if (openLog.valid() && openLog.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            changed = true;
            auto problem = openLog.get();
            if (!problem.empty()) error(problem);
        }
        if (!windowFitted) {
            changed = true;
            windowFitted = true;
            projectHub::fitWindowToWorkArea();
            projectHub::setWindowAppearance(!theme().palette.light);
        }
        if (operation.valid() && !inlineOperation && cancel && !cancel->stopRequested()) {
            std::lock_guard<std::mutex> lock(logMutex);
            // A live run owns the card: a failure left by an earlier run never shows beside it.
            // WORKAROUND, to be replaced: this clears the symptom every frame. The path that leaves
            // `failed` set after a killed build (Pi report: exit -1, then a healthy new run while the
            // Project page kept "Build failed") is still unknown — start() already resets it. Find
            // where the stale state comes from and fix it there, then remove these three lines.
            failed = false;
            failureMessage.clear();
            diagnostic.clear();
            diagnosticSource.clear();
            switch (phase) {
                case projectOps::OperationPhase::Configuring: status = text(activeTarget == Target::Web ? "monitor.building" : "monitor.configuring"); break;
                case projectOps::OperationPhase::Building: status = text("monitor.building"); break;
                case projectOps::OperationPhase::Starting: status = text(activeTarget == Target::Web ? "monitor.building" : "monitor.starting"); break;
                case projectOps::OperationPhase::Running:
                    status = text(activeTarget == Target::Web ? "monitor.running_generic" : "monitor.running");
                    if (activeTarget == Target::Web) {
                        const auto begin = details.find("http://");
                        if (begin != std::string::npos) {
                            const auto end = details.find_first_of(" \r\n\t", begin);
                            status = std::string(text("monitor.serving")) + details.substr(begin, end - begin);
                        }
                    }
                    break;
            }
        }
        if (loadingProject() && !openingShown && now - loadStarted >= std::chrono::milliseconds(300)) {
            openingShown = true;
            changed = true;
        }
        if (projectLoad.valid() && projectLoad.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            changed = true;
            auto result = projectLoad.get();
            if (pendingSelect) {
                auto path = std::move(*pendingSelect);
                pendingSelect.reset();
                launchSelect(path);
            } else applyProjectLoad(std::move(result));
        }
        if (tagFuture.valid() && tagFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            changed = true;
            auto result = tagFuture.get();
            if (result.success) tagCache[tagKey] = std::move(result);
            else {
                tagErrorKey = tagKey;
                tagError = std::move(result);
            }
        }
        if (registryFuture.valid() && registryFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            changed = true;
            auto result = registryFuture.get();
            if (result.success) registry = projectOps::readRegistryCache();
        }
        if (operation.valid() && operation.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            changed = true;
            auto result = operation.get();
            // Decline and Stop are normal exits from SDK acquisition.
            sdkCancelled |= sdkAcquiring && result.stopped;
            sdkAcquiring = false;
            const bool wasCleanOperation = cleanOperation;
            if (cleanOperation) {
                std::lock_guard<std::mutex> lock(logMutex);
                buildProgress = {};
                cleanOperation = false;
            }
            if (!inlineOperation) {
                std::lock_guard<std::mutex> lock(logMutex);
                if (runStarted) runSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - *runStarted).count();
            }
            // A failed build ends with one line owned by the GUI instead of the filter's summary and "Exit code:".
            std::string buildClosing;
            if (!inlineOperation && !result.stopped && !result.success && !ranApp) {
                BuildOutputFilter::Progress last;
                { std::lock_guard<std::mutex> lock(logMutex); last = buildProgress; }
                // Without the filter's data (no build.log, another kind of failure) the old lines stay.
                if (!last.logPath.empty()) {
                    buildClosing = "Build failed";
                    if (last.errorCount > 0) {
                        buildClosing += ": " + std::to_string(last.errorCount) + (last.errorCount == 1 ? " error" : " errors");
                        if (!last.errorFiles.empty()) buildClosing += " in " + last.errorFiles;
                    }
                    buildClosing += " (exit code " + std::to_string(result.exitCode) + "). Full log: " + last.logPath;
                }
            }
            if (sdkCancelled) log(text("sdk.canceled"));
            else if (result.stopped) log(std::string(text("monitor.stopped")) + ".");
            else if (buildClosing.empty()) log(std::string(text("monitor.exit_code")) + std::to_string(result.exitCode));
            if (!inlineOperation) failureMessage = result.failureReason;
            bool buildFailed = false;
            if (result.stopped) status = text("monitor.stopped");
            else if (!result.success) {
                error(result.failureReason, buildClosing);
                // Name what failed: the build, or the app that ran and exited (inline operations keep "Failed").
                if (!inlineOperation) {
                    buildFailed = !ranApp;
                    status = buildFailed ? text("monitor.build_failed") : std::string(text("monitor.app_exited")) + std::to_string(result.exitCode);
                }
            } else {
                failed = false;
                status = text(result.builtOnly || activeTarget == Target::Ios ? "monitor.built" : buildOnlyResult ? "hub.built" : "monitor.finished");
            }
            const bool wasUpdateOperation = updateOperation;
            updateOperation = false;
            const bool wasExportOperation = exportOperation;
            exportOperation = false;
            if (inlineOperation && (wasCleanOperation || wasUpdateOperation || wasExportOperation)) {
                inlineStatus = result.success ? (wasUpdateOperation ? text("update.done") : wasExportOperation ? text("export.done") : result.message) : result.failureReason;
                status = inlineStatus;
            }
            if (wasExportOperation && result.success && !project.path.empty()) {
                // Show the packaged app; a failure to open the folder is not a packing failure.
                packedLink = true;
                revealPack();
            }
            if (!inlineOperation && result.success && (result.builtOnly || activeTarget == Target::Ios)) completionMessage = result.message;
            if (!inlineOperation) {
                lastStatus = result.stopped ? text("monitor.stopped") : !result.success ? text("monitor.failed") :
                    text(result.builtOnly || activeTarget == Target::Ios || buildOnlyResult ? "hub.last_built" : "monitor.finished");
                lastTarget = activeTarget;
                lastWasBuild = buildOnlyResult || result.builtOnly;
                lastBuildFailed = buildFailed;
                if (!completionMessage.empty()) lastStatus += " · " + completionMessage;
                lastFailed = !result.success && !result.stopped;
                lastMonitorStatus = status;
                // Match the run card: app time when the app ran, otherwise the whole operation (build only).
                lastSeconds = runStarted ? runSeconds
                    : std::chrono::duration<double>(std::chrono::steady_clock::now() - operationStarted).count();
            }
            updateAdvice = result.updateAdvice;
            if (sdkCancelled) {
                monitor = false;
                failed = lastFailed = lastBuildFailed = false;
                status = text("hub.ready");
                lastStatus.clear();
                hubDiagnostic.clear();
                failureMessage.clear();
                updateAdvice = {};
            }
            cancel.reset();
            if (!healthManualDuringRun) healthOpen = defaultHealthOpen();
            if (createdPath.empty() && !project.path.empty()) {
                auto refreshed = projectHub::inspect(utf8ToPath(project.path), root);
                if (refreshed.error.empty()) project = std::move(refreshed);
                else log(refreshed.error);
            }
            if (!project.path.empty()) {
                reloadAddons();
                reloadAddonSources();
            }
            if (addonOperation) {
                if (result.success) {
                    if (addingAddon) {
                        std::vector<std::string> added;
                        for (const auto& a : addons) if (!a.explicitSelection && std::none_of(beforeAdd.begin(), beforeAdd.end(), [&](const auto& b) { return a.name == b.name; })) added.push_back(a.name);
                        if (!added.empty()) {
                            hubDiagnostic = std::string(text("addons.dependencies_added")) + joined(added);
                            hubWarning = true;
                        }
                    }
                }
                beforeAdd.clear();
                addingAddon = false;
                addonOperation = false;
            }
            if (graphicsUpdate) {
                if (result.success && graphicsSdkWarning) {
                    hubDiagnostic = text("hub.graphics_sdk");
                    hubWarning = true;
                }
                graphicsUpdate = false;
                graphicsSdkWarning = false;
            }
            if (!createdPath.empty()) {
                auto path = std::exchange(createdPath, {});
                std::error_code destinationError;
                const bool copied = duplicateOperation && fs::is_directory(utf8ToPath(path), destinationError);
                if (result.success || copied) {
                    if (!result.success) {
                        std::string operationLog;
                        {
                            std::lock_guard<std::mutex> lock(logMutex);
                            operationLog = details;
                        }
                        selectionDiagnostic = SelectionDiagnostic{utf8ToPath(path), result.failureReason, operationLog};
                    }
                    preferences["projectParent"] = pathToUtf8(utf8ToPath(path).parent_path());
                    savePreferences();
                    select(utf8ToPath(path));
                }
            }
            duplicateOperation = false;
            buildOnlyResult = false;
            inlineOperation = false;
        }
        // Screen changes and asynchronous content need extra frames for auto-size.
        const LayoutState layout{home, monitor, project.path, recents.size(), addons.size(),
            official.size(), clones.size(), picker, theme().palette.light};
        if (!observedLayout || *observedLayout != layout) {
            observedLayout = layout;
            changed = true;
        }
        if (changed) {
            if (auto* window = getWindow(); window && !window->isOccluded()) redraw(3);
        }
        if (closing && !busy()) exitApp();
    }
    void filesDropped(const std::vector<fs::path>& paths) override {
        if (!paths.empty()) select(paths.front());
        redraw();
    }
    void sdkDownloadDialog() {
        const auto pending = sdkPrompt.pending();
        const char* title = text("sdk.title");
        if (pending && !ImGui::IsPopupOpen(title)) ImGui::OpenPopup(title);
        const float width = (std::min)(520.f * frameZoom(), ImGui::GetIO().DisplaySize.x - 24.f);
        ImGui::SetNextWindowSize(ImVec2(width, 0), ImGuiCond_Always);
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(.5f, .5f));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.f);
        const bool opened = ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings);
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        if (opened) {
            if (!pending) ImGui::CloseCurrentPopup();
            else {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - ImGui::GetStyle().WindowPadding.x * 2);
                ImGui::TextUnformatted(text("sdk.body"));
                ImGui::PopTextWrapPos();
                ImGui::Spacing();
                if (ImGui::BeginTable("sdk.details", 2, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, 80.f * frameZoom());
                    ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
                    auto row = [&](const char* label, const std::string& value, bool path = false) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::TextDisabled("%s", text(label));
                        ImGui::TableNextColumn();
                        if (path) localPathText(value, false);
                        else ImGui::TextUnformatted(value.c_str());
                    };
                    row("sdk.version", pending->version);
                    row("sdk.size", gui2::sdkDownloadSize(*pending));
                    char disk[128];
                    std::snprintf(disk, sizeof(disk), text("sdk.disk_size"), pending->disk.c_str());
                    row("sdk.disk", disk);
                    row("sdk.location", pending->location, true);
                    ImGui::EndTable();
                }
                ImGui::Spacing();
                if (smallPrimaryButton("sdk.download")) {
                    sdkPrompt.answer(true);
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (button("sdk.cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                    sdkCancelled = true;
                    stop();
                    ImGui::CloseCurrentPopup();
                }
            }
            gui2::dialogFrame();
            ImGui::EndPopup();
        }
    }
    void draw() override {
        const auto bg = theme().palette.window;
        clear(bg.x, bg.y, bg.z, bg.w);
        const auto now = Clock::now();
        auto* context = internal::findWindowApiContext();
        const double updateDelta = context ? context->updateDeltaTime : 0;
        if (context) context->updateDeltaTime = (std::max)(0.000001, std::chrono::duration<double>(now - lastDraw).count());
        lastDraw = now;
        const bool began = tcx::imgui::begin();
        if (context) context->updateDeltaTime = updateDelta;
        if (!began) return;
        if (!firstFrameShown) {
            firstFrameShown = true;
            redraw(3);
        }
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImGui::GetIO().DisplaySize);
        ImGui::Begin("##hub", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
        const bool projectWide = !home && !monitor && ImGui::GetWindowWidth() >= monitorSplitWidth * frameZoom();
        if (projectWide) {
            card(true);
            gui2::beginBodyFrame();
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + gui2::captionOffset());
            ImGui::BeginChild("##project-left", ImVec2(400 * frameZoom(), 0));
            card(false, true);
            shortcuts();
            ImGui::BeginChild("##content", ImVec2(0, 0));
            runSection(false);
            ImGui::EndChild();
            ImGui::EndChild();
            ImGui::SameLine(0, 0);
            gui2::bodyColumnRule(ImGui::GetCursorScreenPos().x);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() - gui2::captionOffset());
            addonsCard();
            gui2::endBodyFrame();
        } else {
        card(true);
        gui2::beginBodyFrame();
        if (!monitor) ImGui::SetCursorPosY(ImGui::GetCursorPosY() + gui2::captionOffset());
        if (!monitor) card(false, true);
        shortcuts();
        ImGui::BeginChild("##content", ImVec2(0, 0));
        if (home) homeView();
        else if (monitor) monitorView();
        else hubView();
        if (home) hubMessage();
        ImGui::EndChild();
        gui2::endBodyFrame();
        }
        ImGui::End();
        sdkDownloadDialog();
        copiedChip();
        tcx::imgui::end();
        auto* inputState = ImGui::GetInputTextState(ImGui::GetActiveID());
        textInputActive = ImGui::GetIO().WantTextInput || inputState != nullptr;
        if (caretTimer) cancelAsyncTimer(caretTimer);
        caretTimer = 0;
        if (inputState && ImGui::GetIO().ConfigInputTextCursorBlink) {
            // ImGui shows the caret while CursorAnim <= 0 or fmod(CursorAnim, 1.2) <= 0.8
            // (imgui_widgets.cpp InputTextEx): draw once just after the next flip. The
            // update loop polls at 10 Hz, too coarse for that, so a precise scheduler
            // timer hands the redraw to the main thread.
            const float anim = inputState->CursorAnim;
            const float phase = std::fmod((std::max)(anim, 0.0f), 1.2f);
            const float untilFlip = anim <= 0 ? 0.8f - anim : phase <= 0.8f ? 0.8f - phase : 1.2f - phase;
            caretTimer = callAfterAsync(untilFlip + 0.005, [this] {
                runOnMainThread([this] { redraw(); });
            });
        }
    }
    void cleanup() override {
        alive->store(false);
        // Normal close is vetoed until update() consumes the completed future.
        exitListener.disconnect();
        redrawListener.disconnect();
        visibilityListener.disconnect();
        filesOpenedListener.disconnect();
        tcx::imgui::shutdown();
    }
};
}
int runHub(const std::vector<std::string>& args) {
#ifdef _WIN32
    DWORD consoleProcesses[2];
    if (GetConsoleProcessList(consoleProcesses, 2) == 1) {
        FreeConsole();
    }
#endif
    for (const auto& arg : args) {
        if (!arg.empty() && arg[0] != '-') {
            initialProjectPath = utf8ToPath(arg);
            break;
        }
    }
    // A double-clicked GUI has no developer-prompt PATH; build/run spawn cmake.
    projectOps::ensureCMakeOnPath();
    WindowSettings settings;
    settings.title = text("app.window_title");
    settings.width = 400;
    const int maxH = projectHub::maxWindowContentHeight();
    settings.height = maxH > 0 ? (std::min)(720, (std::max)(480, maxH)) : 720;
    return runApp<HubApp>(settings);
}
