#include "ClassGraph.h"
#include <limits>
#include <map>
#include <set>
#include <functional>
#include <algorithm>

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
ClassMembers parseClassMembers(const nlohmann::json& reply) {
    ClassMembers result;
    bool first = true;
    std::function<void(const nlohmann::json&)> visit = [&](const nlohmann::json& node) {
        if (!node.is_object()) return;
        auto type = node.find("type");
        auto id = node.find("id");
        auto members = node.find("members");
        if (type != node.end() && type->is_string() && id != node.end() && id->is_number_unsigned() && members != node.end() && members->is_object()) {
            const auto name = type->get<std::string>();
            const auto number = id->get<uint64_t>();
            auto found = result.types.find(name);
            if (found == result.types.end() || number < found->second.id) result.types[name] = {number, *members};
            std::set<std::string> keys;
            for (auto it = members->begin(); it != members->end(); ++it) keys.insert(it.key());
            if (first) result.commonKeys = keys;
            else {
                std::set<std::string> common;
                std::set_intersection(keys.begin(), keys.end(), result.commonKeys.begin(), result.commonKeys.end(), std::inserter(common, common.end()));
                result.commonKeys = std::move(common);
            }
            first = false;
        }
        auto children = node.find("children");
        if (children != node.end() && children->is_array()) for (const auto& child : *children) visit(child);
    };
    if (reply.is_object() && reply.contains("tree")) visit(reply["tree"]);
    return result;
}
nlohmann::json ownClassMembers(const ClassMembers& members, const ClassGraph& graph, const std::string& type) {
    auto found = members.types.find(type);
    if (found == members.types.end()) return nlohmann::json::object();
    auto result = found->second.members;
    int index = -1;
    for (int i = 0; i < int(graph.nodes.size()); ++i) if (graph.nodes[i].type == type) index = i;
    std::set<int> seen;
    std::vector<int> pending;
    if (index >= 0) pending.push_back(index);
    bool ancestor = false;
    for (size_t i = 0; i < pending.size() && !ancestor; ++i) {
        for (const auto& edge : graph.edges) if (edge.second == pending[i] && seen.insert(edge.first).second) {
            auto base = members.types.find(graph.nodes[edge.first].type);
            if (base != members.types.end()) {
                for (auto it = base->second.members.begin(); it != base->second.members.end(); ++it) result.erase(it.key());
                ancestor = true;
                break;
            }
            pending.push_back(edge.first);
        }
    }
    if (!ancestor) for (const auto& key : members.commonKeys) result.erase(key);
    return result;
}

}
