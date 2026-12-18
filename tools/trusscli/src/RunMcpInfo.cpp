#include "RunMcpInfo.h"
#include <fstream>
#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <sddl.h>
#pragma comment(lib, "advapi32.lib")
#else
#include <cerrno>
#include <unistd.h>
#include <sys/stat.h>
#ifdef __APPLE__
#include <sys/sysctl.h>
#include <sys/proc.h>
#endif
#endif

namespace projectOps {
std::string processStartTime(int64_t pid) {
    if (pid <= 0) return {};
#ifdef _WIN32
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(pid));
    if (!process) return {};
    FILETIME created{}, exited{}, kernel{}, user{};
    DWORD status = 0;
    const bool ok = GetProcessTimes(process, &created, &exited, &kernel, &user) &&
        GetExitCodeProcess(process, &status) && status == STILL_ACTIVE;
    CloseHandle(process);
    if (!ok) return {};
    return std::to_string((static_cast<uint64_t>(created.dwHighDateTime) << 32) | created.dwLowDateTime);
#elif defined(__APPLE__)
    int mib[] = {CTL_KERN, KERN_PROC, KERN_PROC_PID, static_cast<int>(pid)};
    kinfo_proc process{};
    size_t size = sizeof(process);
    if (sysctl(mib, 4, &process, &size, nullptr, 0) != 0 || size == 0) return {};
    const auto& started = process.kp_proc.p_starttime;
    return std::to_string(started.tv_sec) + ":" + std::to_string(started.tv_usec);
#elif defined(__linux__)
    std::ifstream input("/proc/" + std::to_string(pid) + "/stat");
    std::string line;
    if (!std::getline(input, line)) return {};
    // The comm field can contain spaces and parentheses; fields after its last ')' are fixed.
    const auto end = line.rfind(')');
    if (end == std::string::npos) return {};
    std::istringstream fields(line.substr(end + 1));
    std::string value;
    for (int field = 3; field <= 22; ++field) {
        if (!(fields >> value)) return {};
        if (field == 3 && (value == "Z" || value == "X")) return {};
    }
    // Boot identity also rejects attachment records left across a reboot.
    std::ifstream boot("/proc/sys/kernel/random/boot_id");
    std::string bootId;
    if (!std::getline(boot, bootId)) return {};
    return bootId + ":" + value;
#else
    return {};
#endif
}
bool processIdentityMatches(int64_t pid, const std::string& startTime) {
    return !startTime.empty() && processStartTime(pid) == startTime;
}
void writeRunMcpInfo(const std::filesystem::path& path, const nlohmann::json& info) {
    if (info.value("startTime", std::string{}).empty())
        throw std::runtime_error("could not identify the running app");
    const auto text = info.dump() + "\n";
#ifdef _WIN32
    // A protected owner-only DACL is the Windows equivalent of mode 0600.
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;OW)", SDDL_REVISION_1, &descriptor, nullptr))
        throw std::runtime_error("could not protect run-mcp.json");
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor, FALSE};
    auto temporary = path;
    temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    HANDLE output = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, &security, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    LocalFree(descriptor);
    if (output == INVALID_HANDLE_VALUE) throw std::runtime_error("could not create run-mcp.json");
    size_t offset = 0;
    bool ok = true;
    while (offset < text.size()) {
        DWORD written = 0;
        const auto count = static_cast<DWORD>((std::min)(text.size() - offset, size_t{65536}));
        if (!WriteFile(output, text.data() + offset, count, &written, nullptr) || !written) { ok = false; break; }
        offset += written;
    }
    if (!CloseHandle(output)) ok = false;
    if (ok) ok = MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    if (!ok) {
        DeleteFileW(temporary.c_str());
        throw std::runtime_error("could not publish run-mcp.json");
    }
#else
    // mkstemp creates mode 0600 before any token bytes are written. Rename also
    // replaces an old file without following a destination symlink.
    const auto pattern = path.string() + ".XXXXXX";
    std::vector<char> temporary(pattern.begin(), pattern.end());
    temporary.push_back('\0');
    const int fd = mkstemp(temporary.data());
    if (fd < 0) throw std::runtime_error("could not create run-mcp.json");
    bool ok = fchmod(fd, 0600) == 0;
    size_t offset = 0;
    while (ok && offset < text.size()) {
        const auto count = ::write(fd, text.data() + offset, text.size() - offset);
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) { ok = false; break; }
        offset += static_cast<size_t>(count);
    }
    if (::close(fd) != 0) ok = false;
    std::error_code error;
    if (ok) std::filesystem::rename(temporary.data(), path, error);
    if (!ok || error) {
        std::filesystem::remove(temporary.data(), error);
        throw std::runtime_error("could not publish run-mcp.json");
    }
#endif
}
}
