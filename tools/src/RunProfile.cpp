#include "RunProfile.h"
#include <algorithm>
#include <cmath>
#include <map>

namespace projectOps {
using Json = nlohmann::json;
namespace {
std::optional<double> number(const Json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto it = object.find(key);
    if (it == object.end() || !it->is_number()) return {};
    const double value = it->get<double>();
    if (!std::isfinite(value) || value < 0) return {};
    return value;
}
std::optional<bool> boolean(const Json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto it = object.find(key);
    if (it == object.end() || !it->is_boolean()) return {};
    return it->get<bool>();
}
std::string string(const Json& object, const char* key) {
    if (!object.is_object()) return {};
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string()) return {};
    return it->get<std::string>();
}
std::string id(const Json& object) {
    if (!object.is_object()) return {};
    const auto it = object.find("id");
    if (it == object.end()) return {};
    if (it->is_string()) return it->get<std::string>();
    if (it->is_number_integer() || it->is_number_unsigned()) return it->dump();
    return {};
}
ProfileRow row(const Json& value) {
    ProfileRow result;
    result.id = id(value);
    result.type = string(value, "type");
    result.name = string(value, "name");
    result.module = string(value, "module");
    result.address = string(value, "address");
    result.self = number(value, "samples");
    if (!result.self) result.self = number(value, "self");
    result.total = number(value, "total");
    result.instances = number(value, "instances");
    result.alive = boolean(value, "alive");
    if (value.is_object()) {
        const auto phases = value.find("byPhase");
        if (phases != value.end() && phases->is_array()) {
            for (size_t i = 0; i < result.byPhase.size() && i < phases->size(); ++i) {
                if ((*phases)[i].is_number()) {
                    double count = (*phases)[i].get<double>();
                    if (std::isfinite(count) && count >= 0) result.byPhase[i] = count;
                }
            }
        }
    }
    return result;
}
std::vector<ProfileRow> list(const Json& value, const char* key) {
    std::vector<ProfileRow> result;
    if (!value.is_object()) return result;
    const auto it = value.find(key);
    if (it == value.end() || !it->is_array()) return result;
    for (const auto& item : *it) if (item.is_object()) result.push_back(row(item));
    return result;
}
ProfileRow treeRow(const Json& value) {
    auto result = row(value);
    if (!value.is_object()) return result;
    const auto children = value.find("children");
    if (children != value.end() && children->is_array()) {
        for (const auto& child : *children) if (child.is_object()) result.children.push_back(treeRow(child));
    }
    return result;
}
ProfileRow join(const ProfileRow& tree, const std::map<std::string, ProfileRow>& nodes) {
    ProfileRow result = tree;
    auto found = nodes.find(tree.id);
    if (found != nodes.end()) {
        result.self = found->second.self;
        result.total = found->second.total;
        result.byPhase = found->second.byPhase;
        result.alive = found->second.alive;
    } else {
        result.self = 0;
    }
    double sum = result.self.value_or(0);
    bool known = result.self.has_value();
    result.children.clear();
    for (const auto& child : tree.children) {
        auto joined = join(child, nodes);
        if (joined.total) sum += *joined.total;
        else known = false;
        result.children.push_back(std::move(joined));
    }
    if (!result.total && known) result.total = sum;
    return result;
}
}
ProfileView parseProfile(const Json& json, int topN) {
    ProfileView result;
    result.status = string(json, "status");
    result.supported = boolean(json, "supported");
    result.running = boolean(json, "running");
    result.truncated = boolean(json, "truncated");
    result.schemaVersion = number(json, "schemaVersion");
    result.seconds = number(json, "seconds");
    result.sampleHz = number(json, "sampleHz");
    result.samples = number(json, "samples");
    result.dropped = number(json, "dropped");
    result.functions = list(json, "functions");
    result.nodes = list(json, "nodes");
    result.classes = list(json, "classes");
    result.unattributed = number(json, "unattributed");
    const bool complete = json.is_object() && json.contains("classes") && json["classes"].is_array() &&
        (topN == 0 || (topN > 0 && json["classes"].size() < static_cast<size_t>(topN)));
    if (!result.unattributed && result.samples && complete && result.classes.size() == json["classes"].size()) {
        double sum = 0;
        bool known = true;
        for (const auto& item : result.classes) {
            if (item.self) sum += *item.self;
            else known = false;
        }
        if (known) result.unattributed = (std::max)(0.0, *result.samples - sum);
    }
    return result;
}
std::vector<ProfileRow> parseNodeTree(const Json& json) {
    if (!json.is_object()) return {};
    const auto root = json.find("tree");
    if (root == json.end() || !root->is_object()) return {};
    return {treeRow(*root)};
}
std::vector<ProfileRow> joinProfileTree(const std::vector<ProfileRow>& tree, const ProfileView& profile) {
    std::map<std::string, ProfileRow> nodes;
    for (const auto& node : profile.nodes) if (!node.id.empty()) nodes[node.id] = node;
    std::vector<ProfileRow> result;
    for (const auto& root : tree) result.push_back(join(root, nodes));
    return result;
}
std::optional<double> profileMilliseconds(double samples, std::optional<double> hz, std::optional<double> seconds, std::optional<double> fps) {
    if (!hz || !seconds || !fps || *hz <= 0 || *seconds <= 0 || *fps <= 0 || !std::isfinite(samples)) return {};
    return samples / *hz / (*seconds * *fps) * 1000;
}
std::optional<double> profilePercent(double samples, std::optional<double> total) {
    if (!total || *total <= 0 || !std::isfinite(samples)) return {};
    return samples / *total * 100;
}
}
