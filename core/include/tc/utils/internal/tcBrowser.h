#pragma once

#include <string>
#include <vector>

namespace trussc::internal {

inline char browserAsciiLower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

// Pure validation shared by every platform. Never opens a URL or logs.
inline bool browserUrlAllowed(const std::string& url,
        const std::vector<std::string>& schemes, std::string* reason = nullptr) {
    const auto refuse = [reason](const std::string& message) {
        if (reason) {
            *reason = message;
        }
        return false;
    };
    if (reason) {
        reason->clear();
    }
    if (url.empty()) {
        return refuse("empty URL");
    }
    if (url.front() == '-') {
        return refuse("URL must not start with '-'");
    }
    for (unsigned char c : url) {
        if (c <= 0x1f || c == 0x7f) {
            return refuse("URL contains a control character");
        }
        if (c == ' ') {
            return refuse("URL contains whitespace; percent-encode spaces");
        }
    }
    const auto colon = url.find(':');
    // Single-letter schemes are rejected as potential Windows drive paths.
    if (colon == std::string::npos || colon < 2) {
        return refuse("URL requires a valid scheme of at least two characters");
    }
    std::string scheme;
    for (std::size_t i = 0; i < colon; ++i) {
        const char c = browserAsciiLower(url[i]);
        const bool alpha = c >= 'a' && c <= 'z';
        const bool digit = c >= '0' && c <= '9';
        if (!alpha && (i == 0 || (!digit && c != '+' && c != '-' && c != '.'))) {
            return refuse("URL has an invalid scheme");
        }
        scheme += c;
    }
    for (const auto& allowed : schemes) {
        if (allowed.size() != scheme.size()) {
            continue;
        }
        bool matches = true;
        for (std::size_t i = 0; i < scheme.size(); ++i) {
            if (browserAsciiLower(allowed[i]) != scheme[i]) {
                matches = false;
                break;
            }
        }
        if (matches) {
            return true;
        }
    }
    return refuse("scheme '" + scheme + "' is not allowed; pass it in the schemes list to allow it");
}

bool openBrowserUrl(const std::string& url);

} // namespace trussc::internal
