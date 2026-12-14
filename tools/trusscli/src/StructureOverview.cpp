#include "StructureOverview.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <functional>

namespace projectOps {
namespace {
std::string simpleType(std::string type) {
    const auto param = type.find('<');
    if (param != std::string::npos) type.resize(param);
    const auto scope = type.rfind("::");
    return scope == std::string::npos ? type : type.substr(scope + 2);
}
void append(OverviewRow& row, OverviewPart part, const char* separator = " · ") {
    if (!row.parts.empty()) row.parts.push_back({separator, {}, {}});
    row.parts.push_back(std::move(part));
}
std::string fixed(double value, const char* suffix, int precision = 1) {
    char text[80];
    std::snprintf(text, sizeof(text), "%.*f%s", precision, value, suffix);
    return text;
}
// Structural identities are interned bottom-up by the worker, never serialized
// recursively at each nesting level. Iterative emission also handles deep trees.
void sceneParts(OverviewRow& row, const StructureTree& nodes) {
    struct Action { const StructureTree* nodes; const StructureNode* node; int count; const char* text; };
    std::vector<Action> pending{{&nodes, nullptr, 0, nullptr}};
    while (!pending.empty()) {
        const auto action = pending.back();
        pending.pop_back();
        if (action.text) { row.parts.push_back({action.text, {}, {}}); continue; }
        if (action.node) {
            const auto& node = *action.node;
            auto label = node.type.empty() ? node.name : simpleType(node.type);
            if (label.empty()) continue;
            label += " ×" + std::to_string(action.count);
            row.parts.push_back({label, {}, node.id == "0" ? std::string{} : node.id});
            if (!node.children.empty()) {
                row.parts.push_back({" → (", {}, {}});
                pending.push_back({nullptr, nullptr, 0, ")"});
                pending.push_back({&node.children, nullptr, 0, nullptr});
            }
            continue;
        }
        std::vector<std::pair<const StructureNode*, int>> groups;
        std::map<size_t, size_t> indices;
        for (const auto& node : *action.nodes) {
            const auto [found, inserted] = indices.emplace(node.identity, groups.size());
            if (inserted) groups.emplace_back(&node, 1);
            else ++groups[found->second].second;
        }
        for (size_t i = groups.size(); i-- > 0;) {
            pending.push_back({nullptr, groups[i].first, groups[i].second, nullptr});
            if (i) pending.push_back({nullptr, nullptr, 0, " | "});
        }
    }
}
}
std::vector<OverviewRow> structureOverview(const IncludeGraph& files,
    const std::map<std::string, std::vector<std::string>>& classes,
    const ClassLifecycle& lifecycle, const ClassSourceDetails& details,
    const std::vector<std::string>& addons, const MonitorSnapshot* monitor) {
    std::vector<OverviewRow> result;
    auto fileFor = [&](const std::string& name) {
        const auto it = classes.find(simpleType(name));
        return it == classes.end() || it->second.empty() ? std::string{} : it->second.front();
    };
    auto sourcePart = [&](std::string text, const std::string& name, const std::string& method = "") {
        OverviewPart part{std::move(text), fileFor(name), {}};
        const auto info = details.find(name);
        if (info == details.end()) return part;
        const auto location = info->second.methodLocations.find(method);
        if (location != info->second.methodLocations.end()) {
            part.file = location->second.file;
            part.line = location->second.line;
        } else {
            const auto declaration = info->second.declarationLines.find(part.file);
            if (declaration != info->second.declarationLines.end()) part.line = declaration->second;
        }
        return part;
    };
    auto keep = [&](OverviewRow row) { if (!row.parts.empty()) result.push_back(std::move(row)); };
    OverviewRow addonRow{"Addons", {}};
    for (const auto& name : addons) append(addonRow, {name, {}, {}}, ", ");
    keep(std::move(addonRow));
    OverviewRow entry{"Entry", {}};
    for (const auto& box : files.boxes) if (box.entry) append(entry, {box.relPath, box.relPath, {}});
    for (const auto& [name, info] : details) {
        if (std::any_of(info.bases.begin(), info.bases.end(), [](const auto& base) { return base == "App" || base == "tc::App" || base == "trussc::App"; }))
            append(entry, sourcePart(name + " (App)", name));
    }
    keep(std::move(entry));
    const bool live = monitor && monitor->state == MonitorSnapshot::State::Connected;
    OverviewRow scene{"Scene", {}};
    if (live && monitor->classGraphLive && monitor->structureTree) {
        sceneParts(scene, *monitor->structureTree);
        if (!scene.parts.empty()) scene.parts.push_back({" (live)", {}, {}});
    }
    keep(std::move(scene));
    const bool measured = live && !monitor->profileUnsupported && !monitor->profileLastRun && monitor->profile.running.value_or(false) && monitor->profile.supported.value_or(true);
    std::map<std::string, int> instances;
    if (live && monitor->classGraphLive && monitor->structureTree) {
        std::vector<const StructureNode*> pending;
        for (const auto& root : *monitor->structureTree) pending.push_back(&root);
        while (!pending.empty()) {
            const auto* node = pending.back(); pending.pop_back();
            if (!node->type.empty()) ++instances[simpleType(node->type)];
            for (const auto& child : node->children) pending.push_back(&child);
        }
    }
    OverviewRow roles{"Roles", {}};
    const char* names[] = {"setup", "update", "draw", "events", "audio"};
    for (const auto& [name, declarations] : lifecycle) {
        std::vector<std::string> types;
        if (measured) {
            // Like the Files strip, stack credit uses source classes even when a
            // helper has no scope-attributed profiler class counter or override.
            if (monitor->profile.hasLifecycleStacks) types.push_back(name);
            else for (const auto& row : monitor->profile.classes)
                if (simpleType(row.type) == name) types.push_back(row.type);
        }
        const auto weights = measured ? lifecycleWeights(monitor->profile, types) : std::array<LifecycleWeight, lifecycleCount>{};
        std::string value;
        for (size_t slot = 0; slot < 5; ++slot) {
            std::string role;
            if (weights[slot].available && weights[slot].samples > 0) role = std::string(names[slot]) + " " + (weights[slot].share < .005 ? "<1%" : fixed(weights[slot].share * 100, "%", 0));
            else if (!declarations[slot].empty()) role = std::string(names[slot]);
            if (!role.empty()) { if (!value.empty()) value += ", "; value += role; }
        }
        auto label = name;
        if (instances[name] > 1) label += " ×" + std::to_string(instances[name]);
        if (!value.empty()) append(roles, sourcePart(label + ": " + value, name));
    }
    OverviewRow reacts{"Reacts", {}};
    for (const auto& [name, info] : details) for (const auto& reaction : info.reactions)
        append(reacts, sourcePart(reaction + " → " + name, name, reaction));
    keep(std::move(reacts));
    OverviewRow frame{"Frame", {}};
    if (measured) {
        const std::pair<size_t, const char*> phases[] = {{phaseUpdate, "update"}, {phaseDraw, "draw"}, {phaseEvent, "events"}};
        for (const auto& [phase, name] : phases) {
            double samples = 0;
            bool known = false;
            for (const auto& row : monitor->profile.classes) if (row.byPhase[phase] && std::isfinite(*row.byPhase[phase]) && *row.byPhase[phase] >= 0) {
                samples += *row.byPhase[phase]; known = true;
            }
            const auto ms = known ? profileMilliseconds(samples, monitor->profile.sampleHz, monitor->profile.seconds, monitor->frameFps()) : std::nullopt;
            if (ms) append(frame, {std::string(name) + " " + fixed(*ms, " ms"), {}, {}});
        }
    }
    keep(std::move(frame));
    OverviewRow threads{"Threads", {}};
    using Labels = std::vector<std::pair<std::string, int>>;
    Labels appLabels, frameworkLabels, systemLabels;
    int frameworkCount = 0, systemCount = 0;
    auto matchesName = [](const std::string& label, const std::string& name) {
        if (name.empty()) return false;
        if (label == name) return true;
        // Match production normalizeThreadName on both supported OS limits.
        for (size_t limit : {size_t{15}, size_t{63}}) if (name.size() > limit) {
            size_t end = limit;
            while (end && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80) --end;
            if (label == name.substr(0, end)) return true;
        }
        return false;
    };
    auto hasName = [&](const auto& names, const std::string& label) {
        return std::any_of(names.begin(), names.end(), [&](const auto& name) { return matchesName(label, name); });
    };
    if (measured) for (const auto& thread : monitor->profile.threads) {
        const auto label = profileThreadLabel(thread);
        bool app = thread.main || hasName(files.appThreadNames, label);
        for (const auto& [name, declarations] : lifecycle) {
            const auto info = details.find(name);
            const bool subclass = info != details.end() && std::any_of(info->second.bases.begin(), info->second.bases.end(),
                [](const auto& base) { return simpleType(base) == "Thread"; });
            if (subclass || !declarations[lifecycleThreads].empty()) {
                app |= matchesName(label, name);
                // Callable-derived profiler labels identify source-declared thread code.
                if (!thread.entry.empty()) {
                    const auto callable = threadCallable(thread.entry);
                    app |= callable && (callable->starts_with(name + "::") || callable->find("::" + name + "::") != std::string::npos);
                }
            }
        }
        const bool framework = !thread.main && hasName(files.frameworkThreadNames, label);
        auto& labels = thread.main || (app && !framework) ? appLabels : framework ? frameworkLabels : systemLabels;
        if (&labels == &frameworkLabels) ++frameworkCount;
        if (&labels == &systemLabels) ++systemCount;
        auto found = std::find_if(labels.begin(), labels.end(), [&](const auto& item) { return item.first == label; });
        if (found == labels.end()) labels.emplace_back(label, 1);
        else ++found->second;
    }
    auto collapsed = [](const Labels& labels) {
        std::string text;
        for (const auto& [label, count] : labels) {
            if (!text.empty()) text += " · ";
            text += label + (count > 1 ? " ×" + std::to_string(count) : "");
        }
        return text;
    };
    for (const auto& [label, count] : appLabels)
        append(threads, {label + (count > 1 ? " ×" + std::to_string(count) : ""), {}, {}});
    for (const auto& [name, declarations] : lifecycle) if (!declarations[lifecycleThreads].empty())
        append(threads, sourcePart(name + ": thread code", name, "threadedFunction"));
    if (measured && !monitor->profile.threads.empty()) {
        append(threads, {"framework " + std::to_string(frameworkCount), {}, {}});
        append(threads, {"system " + std::to_string(systemCount), {}, {}});
        threads.threadDetails = "app: " + (appLabels.empty() ? std::string("(none)") : collapsed(appLabels)) +
            "\nframework " + std::to_string(frameworkCount) + ": " + (frameworkLabels.empty() ? std::string("(none)") : collapsed(frameworkLabels)) +
            "\nsystem " + std::to_string(systemCount) + ": " + (systemLabels.empty() ? std::string("(none)") : collapsed(systemLabels));
    }
    keep(std::move(threads));
    keep(std::move(roles));
    // Notice lists only facts the Hub already shows elsewhere: here, the files the
    // Files view shelves as not reached from main (unused classes included).
    OverviewRow notice{"Notice", {}};
    notice.attention = true;
    if (files.status == IncludeGraph::Status::ok) {
        const auto ownership = fileOwnership(files, commonFileBoxes(files));
        std::vector<OverviewPart> unreached;
        for (size_t i = 0; i < files.boxes.size() && i < ownership.unreached.size(); ++i) {
            const auto& box = files.boxes[i];
            if (ownership.unreached[i] && !box.framework && !box.vendored)
                unreached.push_back({std::filesystem::path(box.relPath).filename().string(), box.relPath, {}});
        }
        if (!unreached.empty()) {
            notice.parts.push_back({"not reached from main: ", {}, {}});
            for (size_t i = 0; i < unreached.size(); ++i) {
                if (i) notice.parts.push_back({", ", {}, {}});
                notice.parts.push_back(std::move(unreached[i]));
            }
        }
    }
    keep(std::move(notice));
    return result;
}
const std::vector<OverviewRow>& StructureOverviewCache::get(const IncludeGraph& files,
    const std::map<std::string, std::vector<std::string>>& classes,
    const ClassLifecycle& lifecycle, const ClassSourceDetails& details,
    const std::vector<std::string>& addons, const MonitorSnapshot* monitor,
    std::uint64_t sourceRevision) {
    const Key key{sourceRevision, monitor ? monitor->pid : 0,
        monitor ? monitor->classGraphRevision : 0, monitor ? monitor->profileRevision : 0,
        monitor ? static_cast<int>(monitor->state) : -1,
        monitor && monitor->classGraphLive, monitor && monitor->profileUnsupported,
        monitor && monitor->profileLastRun, monitor && monitor->profile.running.value_or(false),
        monitor ? monitor->frameFps() : std::nullopt};
    if (!key_ || *key_ != key || addons_ != addons) {
        rows_ = structureOverview(files, classes, lifecycle, details, addons, monitor);
        key_ = key;
        addons_ = addons;
        ++rebuilds_;
    }
    return rows_;
}
std::string overviewText(const std::vector<OverviewRow>& rows) {
    std::string text;
    for (const auto& row : rows) {
        text += row.label + "\t";
        for (const auto& part : row.parts) text += part.text;
        text += '\n';
        if (!row.threadDetails.empty()) text += row.threadDetails + '\n';
    }
    return text;
}
}
