#pragma once
#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

namespace hubConsole {
struct Range { size_t begin, end; };

// The same byte-range builder serves selection and the Copy menu. Ranges include
// the original newline, when present; wrapping never changes clipboard text.
inline std::string copyText(const std::string& text, Range range) {
    const size_t begin = (std::min)(range.begin, text.size());
    const size_t end = (std::clamp)(range.end, begin, text.size());
    return text.substr(begin, end - begin);
}
inline std::string lastLines(const std::string& text, size_t count) {
    if (!count || text.empty()) return {};
    size_t pos = text.size();
    if (text[pos - 1] == '\n') --pos;
    while (pos > 0) {
        const auto newline = text.rfind('\n', pos - 1);
        if (newline == std::string::npos) break;
        if (--count == 0) return copyText(text, {newline + 1, text.size()});
        pos = newline;
    }
    return copyText(text, {0, text.size()});
}

class Selection {
public:
    // Called only on a buffer revision. Appends keep the anchor stable; replacement
    // or front trimming invalidates it rather than selecting unrelated new output.
    void update(const std::string& previous, const std::string& text) {
        if (text.size() < previous.size() || text.compare(0, previous.size(), previous) != 0) clear();
        lines.clear();
        for (size_t begin = 0; begin < text.size();) {
            const auto newline = text.find('\n', begin);
            const size_t end = newline == std::string::npos ? text.size() : newline + 1;
            lines.push_back({begin, end});
            begin = end;
        }
    }
    void clear() { anchor.reset(); dragging = false; }
    bool exists() const { return anchor.has_value(); }
    void select(size_t line, bool extend = false) {
        if (line >= lines.size()) return;
        if (!extend || !anchor) anchor = line;
        caret = line;
    }
    void selectAll() {
        if (lines.empty()) return;
        anchor = 0;
        caret = lines.size() - 1;
    }
    bool contains(size_t line) const {
        return anchor && line >= (std::min)(*anchor, caret) && line <= (std::max)(*anchor, caret);
    }
    size_t lineCount() const {
        return anchor ? (std::max)(*anchor, caret) - (std::min)(*anchor, caret) + 1 : 0;
    }
    Range range() const {
        if (!anchor) return {0, 0};
        return {lines[(std::min)(*anchor, caret)].begin, lines[(std::max)(*anchor, caret)].end};
    }
    // y is relative to the first rendered row (already offset by scrolling).
    // Clamp outside the rows while dragging; an initial click below the log clears.
    static std::optional<size_t> hitTest(float y, float height, size_t rows, bool clamp) {
        if (!rows || height <= 0 || !std::isfinite(y)) return {};
        const double row = std::floor(double(y) / height);
        if (!clamp && (row < 0 || row >= double(rows))) return {};
        return size_t((std::clamp)(row, 0.0, double(rows - 1)));
    }
    std::vector<Range> lines;
    bool dragging = false;
private:
    std::optional<size_t> anchor;
    size_t caret = 0;
};
} // namespace hubConsole
