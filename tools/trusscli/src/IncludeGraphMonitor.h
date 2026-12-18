#pragma once
#include "IncludeGraph.h"
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace projectOps {
struct IncludeGraphSnapshot {
    IncludeGraph graph;
    std::map<std::string, std::vector<std::string>> classes;
    ClassLifecycle lifecycle;
    ClassSourceDetails details;
    std::filesystem::path projectDir;
    std::uint64_t revision = 0;
    bool loading = false;
};
// One worker owns filesystem reads. New requests supersede in-flight results.
class IncludeGraphMonitor {
public:
    IncludeGraphMonitor();
    ~IncludeGraphMonitor();
    void filesVisible(bool visible, const std::filesystem::path& projectDir,
        const std::filesystem::path& buildDir, const std::string& appTarget);
    void buildFinished(const std::filesystem::path& projectDir,
        const std::filesystem::path& buildDir, const std::string& appTarget);
    IncludeGraphSnapshot snapshot() const;
private:
    void request(const std::filesystem::path& projectDir,
        const std::filesystem::path& buildDir, const std::string& appTarget);
    void poll();
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    IncludeGraphSnapshot data_;
    std::filesystem::path project_, build_;
    std::string target_;
    std::uint64_t generation_ = 0;
    bool visible_ = false, pending_ = false, done_ = false;
    std::thread worker_;
};
}
