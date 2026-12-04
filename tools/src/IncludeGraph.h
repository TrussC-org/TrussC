#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace projectOps {
struct FileBox {
    std::string name, relPath; // Header path when merged, otherwise source path.
    bool framework = false, hasHeader = false, hasSource = false;
};
struct FileEdge {
    int from = 0, to = 0;
    bool conditional = false;
};
struct IncludeGraph {
    enum class Status { ok, notBuilt, unsupported };
    Status status = Status::notBuilt;
    std::vector<FileBox> boxes;
    std::vector<FileEdge> edges;
    int unresolvedIncludes = 0;
    bool possiblyStale = false;
};
struct FileFrame {
    int owner = -1;
    int parent = -1;
    std::vector<int> members;
};
struct FileOwnership {
    std::vector<int> frame;
    std::vector<FileFrame> frames;
    std::vector<bool> spine;
};
FileOwnership fileOwnership(const IncludeGraph& graph, const std::vector<bool>& common);
constexpr double kCommonIncludeShare = 0.5;
std::vector<bool> commonFileBoxes(const IncludeGraph& graph);
constexpr int kSharedAreaCount = 3;
// Empty means not cross-area shared; otherwise the names identify the direct includer units.
std::vector<std::vector<std::string>> crossAreaFileBoxes(const IncludeGraph& graph,
    const std::vector<bool>& common);
std::vector<bool> shortcutFileEdges(const IncludeGraph& graph, const std::vector<bool>& common);
IncludeGraph buildIncludeGraph(const std::filesystem::path& projectDir,
    const std::filesystem::path& buildDir, const std::string& appTarget);
}
