#pragma once
#include <string>

namespace trussc {
// Name only the calling thread. Available in every build; no profiler registration.
// Linux/macOS truncate at a UTF-8 boundary within 15/63 bytes and log once per truncated naming call.
void setCurrentThreadName(const std::string& name);
namespace internal {
std::string normalizeThreadName(const std::string& name);
std::string defaultThreadName(const char* type);
void applyThreadName(const std::string& name);
}
} // namespace trussc
