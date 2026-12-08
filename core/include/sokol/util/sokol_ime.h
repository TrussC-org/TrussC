// TrussC-owned IME boundary. No OS headers, window globals or public API.
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

struct _sapp_tc_ime_snapshot {
    enum class Style { Unspecified, Input, Converted, Target, Error };
    struct Segment { size_t start, end; Style style; };
    std::u32string text;
    size_t caret = 0, selection_start = 0, selection_end = 0;
    std::vector<Segment> segments;
};

// IMM offsets and clause boundaries are UTF-16 code-unit offsets. Invalid
// surrogates become U+FFFD; an offset inside a pair rounds down to its scalar.
static inline _sapp_tc_ime_snapshot _sapp_tc_ime_decode(
    const std::vector<uint16_t>& units, int64_t cursor,
    const std::vector<uint8_t>& attributes, const std::vector<uint32_t>& clauses) {
    _sapp_tc_ime_snapshot result;
    std::vector<size_t> offsets(units.size() + 1);
    std::vector<size_t> starts;
    for (size_t i = 0; i < units.size();) {
        starts.push_back(i);
        offsets[i] = result.text.size();
        uint32_t scalar = units[i++];
        if (scalar >= 0xD800 && scalar <= 0xDBFF && i < units.size() &&
                units[i] >= 0xDC00 && units[i] <= 0xDFFF) {
            offsets[i] = result.text.size();
            scalar = 0x10000 + ((scalar - 0xD800) << 10) + (units[i++] - 0xDC00);
        } else if (scalar >= 0xD800 && scalar <= 0xDFFF) scalar = 0xFFFD;
        result.text.push_back(static_cast<char32_t>(scalar));
    }
    offsets[units.size()] = result.text.size();
    // Bound (UTF-16 offsets): clamp the native cursor to the decoded offset table.
    result.caret = offsets[cursor < 0 ? 0 : std::min<uint64_t>(static_cast<uint64_t>(cursor), units.size())];
    result.selection_start = result.selection_end = result.caret;
    // Incomplete attributes are unavailable, rather than guessed per byte.
    const bool styled = attributes.size() == units.size();
    std::vector<bool> boundary(result.text.size() + 1);
    bool validClauses = clauses.size() >= 2 && clauses.front() == 0 && clauses.back() == units.size();
    for (size_t i = 0; i < clauses.size() && validClauses; ++i) {
        const auto offset = clauses[i];
        // Bound (UTF-16 clauses): offsets must be in range, ordered, and outside surrogate pairs.
        if (offset > units.size() || (i && offset < clauses[i-1]) ||
                (offset && offset < units.size() && offsets[offset] == offsets[offset-1])) validClauses = false;
    }
    if (validClauses) for (auto offset : clauses) boundary[offsets[offset]] = true;
    bool selected = false;
    for (size_t i = 0; i < result.text.size(); ++i) {
        using Style = _sapp_tc_ime_snapshot::Style;
        Style style = Style::Unspecified;
        if (styled) switch (attributes[starts[i]]) {
            case 0: style = Style::Input; break;             // ATTR_INPUT
            case 1: case 3: style = Style::Target; break;    // target converted/input
            case 2: case 5: style = Style::Converted; break;
            case 4: style = Style::Error; break;
            default: break;
        }
        if (style == Style::Target) {
            if (!selected) result.selection_start = i;
            result.selection_end = i + 1; selected = true;
        }
        if (!styled && !validClauses) continue;
        if (result.segments.empty() || boundary[i] || result.segments.back().style != style)
            result.segments.push_back({i, i+1, style});
        else result.segments.back().end = i+1;
    }
    return result;
}
