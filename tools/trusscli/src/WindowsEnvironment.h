#pragma once

#include <filesystem>
#include <string>

namespace projectOps::detail {
// Match path::string()/generic_string() and the other CreateProcessW inputs.
// TrussC's manifest selects UTF-8 on supported Windows versions; otherwise
// filesystem uses the process ANSI code page in both directions.
inline std::wstring windowsEnvironmentString(const std::string& value) {
    return std::filesystem::path(value).wstring();
}
}
