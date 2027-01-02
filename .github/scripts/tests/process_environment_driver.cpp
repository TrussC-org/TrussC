// Headless driver linked to the real ProcessCapture.cpp on Linux and Windows.
#include "ProcessCapture.h"
#include "WindowsEnvironment.h"
#include <cassert>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <string>

#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#endif

namespace {
const std::string expected = u8"C:\\Users\\山田\\日本語 cache\\.emscripten\n"
                             u8"継承 日本語\n環境の値\n\na=b;\"c\"\n";

#ifdef _WIN32
std::wstring wideValue(const wchar_t* key) {
    const DWORD size = GetEnvironmentVariableW(key, nullptr, 0);
    if (!size) return {};
    std::wstring value(size, L'\0');
    const DWORD length = GetEnvironmentVariableW(key, value.data(), size);
    assert(length < size);
    value.resize(length);
    return value;
}

std::string utf8(const std::wstring& value) {
    if (value.empty()) return {};
    const int length = static_cast<int>(value.size());
    const int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), length, nullptr, 0, nullptr, nullptr);
    assert(size > 0);
    std::string result(static_cast<size_t>(size), '\0');
    assert(WideCharToMultiByte(CP_UTF8, 0, value.data(), length, result.data(), size, nullptr, nullptr) == size);
    return result;
}
#endif

int printEnvironment() {
#ifdef _WIN32
    // Read Unicode directly and emit UTF-8 bytes, independent of the console.
    std::string output;
    for (const wchar_t* key : {L"TRUSSC_ENV_OVERRIDE", L"TRUSSC_ENV_INHERITED", L"環境_KEY",
                               L"TRUSSC_ENV_EMPTY", L"TRUSSC_ENV_ASCII"}) {
        output += utf8(wideValue(key)) + '\n';
    }
    wchar_t* block = GetEnvironmentStringsW();
    assert(block);
    std::wstring previousKey;
    int overrides = 0, unicodeOverrides = 0;
    bool emptyPresent = false;
    for (const wchar_t* entry = block; *entry; entry += wcslen(entry) + 1) {
        const std::wstring text = entry;
        const auto separator = text.find(L'=', text[0] == L'=' ? 1 : 0);
        const auto key = text.substr(0, separator);
        if (CompareStringOrdinal(key.c_str(), -1, L"TRUSSC_ENV_OVERRIDE", -1, TRUE) == CSTR_EQUAL)
            ++overrides;
        if (CompareStringOrdinal(key.c_str(), -1, L"Ä_TRUSSC_ENV", -1, TRUE) == CSTR_EQUAL) {
            ++unicodeOverrides;
            assert(text.substr(separator + 1) == L"replaced");
        }
        if (CompareStringOrdinal(key.c_str(), -1, L"TRUSSC_ENV_EMPTY", -1, TRUE) == CSTR_EQUAL)
            emptyPresent = true;
        if (!previousKey.empty()) assert(CompareStringOrdinal(previousKey.c_str(), -1, key.c_str(), -1, TRUE) == CSTR_LESS_THAN);
        previousKey = key;
    }
    assert(overrides == 1);
    assert(unicodeOverrides == 1);
    assert(emptyPresent);
    FreeEnvironmentStringsW(block);
#else
    std::string output;
    for (const char* key : {"TRUSSC_ENV_OVERRIDE", "TRUSSC_ENV_INHERITED", u8"環境_KEY",
                            "TRUSSC_ENV_EMPTY", "TRUSSC_ENV_ASCII"}) {
        const char* value = std::getenv(key);
        assert(value);
        output += std::string(value) + '\n';
    }
#endif
    assert(output == expected);
    assert(std::fwrite(output.data(), 1, output.size(), stdout) == output.size());
    return 0;
}
}

int main(int argc, char** argv) {
#ifdef _WIN32
    assert(_setmode(_fileno(stdout), _O_BINARY) != -1);
#endif
    if (argc == 2 && std::string(argv[1]) == "--child") return printEnvironment();
    projectOps::ProcessOptions options;
#ifdef _WIN32
    // The same source encoding as EmscriptenSdk::environment(): path::string().
    // The test executable embeds the same UTF-8 process manifest as trusscli.
    assert(GetACP() == CP_UTF8);
    const auto value = std::filesystem::path(L"C:\\Users\\山田\\日本語 cache\\.emscripten").string();
    const auto key = std::filesystem::path(L"環境_KEY").string();
    assert(projectOps::detail::windowsEnvironmentString(value) == L"C:\\Users\\山田\\日本語 cache\\.emscripten");
    assert(projectOps::detail::windowsEnvironmentString(key) == L"環境_KEY");
    assert(SetEnvironmentVariableW(L"TrussC_Env_Override", L"old"));
    assert(SetEnvironmentVariableW(L"TRUSSC_ENV_INHERITED", L"継承 日本語"));
    assert(SetEnvironmentVariableW(L"TRUSSC_ENV_EMPTY", L"old"));
    assert(SetEnvironmentVariableW(L"Ä_TRUSSC_ENV", L"old"));
    options.environment[std::filesystem::path(L"ä_trussc_env").string()] = "replaced";
#else
    const std::string value = u8"C:\\Users\\山田\\日本語 cache\\.emscripten";
    const std::string key = u8"環境_KEY";
    assert(setenv("TRUSSC_ENV_OVERRIDE", "old", 1) == 0);
    assert(setenv("TRUSSC_ENV_INHERITED", u8"継承 日本語", 1) == 0);
    assert(setenv("TRUSSC_ENV_EMPTY", "old", 1) == 0);
#endif
    options.environment.insert({{"TRUSSC_ENV_OVERRIDE", value}, {key, u8"環境の値"},
                                {"TRUSSC_ENV_EMPTY", ""}, {"TRUSSC_ENV_ASCII", "a=b;\"c\""}});
    options.timeout = std::chrono::seconds(20);
    std::string output;
    const auto result = projectOps::runProcess({std::filesystem::absolute(argv[0]).string(), "--child"},
        [&](const char* data, size_t size) { output.append(data, size); }, options);
    assert(result.exitCode == 0 && !result.stopped && !result.timedOut);
    assert(output == expected);
#ifdef _WIN32
    assert(wideValue(L"TRUSSC_ENV_OVERRIDE") == L"old");
    assert(wideValue(L"TRUSSC_ENV_EMPTY") == L"old");
#else
    assert(std::string(std::getenv("TRUSSC_ENV_OVERRIDE")) == "old");
    assert(std::string(std::getenv("TRUSSC_ENV_EMPTY")) == "old");
#endif
    assert(std::fwrite(output.data(), 1, output.size(), stdout) == output.size());
}
