#pragma once
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace trussc::internal {
// The browser backend applies the same 256 MiB whole-file bound.
constexpr uint64_t webDropContentLimit = 256u * 1024u * 1024u;

// One drop owns an isolated folder; index subfolders also isolate duplicate names.
// Copies survive callbacks and later drops, and are removed at Runtime shutdown.
struct WebDropFiles {
    std::filesystem::path folder;
    std::vector<std::filesystem::path> files;

    bool store(size_t index, const std::string& inputName, const void* data, uint64_t size) {
        const auto name = std::filesystem::u8path(inputName).filename();
        if (size > webDropContentLimit || name.empty() || name == "." || name == ".." ||
            (size && !data)) return false;
        const auto path = folder / std::to_string(index) / name;
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        if (error) return false;
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        if (size) output.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
        output.close();
        if (!output) {
            std::filesystem::remove(path, error);
            return false;
        }
        files.push_back(path);
        return true;
    }
};
}
