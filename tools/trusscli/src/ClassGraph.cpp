#include "ClassGraph.h"
#include <limits>
#include <algorithm>
#include <tuple>
#include <functional>
#include <map>
#include <set>

namespace projectOps {
namespace {
bool frameworkClass(const std::string& name) {
    return name.starts_with("trussc::") || name.starts_with("tc::") || name.starts_with("tcx::") || name.starts_with("std::");
}
std::string displayClass(const std::string& name) {
    if (name.starts_with("trussc::")) return name.substr(8);
    if (name.starts_with("tc::")) return name.substr(4);
    return name;
}
}

void prepareStructureTree(StructureTree& tree) {
    std::vector<StructureNode*> pending;
    for (auto& node : tree) pending.push_back(&node);
    for (size_t i = 0; i < pending.size(); ++i)
        for (auto& child : pending[i]->children) pending.push_back(&child);
    using Key = std::tuple<std::string, std::string, std::vector<size_t>>;
    std::map<Key, size_t> identities;
    for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
        auto& node = **it;
        std::vector<size_t> children;
        for (const auto& child : node.children) children.push_back(child.identity);
        auto [found, inserted] = identities.emplace(Key{node.type, node.name, std::move(children)}, identities.size() + 1);
        (void)inserted;
        node.identity = found->second;
    }
}
std::shared_ptr<const StructureTree> parseStructureTree(const nlohmann::json& reply) {
    auto tree = std::make_shared<StructureTree>();
    const auto root = reply.find("tree");
    if (root == reply.end() || !root->is_object()) return tree;
    tree->resize(1);
    std::vector<std::pair<const nlohmann::json*, StructureNode*>> pending{{&*root, &tree->front()}};
    while (!pending.empty()) {
        const auto [value, node] = pending.back();
        pending.pop_back();
        for (const auto* key : {"type", "name", "id"}) {
            const auto field = value->find(key);
            if (field == value->end()) continue;
            auto& text = std::string(key) == "type" ? node->type : std::string(key) == "name" ? node->name : node->id;
            if (field->is_string()) text = field->get<std::string>();
            else if (std::string(key) == "id" && field->is_number_integer()) text = field->dump();
        }
        const auto children = value->find("children");
        if (children == value->end() || !children->is_array()) continue;
        node->children.resize(std::count_if(children->begin(), children->end(), [](const auto& child) { return child.is_object(); }));
        size_t index = 0;
        for (const auto& child : *children) if (child.is_object()) pending.emplace_back(&child, &node->children[index++]);
    }
    prepareStructureTree(*tree);
    return tree;
}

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
        entry.node.framework = frameworkClass(name);
        entry.node.displayName = displayClass(name);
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
    // Tree nesting is the runtime source of truth, including nodes created by helpers.
    std::map<std::pair<int, int>, std::map<std::string, int>> paths;
    std::function<void(const nlohmann::json&, int, std::string)> visit =
        [&](const auto& row, int ancestor, std::string path) {
            if (!row.is_object()) return;
            const auto type = row.find("type");
            if (type != row.end() && type->is_string()) {
                const auto name = type->template get<std::string>();
                if (!path.empty()) path += " → ";
                path += displayClass(name);
                const auto found = indices.find(name);
                if (!frameworkClass(name) && found != indices.end()) {
                    if (ancestor >= 0) ++paths[{ancestor, found->second}][path];
                    ancestor = found->second;
                    path = displayClass(name);
                }
            }
            const auto children = row.find("children");
            if (children != row.end() && children->is_array())
                for (const auto& child : *children) visit(child, ancestor, path);
        };
    const auto tree = reply.find("tree");
    if (tree != reply.end()) visit(*tree, -1, {});
    for (const auto& [edge, actualPaths] : paths) {
        ContainsEdge contains;
        contains.from = edge.first;
        contains.to = edge.second;
        for (const auto& [path, count] : actualPaths) {
            contains.count += count;
            if (!contains.tooltip.empty()) contains.tooltip += "\n";
            contains.tooltip += path + " ×" + std::to_string(count);
        }
        result.contains.push_back(std::move(contains));
    }
    std::vector<int> incoming(result.nodes.size()), next(result.nodes.size());
    for (const auto& edge : result.contains) {
        ++incoming[edge.to];
        result.containmentNodes.insert(edge.from);
        result.containmentNodes.insert(edge.to);
    }
    for (auto& edge : result.contains) {
        edge.port = next[edge.to]++;
        edge.ports = incoming[edge.to];
        edge.label = "×" + std::to_string(edge.count);
    }
    std::vector<std::vector<int>> children(result.nodes.size());
    std::vector<int> parents(result.nodes.size());
    for (const auto& [from, to] : result.edges) { children[from].push_back(to); ++parents[to]; }
    for (size_t i = 0; i < children.size(); ++i) {
        std::vector<int> leaves;
        for (int child : children[i]) if (children[child].empty() && parents[child] == 1) leaves.push_back(child);
        std::sort(leaves.begin(), leaves.end(), [&](int a, int b) {
            return result.nodes[a].instances != result.nodes[b].instances ? result.nodes[a].instances > result.nodes[b].instances : result.nodes[a].type < result.nodes[b].type;
        });
        if (leaves.size() > 8) for (size_t j = 8; j < leaves.size(); ++j)
            if (!result.containmentNodes.count(leaves[j])) result.foldGroups["class:" + result.nodes[i].type].push_back(leaves[j]);
    }
    result.foldKeys.resize(result.nodes.size());
    for (const auto& [key, members] : result.foldGroups) {
        result.foldLabels[key] = "+" + std::to_string(members.size());
        for (int member : members) result.foldKeys[member] = key;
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
