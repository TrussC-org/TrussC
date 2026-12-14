#pragma once
#include "RunMonitor.h"
#include <tuple>

namespace projectOps {
struct OverviewPart {
    std::string text, file, node;
    int line = 0;
};
struct OverviewRow {
    std::string label;
    std::vector<OverviewPart> parts;
    std::string threadDetails = {};
    bool attention = false; // Drawn highlighted (the Notice row).
};
std::vector<OverviewRow> structureOverview(const IncludeGraph& files,
    const std::map<std::string, std::vector<std::string>>& classes,
    const ClassLifecycle& lifecycle, const ClassSourceDetails& details,
    const std::vector<std::string>& addons, const MonitorSnapshot* monitor);
// Source scans and poll revisions invalidate the model; rendering only reads rows.
class StructureOverviewCache {
public:
    const std::vector<OverviewRow>& get(const IncludeGraph& files,
        const std::map<std::string, std::vector<std::string>>& classes,
        const ClassLifecycle& lifecycle, const ClassSourceDetails& details,
        const std::vector<std::string>& addons, const MonitorSnapshot* monitor,
        std::uint64_t sourceRevision);
    size_t rebuilds() const { return rebuilds_; }
private:
    using Key = std::tuple<std::uint64_t, int64_t, unsigned, unsigned, int, bool, bool, bool, bool, std::optional<double>>;
    std::optional<Key> key_;
    std::vector<std::string> addons_;
    std::vector<OverviewRow> rows_;
    size_t rebuilds_ = 0;
};
std::string overviewText(const std::vector<OverviewRow>& rows);
}
