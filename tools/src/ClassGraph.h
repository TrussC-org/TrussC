#pragma once
#include <nlohmann/json.hpp>
#include <string>
#include <map>
#include <set>
#include <cstdint>
#include <utility>
#include <vector>

namespace projectOps {
struct ClassNode {
    std::string type, displayName;
    int instances = -1; // Unknown when absent or ill-typed.
    bool framework = false;
};
struct ClassGraph {
    std::vector<ClassNode> nodes;
    std::vector<std::pair<int, int>> edges; // Base -> derived.
    bool inheritanceAvailable = false;
};
struct ClassGraphOptions { bool showFramework = false; };
struct ClassMemberInstance { uint64_t id = 0; nlohmann::json members = nlohmann::json::object(); };
struct ClassMembers { std::map<std::string, ClassMemberInstance> types; std::set<std::string> commonKeys; };
ClassMembers parseClassMembers(const nlohmann::json& reply);
nlohmann::json ownClassMembers(const ClassMembers& members, const ClassGraph& graph, const std::string& type);
bool classMethodName(const std::string& type, const std::string& function, std::string& method);
// The sole adapter for the provisional tc_get_node_tree classes schema.
ClassGraph parseClassGraph(const nlohmann::json& reply, ClassGraphOptions options = {});
}
