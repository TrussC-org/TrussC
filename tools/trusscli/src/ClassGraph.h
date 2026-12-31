#pragma once
#include <nlohmann/json.hpp>
#include <string>
#include <memory>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace projectOps {
struct StructureNode {
    std::string type, name, id;
    std::vector<StructureNode> children;
    size_t identity = 0; // Interned structural identity, prepared once per tree.
};
using StructureTree = std::vector<StructureNode>;
void prepareStructureTree(StructureTree& tree);
std::shared_ptr<const StructureTree> parseStructureTree(const nlohmann::json& reply);
struct ClassNode {
    std::string type, displayName;
    int instances = -1; // Unknown when absent or ill-typed.
    bool framework = false;
};
struct ContainsEdge {
    int from = -1, to = -1;
    int count = 0;
    int port = 0, ports = 0;
    std::string label;
    std::string tooltip; // Actual tree paths, one per line, with their live counts.
};
struct ClassGraph {
    std::vector<ClassNode> nodes;
    std::vector<std::pair<int, int>> edges; // Base -> derived.
    std::vector<ContainsEdge> contains; // Nearest app ancestor -> app descendant.
    std::set<int> containmentNodes;
    std::map<std::string, std::vector<int>> foldGroups;
    std::vector<std::string> foldKeys;
    std::map<std::string, std::string> foldLabels;
    bool inheritanceAvailable = false;
};
struct ClassGraphOptions { bool showFramework = false; };
bool classMethodName(const std::string& type, const std::string& function, std::string& method);
// Adapter for the provisional tc_get_node_tree classes catalog and live nesting.
ClassGraph parseClassGraph(const nlohmann::json& reply, ClassGraphOptions options = {});
}
