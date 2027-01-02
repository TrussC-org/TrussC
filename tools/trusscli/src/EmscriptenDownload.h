#pragma once
#include <cstdint>
#include <functional>
#include <string>

namespace emscriptenSdk {
// One consent snapshot, shared by CLI and Hub presentation. The location is
// resolved once before approval and reused by installation.
struct DownloadInfo {
    std::string version;
    uint64_t downloadBytes = 0;
    std::string disk; // Approximate installed footprint.
    std::string location;
    int archiveCount = 1;
};
using ConfirmDownload = std::function<bool(const DownloadInfo&)>;
}
