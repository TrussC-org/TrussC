#include "ClassGraph.h"
#include <limits>
#include <map>
#include <set>

namespace projectOps {
ClassGraph parseClassGraph(const nlohmann::json& reply, ClassGraphOptions options) {
    ClassGraph result;
    const auto classes = reply.find("classes");
    if (classes == reply.end() || !classes->is_array()) return result;
    struct Entry {
        ClassNode node;
        std::set<std::string> bases;
    };
    std::map<std::string, Entry> entries;
    bool available = !classes->empty();
    for (const auto& row : *classes) {
        if (!row.is_object()) {
            available = false;
            continue;
        }
        const auto type = row.find("type");
        if (type == row.end() || !type->is_string() || type->get_ref<const std::string&>().empty()) {
            available = false;
            continue;
        }
        const auto name = type->get<std::string>();
        auto& entry = entries[name];
        entry.node.type = name;
        const auto count = row.find("instances");
        if (count != row.end() && count->is_number_integer()) {
            const double value = count->get<double>();
            if (value >= 0 && value <= std::numeric_limits<int>::max()) entry.node.instances = int(value);
        }
        const auto inheritance = row.find("inheritanceAvailable");
        available = available && inheritance != row.end() && inheritance->is_boolean() && inheritance->get<bool>();
        const auto bases = row.find("bases");
        if (bases == row.end() || !bases->is_array()) available = false;
        else for (const auto& base : *bases) {
            if (base.is_string()) entry.bases.insert(base.get<std::string>());
            else available = false;
        }
    }
    std::set<std::string> baseNames;
    for (const auto& [name, entry] : entries) {
        (void)name;
        baseNames.insert(entry.bases.begin(), entry.bases.end());
    }
    for (const auto& name : baseNames) entries[name].node.type = name;
    std::set<std::string> hidden;
    std::vector<std::string> pending;
    for (const auto& name : {"trussc::Node", "tc::Node"}) {
        const auto found = entries.find(name);
        if (found != entries.end()) pending.insert(pending.end(), found->second.bases.begin(), found->second.bases.end());
    }
    while (!options.showFramework && !pending.empty()) {
        const auto name = pending.back();
        pending.pop_back();
        if (!hidden.insert(name).second) continue;
        const auto found = entries.find(name);
        if (found != entries.end()) pending.insert(pending.end(), found->second.bases.begin(), found->second.bases.end());
    }
    pending.clear();
    std::set<std::string> retained;
    for (auto& [name, entry] : entries) {
        entry.node.framework = name.starts_with("trussc::") || name.starts_with("tc::") || name.starts_with("tcx::") || name.starts_with("std::");
        entry.node.displayName = name;
        if (name.starts_with("trussc::")) entry.node.displayName = name.substr(8);
        else if (name.starts_with("tc::")) entry.node.displayName = name.substr(4);
        if (!entry.node.framework || (options.showFramework && !name.starts_with("std::"))) pending.push_back(name);
        if (name.starts_with("std::")) hidden.insert(name);
    }
    // Keep precisely the ancestors of user-owned classes, even through hidden bases.
    while (!pending.empty()) {
        auto name = pending.back();
        pending.pop_back();
        if (!retained.insert(name).second) continue;
        const auto& bases = entries.at(name).bases;
        pending.insert(pending.end(), bases.begin(), bases.end());
    }
    std::map<std::string, int> indices;
    for (const auto& [name, entry] : entries) {
        if (hidden.contains(name) || !retained.contains(name)) continue;
        indices[name] = int(result.nodes.size());
        result.nodes.push_back(entry.node);
    }
    result.inheritanceAvailable = available;
    if (available) for (const auto& [name, index] : indices) {
        for (const auto& base : entries.at(name).bases) {
            const auto found = indices.find(base);
            if (found != indices.end()) result.edges.emplace_back(found->second, index);
        }
    }
    return result;
}
bool classMethodName(const std::string& type, const std::string& function, std::string& method) {
    const std::string prefix = type + "::";
    if (!function.starts_with(prefix)) return false;
    const auto end = function.find('(', prefix.size());
    if (end == std::string::npos || function.find("::", prefix.size()) < end) return false;
    method = function.substr(prefix.size());
    return true;
}

}
