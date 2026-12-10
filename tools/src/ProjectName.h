#pragma once

#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string>

// CMP0037 permits ASCII letters, digits, '_', '.', '+', '-'. Replace each
// other character with one '_': a whole UTF-8 sequence counts as one character
// (日本語 -> ___), and an invalid byte counts as one. Locale-independent; valid
// names stay unchanged, including leading digits.
inline std::string sanitizeProjectName(const std::string& input) {
    std::string name;
    for (size_t i = 0; i < input.size();) {
        const unsigned char ch = static_cast<unsigned char>(input[i]);
        const bool allowed = (ch >= 'a' && ch <= 'z') ||
            (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') ||
            ch == '_' || ch == '.' || ch == '+' || ch == '-';
        if (allowed) { name += char(ch); ++i; continue; }
        name += '_';
        // Length of a well-formed UTF-8 sequence (RFC 3629: no overlongs,
        // surrogates or values above U+10FFFF); anything else is one byte.
        size_t length = ch >= 0xF0 && ch <= 0xF4 ? 4 : ch >= 0xE0 && ch <= 0xEF ? 3 : ch >= 0xC2 && ch <= 0xDF ? 2 : 1;
        unsigned char low = 0x80, high = 0xBF; // allowed range of the second byte
        if (ch == 0xE0) low = 0xA0;
        if (ch == 0xED) high = 0x9F;
        if (ch == 0xF0) low = 0x90;
        if (ch == 0xF4) high = 0x8F;
        size_t next = i + 1;
        while (next < i + length && next < input.size()) {
            const unsigned char c = static_cast<unsigned char>(input[next]);
            if (next == i + 1 ? (c < low || c > high) : (c & 0xC0) != 0x80) break;
            ++next;
        }
        i = next == i + length ? next : i + 1;
    }
    if (name.empty()) return "app";

    // CMake's built-in targets (including optional CTest/CPack targets).
    for (const char* reserved : {"all", "clean", "help", "install", "test",
             "package", "package_source", "edit_cache", "rebuild_cache",
             "preinstall", "ALL_BUILD", "ZERO_CHECK", "INSTALL"}) {
        if (name == reserved) return "app_" + name;
    }

    // Windows device names remain reserved with an extension, e.g. CON.exe.
    std::string device = name.substr(0, name.find('.'));
    for (char& ch : device) {
        if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
    }
    if (device == "CON" || device == "PRN" || device == "AUX" || device == "NUL" ||
        (device.size() == 4 && (device.compare(0, 3, "COM") == 0 ||
                               device.compare(0, 3, "LPT") == 0) &&
         device[3] >= '1' && device[3] <= '9')) {
        return "app_" + name;
    }
    return name;
}

// A value from a CMake cache ("KEY:TYPE=value" lines); empty when the key or file is missing.
inline std::string readCmakeCacheValue(const std::filesystem::path& cache, const std::string& key) {
    std::ifstream file(cache);
    std::string line;
    const std::string prefix = key + ":";
    while (std::getline(file, line)) {
        if (line.rfind(prefix, 0) != 0) continue;
        const size_t eq = line.find('=');
        if (eq != std::string::npos) return line.substr(eq + 1);
    }
    return "";
}

// File name of the built desktop app (bin/<name>.app, <name>.exe or <name>). trussc_app()
// records it as TC_APP_OUTPUT_NAME (local.cmake's TC_OUTPUT_NAME, else the target); before
// the first configure, or for builds made before it was recorded, the target name.
inline std::string builtAppName(const std::filesystem::path& buildDir, const std::string& targetName) {
    const std::string name = readCmakeCacheValue(buildDir / "CMakeCache.txt", "TC_APP_OUTPUT_NAME");
    return name.empty() ? targetName : name;
}
