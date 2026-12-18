#pragma once
#include <filesystem>
#include <array>
#include <map>
#include <string>
#include <vector>

namespace projectOps {
struct FileBox {
    std::string name, relPath; // Header path when merged, otherwise source path.
    bool framework = false, hasHeader = false, hasSource = false;
    bool entry = false, vendored = false;
    int sourceCount = 0;
};
struct FileEdge {
    int from = 0, to = 0;
    bool conditional = false;
    bool fromHeader = false;
};
struct IncludeGraph {
    enum class Status { ok, notBuilt, unsupported };
    Status status = Status::notBuilt;
    std::vector<FileBox> boxes;
    std::vector<FileEdge> edges;
    // Per box: project-relative paths of every file it holds, headers first (empty for frameworks).
    std::vector<std::vector<std::string>> boxFiles;
    // Thread names observed in app/framework source naming calls.
    std::vector<std::string> appThreadNames, frameworkThreadNames;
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
    std::vector<bool> unreached;
};
FileOwnership fileOwnership(const IncludeGraph& graph, const std::vector<bool>& common);
constexpr double kCommonIncludeShare = 0.5;
std::vector<bool> commonFileBoxes(const IncludeGraph& graph);
constexpr int kSharedAreaMinimum = 3;
constexpr double kSharedAreaShare = 0.3;
int sharedAreaThreshold(int units);
std::string fileBoxBadge(const FileBox& box);
// Empty means not cross-area shared; otherwise the names identify the direct includer units.
std::vector<std::vector<std::string>> crossAreaFileBoxes(const IncludeGraph& graph,
    const std::vector<bool>& common);
std::vector<bool> shortcutFileEdges(const IncludeGraph& graph, const std::vector<bool>& common);
enum LifecycleSlot : size_t { lifecycleSetup, lifecycleUpdate, lifecycleDraw, lifecycleEvents,
    lifecycleAudio, lifecycleThreads, lifecycleCount };
using LifecycleDeclarations = std::array<std::vector<std::string>, lifecycleCount>;
using ClassLifecycle = std::map<std::string, LifecycleDeclarations>;
struct SourceLocation {
    std::string file;
    int line = 0; // 1-based; zero means unknown.
};
struct ClassDetails {
    std::vector<std::string> bases, reactions;
    std::map<std::string, int> declarationLines; // Project-relative file -> class line.
    std::map<std::string, SourceLocation> methodLocations;
};
using ClassSourceDetails = std::map<std::string, ClassDetails>;
// Source evidence, not proof that a method is called. Keys follow classFiles' simple class names.
std::map<std::string, std::vector<std::string>> classFiles(const std::filesystem::path& projectDir,
    ClassLifecycle* lifecycle = nullptr, ClassSourceDetails* details = nullptr);
std::vector<std::string> sourceThreadNames(const std::filesystem::path& directory, bool application = false);
IncludeGraph buildIncludeGraph(const std::filesystem::path& projectDir,
    const std::filesystem::path& buildDir, const std::string& appTarget);
}
