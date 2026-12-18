#include "SourceLocator.h"
#include <algorithm>
#include <charconv>
#include <set>
#ifdef __APPLE__
#include "ProcessCapture.h"
#endif

namespace projectOps {
std::optional<std::pair<std::string, int>> parseAtosLocation(const std::string& line) {
    const auto end = line.find_last_not_of(" \t\r\n");
    if (end == std::string::npos || line[end] != ')') return {};
    const auto start = line.rfind('(', end);
    const auto colon = line.rfind(':', end);
    if (start == std::string::npos || colon == std::string::npos || colon <= start + 1 || colon >= end - 1) return {};
    int number = 0;
    const auto result = std::from_chars(line.data() + colon + 1, line.data() + end, number);
    if (result.ec != std::errc{} || result.ptr != line.data() + end || number <= 0) return {};
    return std::pair{line.substr(start + 1, colon - start - 1), number};
}
std::string findProjectSource(const std::filesystem::path& project, const std::string& basename,
                              const std::vector<std::string>& preferred) {
    namespace fs = std::filesystem;
    if (basename.empty()) return {};
    const std::set<std::string> skipped = {"bin", "addons", "lib", "libs", "vendor", "vendors", "third_party", "thirdparty", "3rdparty", "external", "externals", "extern", "deps"};
    std::vector<std::string> matches;
    std::error_code error;
    fs::recursive_directory_iterator it(project, fs::directory_options::skip_permission_denied, error), end;
    for (; !error && it != end; it.increment(error)) {
        const auto name = it->path().filename().string();
        if (it->is_directory(error)) {
            if ((!name.empty() && name[0] == '.') || name.starts_with("build") || skipped.contains(name)) it.disable_recursion_pending();
        } else if (name == fs::path(basename).filename() && it->is_regular_file(error)) {
            matches.push_back(it->path().lexically_relative(project).generic_string());
        }
    }
    const auto isPreferred = [&](const std::string& path) {
        return std::any_of(preferred.begin(), preferred.end(), [&](const auto& entry) {
            const fs::path candidate(entry);
            return (candidate.is_absolute() ? candidate.lexically_relative(project) : candidate).lexically_normal().generic_string() == path;
        });
    };
    std::sort(matches.begin(), matches.end(), [&](const auto& a, const auto& b) {
        if (isPreferred(a) != isPreferred(b)) return isPreferred(a);
        if (a.size() != b.size()) return a.size() < b.size();
        return a < b;
    });
    return matches.empty() ? std::string{} : matches.front();
}
std::optional<std::pair<std::string, int>> locateAddress(int64_t pid, const std::string& address) {
#ifdef __APPLE__
    if (pid <= 0 || address.empty() || address.find_first_not_of("0123456789abcdefABCDEFxX") != std::string::npos) return {};
    std::string output;
    ProcessOptions options;
    options.timeout = std::chrono::seconds(5);
    const auto result = runProcess({"/usr/bin/atos", "-p", std::to_string(pid), address},
        [&](const char* data, size_t size) { output.append(data, size); }, options);
    if (result.exitCode == 0) return parseAtosLocation(output);
#else
    (void)pid;
    (void)address;
#endif
    return {};
}
}
