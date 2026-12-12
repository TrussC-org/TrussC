#pragma once
#include <sstream>
#include "Theme.h"
#include <algorithm>
#include <cfloat>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace gui2 {
struct TipCell {
    std::string text;
    float x = 0;            // column offset inside the tag
    bool secondary = false; // dim label column
    bool swatch = false;    // a small color square before the text
    ImVec4 color{};         // the swatch color
};
using TipRow = std::vector<TipCell>;
// Tooltips measure and draw with an explicit caption size, independent of whatever
// font size the caller has pushed (a tooltip is its own window).
inline float tipFontSize() { return ImGui::GetStyle().FontSizeBase * theme().shape.captionScale; }
inline ImFont* tipFont() { return draftSans; }
inline float tipTextWidth(const std::string& text) {
    return tipFont()->CalcTextSizeA(tipFontSize(), FLT_MAX, 0, text.c_str()).x;
}
// Room a swatch takes before its text: the square plus a gap.
inline float tipSwatchWidth() { return tipFontSize() * .7f + 4; }
inline float tipCellWidth(const TipCell& cell) { return (cell.swatch ? tipSwatchWidth() : 0) + tipTextWidth(cell.text); }
// Breaks text to maxWidth (current font): after spaces and '/', then after '-', '_'
// or '.', and only as a last resort inside a word (UTF-8 aware).
inline std::vector<std::string> wrapTooltip(const std::string& value, float maxWidth) {
    const auto fits = [&](const std::string& text) { return tipTextWidth(text) <= maxWidth; };
    const auto split = [](const std::string& text, const char* breaks) {
        std::vector<std::string> pieces;
        std::string piece;
        for (char c : text) {
            piece += c;
            if (std::strchr(breaks, c)) {
                pieces.push_back(piece);
                piece.clear();
            }
        }
        if (!piece.empty()) pieces.push_back(piece);
        return pieces;
    };
    std::vector<std::string> lines;
    std::string line;
    const auto flush = [&] {
        while (!line.empty() && line.back() == ' ') line.pop_back();
        if (!line.empty()) lines.push_back(line);
        line.clear();
    };
    std::function<void(const std::string&, int)> add = [&](const std::string& piece, int level) {
        if (fits(line + piece)) {
            line += piece;
            return;
        }
        flush();
        if (fits(piece)) {
            line = piece;
            return;
        }
        if (level == 0) {
            for (const auto& sub : split(piece, "-_.")) add(sub, 1);
            return;
        }
        // Character break: never inside a UTF-8 sequence.
        for (size_t i = 0; i < piece.size();) {
            size_t next = i + 1;
            while (next < piece.size() && (static_cast<unsigned char>(piece[next]) & 0xc0) == 0x80) ++next;
            const std::string glyph = piece.substr(i, next - i);
            if (!fits(line + glyph)) flush();
            line += glyph;
            i = next;
        }
    };
    size_t start = 0;
    while (start <= value.size()) {
        const size_t end = value.find('\n', start);
        const std::string paragraph = value.substr(start, end == std::string::npos ? std::string::npos : end - start);
        for (const auto& piece : split(paragraph, " /")) add(piece, 0);
        flush();
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return lines;
}
inline void tooltipFrame(const std::vector<TipRow>& rows, ImVec2 itemMin, ImVec2 itemMax) {
    if (rows.empty()) return;
    const auto& palette = theme().palette;
    const ImVec4 fill = palette.text;
    const ImVec4 ink = palette.window;
    const ImVec4 secondary = palette.textDim;
    const ImVec2 padding(8, 5);
    const float leading = 3;
    const float fontSize = tipFontSize();
    const float lineHeight = fontSize;
    float width = 0;
    for (const auto& row : rows)
        for (const auto& cell : row) width = (std::max)(width, cell.x + tipCellWidth(cell));
    const float contentHeight = rows.size() * lineHeight + (rows.size() - 1) * leading;
    const ImVec2 size(width + padding.x * 2, contentHeight + padding.y * 2);
    // Below the item, left edges aligned, 6 px gap; above when it would leave the window.
    const auto* viewport = ImGui::GetMainViewport();
    const float left = viewport->Pos.x + 8, right = viewport->Pos.x + viewport->Size.x - 8;
    const float x = (std::max)(left, (std::min)(itemMin.x, right - size.x));
    float y = itemMax.y + 6;
    if (y + size.y > viewport->Pos.y + viewport->Size.y - 8) y = itemMin.y - 6 - size.y;
    ImGui::SetNextWindowPos(ImVec2(x, y));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, padding);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, gui2::rowRounding());
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, fill);
    if (ImGui::BeginTooltip()) {
        auto* draw = ImGui::GetWindowDrawList();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        for (size_t i = 0; i < rows.size(); ++i) {
            const float rowY = origin.y + i * (lineHeight + leading);
            for (const auto& cell : rows[i]) {
                float textX = origin.x + cell.x;
                if (cell.swatch) {
                    const float size = fontSize * .7f;
                    const float top = rowY + (fontSize - size) * .5f;
                    draw->AddRectFilled(ImVec2(textX, top), ImVec2(textX + size, top + size), ImGui::GetColorU32(cell.color), corner(1.5f));
                    textX += tipSwatchWidth();
                }
                draw->AddText(tipFont(), fontSize, ImVec2(textX, rowY), ImGui::GetColorU32(cell.secondary ? secondary : ink), cell.text.c_str());
            }
        }
        ImGui::Dummy(ImVec2(width, contentHeight));
        ImGui::EndTooltip();
    }
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}
// A plain-text tooltip for the item just submitted.
inline void tooltip(const std::string& value) {
    // Every tooltip waits gui2::tooltipDelay on the item just submitted.
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay | ImGuiHoveredFlags_AllowWhenDisabled)) return;
    const float maxWidth = (std::min)(320.0f, ImGui::GetMainViewport()->Size.x - 32) - 16;
    std::vector<TipRow> rows;
    for (auto& line : wrapTooltip(value, maxWidth)) rows.push_back({TipCell{std::move(line)}});
    tooltipFrame(rows, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
}
inline void tooltipRows(const std::vector<TipRow>& rows) {
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_NoSharedDelay | ImGuiHoveredFlags_AllowWhenDisabled)) return;
    tooltipFrame(rows, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
}
inline void tooltipForRect(const std::string& key, ImVec2 min, ImVec2 max, const std::string& value, const std::string& secondaryLine = {}) {
    static std::string hoverKey;
    static double hoverStart = 0;
    static int hoverFrame = -1;
    if (!ImGui::IsWindowHovered() || !ImGui::IsMouseHoveringRect(min, max)) return;
    const int frame = ImGui::GetFrameCount();
    if (hoverKey != key || hoverFrame < frame - 1) {
        hoverKey = key;
        hoverStart = ImGui::GetTime();
    }
    hoverFrame = frame;
    if (ImGui::GetTime() - hoverStart < tooltipDelay) return;
    const float maxWidth = (std::min)(320.0f, ImGui::GetMainViewport()->Size.x - 32) - 16;
    std::vector<TipRow> rows;
    std::istringstream lines(value);
    std::string line;
    while (std::getline(lines, line)) {
        const bool secondary = line == secondaryLine;
        for (auto& wrapped : wrapTooltip(line, maxWidth)) {
            TipCell cell{std::move(wrapped)};
            cell.secondary = secondary;
            rows.push_back({std::move(cell)});
        }
    }
    tooltipFrame(rows, min, max);
}
}
