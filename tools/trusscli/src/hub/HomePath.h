#pragma once
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <string>
#include <vector>
#include <filesystem>
#include <system_error>
#ifndef _WIN32
#include <pwd.h>
#include <unistd.h>
#endif

// Paths on screen show the user's home as "~" so screenshots and shared logs don't carry
// the account name. Both $HOME and the account's real home count: the Hub may run with a
// different HOME (tests, screenshots) while resolved paths point into the real one.
inline const std::vector<std::string>& homeDirectories() {
    static const std::vector<std::string> homes = [] {
        std::vector<std::string> result;
        auto addOne = [&](std::string home) {
            while (home.size() > 1 && (home.back() == '/' || home.back() == '\\')) home.pop_back();
            if (home.size() > 1 && std::find(result.begin(), result.end(), home) == result.end()) result.push_back(home);
        };
        // A home behind a symlink (macOS /var -> /private/var) appears resolved in canonical paths.
        auto add = [&](const std::string& home) {
            addOne(home);
            std::error_code error;
            const auto resolved = std::filesystem::canonical(home, error);
            if (!error) addOne(resolved.string());
        };
#ifdef _WIN32
        if (const char* profile = std::getenv("USERPROFILE")) {
            std::string home = profile;
            add(home);
            std::replace(home.begin(), home.end(), '\\', '/');
            add(home);
        }
#else
        if (const char* home = std::getenv("HOME")) add(home);
        if (const passwd* account = getpwuid(getuid()); account && account->pw_dir) add(account->pw_dir);
#endif
        // Longest first, so a home inside another (a test HOME under the real one) wins.
        std::sort(result.begin(), result.end(), [](const auto& a, const auto& b) { return a.size() > b.size(); });
        return result;
    }();
    return homes;
}
inline std::string homeShortened(std::string text) {
    for (const auto& home : homeDirectories()) {
        for (size_t at = text.find(home); at != std::string::npos; at = text.find(home, at + 1)) {
            const size_t end = at + home.size();
            // Only whole path components: "/Users/al" must not shorten "/Users/alice", and
            // "/var/x" must not shorten inside "/private/var/x".
            if (end < text.size() && text[end] != '/' && text[end] != '\\') continue;
            if (at > 0) {
                const char before = text[at - 1];
                if (std::isalnum(static_cast<unsigned char>(before)) || before == '/' || before == '\\' || before == '.' ||
                    before == '_' || before == '-' || before == '~') continue;
            }
            text.replace(at, home.size(), "~");
        }
    }
    return text;
}
// Display only: GCC's curly quotes are missing from some fonts and would show as "?".
inline std::string asciiQuotes(std::string text) {
    static const std::pair<const char*, char> map[] = {{"\xE2\x80\x98", '\''}, {"\xE2\x80\x99", '\''}, {"\xE2\x80\x9C", '"'}, {"\xE2\x80\x9D", '"'}};
    for (const auto& [from, to] : map)
        for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + 1)) text.replace(at, 3, 1, to);
    return text;
}

// Measure each candidate including the ellipsis, and cut only at UTF-8 character
// boundaries so long non-ASCII folder names remain valid text.
template <typename Fits>
inline std::string middleElided(const std::string& value, Fits fits) {
    if (fits(value)) return value;
    std::vector<size_t> boundaries;
    for (size_t i = 0; i < value.size(); ++i)
        if ((static_cast<unsigned char>(value[i]) & 0xc0) != 0x80) boundaries.push_back(i);
    boundaries.push_back(value.size());
    for (size_t keep = boundaries.size() - 1; keep > 0; --keep) {
        const size_t left = keep / 2, right = (keep - 1) / 2;
        auto candidate = value.substr(0, boundaries[left]) + "..." +
            value.substr(boundaries[boundaries.size() - 1 - right]);
        if (fits(candidate)) return candidate;
    }
    return fits(std::string("...")) ? "..." : "";
}
