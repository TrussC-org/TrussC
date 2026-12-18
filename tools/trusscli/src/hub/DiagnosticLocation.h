#pragma once
#include <cctype>
#include <cstdlib>
#include <string>

// Where a compiler diagnostic points: "path:line[:col]: ..." (GCC, Clang) or
// "path(line[,col]): ..." (MSVC). line is 0 when the text names no location.
struct DiagnosticLocation {
    std::string path;
    int line = 0;
};
inline DiagnosticLocation diagnosticLocation(const std::string& text) {
    const std::string first = text.substr(0, text.find('\n'));
    const auto digitsFrom = [&](size_t at) {
        while (at < first.size() && std::isdigit(static_cast<unsigned char>(first[at]))) ++at;
        return at;
    };
    for (size_t at = 0; at < first.size(); ++at) {
        const char c = first[at];
        if (c == ':') {
            // A drive letter ("C:\") is followed by a separator, not digits.
            const size_t end = digitsFrom(at + 1);
            if (end == at + 1 || (end < first.size() && first[end] != ':' && first[end] != ' ')) continue;
            if (at == 0) return {};
            return {first.substr(0, at), std::atoi(first.c_str() + at + 1)};
        }
        if (c == '(') {
            size_t end = digitsFrom(at + 1);
            if (end == at + 1) continue;
            if (end < first.size() && first[end] == ',') {
                const size_t column = digitsFrom(end + 1);
                if (column == end + 1) continue;
                end = column;
            }
            if (end + 1 >= first.size() || first[end] != ')' || first[end + 1] != ':') continue;
            if (at == 0) return {};
            return {first.substr(0, at), std::atoi(first.c_str() + at + 1)};
        }
    }
    return {};
}
