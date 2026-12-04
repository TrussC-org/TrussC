#include "RunProfile.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <filesystem>
#include <string_view>
#ifndef _WIN32
#include <cstdlib>
#include <cxxabi.h>
#endif

namespace projectOps {
using Json = nlohmann::json;
namespace {
// The sampler demangles names, but compiler clones ("_ZN...E.cold.1", ".llvm.123") fail
// there and arrive mangled. Retry without the clone suffix so they read and classify normally.
std::string demangled(const std::string& name) {
#ifdef _WIN32
    return name;
#else
    const bool mangled = name.starts_with("_Z") || name.starts_with("__Z");
    if (!mangled) return name;
    std::string symbol = name.starts_with("__Z") ? name.substr(1) : name;
    std::string suffix;
    const auto dot = symbol.find('.');
    if (dot != std::string::npos) {
        suffix = " [" + symbol.substr(dot + 1) + "]";
        symbol.resize(dot);
    }
    int status = 0;
    char* text = abi::__cxa_demangle(symbol.c_str(), nullptr, nullptr, &status);
    if (status != 0 || !text) return name;
    std::string result = text;
    std::free(text);
    return result + suffix;
#endif
}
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
    result.name = demangled(string(value, "name"));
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
std::string shortFunctionName(const std::string& input) noexcept {
    try {
        if (input.empty() || input.starts_with("[stub]") || input.starts_with("-[") || input.starts_with("+[") || input.find("+0x") != std::string::npos) return input;
        // A lambda marker counts only outside template and argument lists: in
        // "forEachMod<X::f()::'lambda'(Mod*)>(X::f()::'lambda'(Mod*)&&)" the lambda is a
        // template argument and a parameter type, not the function.
        size_t marker = std::string::npos;
        for (size_t i = 0, depth = 0, parens = 0; i < input.size(); ++i) {
            if (input.compare(i, 8, "operator") == 0) {
                i += 8;
                while (i < input.size() && (input[i] == '<' || input[i] == '>' || input[i] == '=')) ++i;
                --i;
                continue;
            }
            if (input[i] == '<') ++depth;
            else if (input[i] == '>' && depth > 0) --depth;
            else if (input[i] == '(') ++parens;
            else if (input[i] == ')' && parens > 0) --parens;
            else if (depth == 0 && parens == 0 && (input.compare(i, 4, "::$_") == 0 || input.compare(i, 10, "::'lambda'") == 0 ||
                                    input.compare(i, 9, "::{lambda") == 0)) {
                marker = i;
                break;
            }
        }
        if (marker != std::string::npos) {
            const std::string parent = input.substr(0, marker);
            const std::string shortened = shortFunctionName(parent);
            if (shortened == parent && parent.find('(') == std::string::npos) return input;
            return shortened + " › lambda";
        }
        std::string result;
        size_t i = 0;
        bool arguments = false;
        while (i < input.size()) {
            if (input.compare(i, 23, "(anonymous namespace)::") == 0) {
                i += 23;
                continue;
            }
            if (input.compare(i, 8, "trussc::") == 0) {
                result += "tc::";
                i += 8;
                continue;
            }
            if (input.compare(i, 7, "std::__") == 0) {
                size_t end = i + 7;
                while (end < input.size() && input[end] >= '0' && input[end] <= '9') ++end;
                if (end > i + 7 && input.compare(end, 2, "::") == 0) {
                    result += "std::";
                    i = end + 2;
                    continue;
                }
            }
            if (input.compare(i, 8, "operator") == 0) {
                result += "operator";
                i += 8;
                if (input.compare(i, 2, "()") == 0 || input.compare(i, 2, "[]") == 0 || input.compare(i, 2, "->") == 0) {
                    result += input.substr(i, 2);
                    i += 2;
                } else {
                    while (i < input.size() && (input[i] == '<' || input[i] == '>' || input[i] == '=')) result += input[i++];
                }
                continue;
            }
            if (input[i] == '<') {
                int depth = 1;
                ++i;
                while (i < input.size() && depth) {
                    if (input[i] == '<') ++depth;
                    if (input[i] == '>') --depth;
                    ++i;
                }
                if (depth) return input;
                result += "<…>";
                continue;
            }
            if (input[i] == '(') {
                int depth = 1;
                ++i;
                while (i < input.size() && depth) {
                    if (input[i] == '(') ++depth;
                    if (input[i] == ')') --depth;
                    ++i;
                }
                if (depth) return input;
                result += "()";
                arguments = true;
                break;
            }
            if (input[i] == '>' || input[i] == ')') return input;
            result += input[i++];
        }
        if (!arguments) return input;
        while (i < input.size() && input[i] == ' ') ++i;
        while (i < input.size()) {
            if (input.compare(i, 5, "const") == 0) i += 5;
            else if (input.compare(i, 8, "noexcept") == 0) i += 8;
            else if (input[i] == '&' || input[i] == ' ') ++i;
            else return input;
        }
        // Function templates demangle with their return type first ("void tc::Node::forEach<…>()").
        // Template arguments are already collapsed, so a remaining space before the name
        // separates the return type, except in "operator new", "operator bool" and the like.
        const auto paren = result.rfind("()");
        const auto space = paren == std::string::npos ? std::string::npos : result.rfind(' ', paren);
        if (space != std::string::npos && result.compare(0, space, "operator") != 0 &&
            (space < 8 || result.compare(space - 8, 8, "operator") != 0))
            result.erase(0, space + 1);
        return result;
    } catch (...) {
        return input;
    }
}
namespace {
std::string withoutStub(const std::string& name) {
    return name.starts_with("[stub] ") ? name.substr(7) : name;
}
}
bool isIdleFunction(const std::string& name) {
    auto leaf = withoutStub(name);
    leaf = leaf.substr(0, leaf.find('('));
    while (!leaf.empty() && leaf.back() == ' ') leaf.pop_back();
    static constexpr std::string_view waits[] = {
        "mach_msg2_trap", "mach_msg_trap", "semaphore_wait_trap", "semaphore_timedwait_trap",
        "__psynch_cvwait", "__psynch_mutexwait", "__semwait_signal", "__ulock_wait", "__ulock_wait2",
        "__select", "kevent", "kevent64", "kevent_id", "__workq_kernreturn", "poll", "__pselect",
        "NtWaitForSingleObject", "NtWaitForMultipleObjects", "ZwWaitForSingleObject", "ZwWaitForMultipleObjects",
        "NtDelayExecution", "NtUserMsgWaitForMultipleObjectsEx", "NtUserGetMessage", "NtUserWaitMessage",
        "epoll_wait", "epoll_pwait", "ppoll", "select", "pselect", "nanosleep", "clock_nanosleep", "futex",
        "__futex_abstimed_wait_common", "__futex_abstimed_wait_common64", "pthread_cond_wait", "pthread_cond_timedwait"
    };
    return std::find(std::begin(waits), std::end(waits), leaf) != std::end(waits);
}
double idleSamples(const ProfileView& profile) {
    double idle = 0;
    for (const auto& function : profile.functions)
        if (isIdleFunction(function.name)) idle += function.self.value_or(0);
    return (std::min)(idle, profile.unattributed.value_or(0));
}
ProfileSource profileSource(const ProfileRow& row, const std::string& executable) {
    if (!row.stub && !row.name.starts_with("[stub] ") && !row.module.empty() && std::filesystem::path(row.module).filename() != std::filesystem::path(executable).filename())
        return ProfileSource::system;
    // Classify the display name: template functions demangle with a leading return type
    // ("void trussc::Node::forEach<...>(...)"), which shortFunctionName removes.
    const auto raw = withoutStub(row.name);
    const auto name = raw.starts_with("-[") || raw.starts_with("+[") ? raw : shortFunctionName(raw);
    for (const auto* prefix : {"trussc::", "tc::", "sg_", "_sg_", "sapp_", "_sapp_", "sgl_", "_sgl_",
                              "saudio_", "_saudio_", "sfetch_", "stbi_", "stbtt_", "-[_sapp_", "+[_sapp_"})
        if (name.starts_with(prefix)) return ProfileSource::trussc;
    if (name.starts_with("tcx::") || name.starts_with("ImGui") ||
        (name.size() > 2 && name.starts_with("Im") && name[2] >= 'A' && name[2] <= 'Z')) return ProfileSource::addon;
    for (const auto* prefix : {"std::", "__cxx", "nlohmann::", "fmt::", "boost::", "__gnu_cxx::",
                              "operator new", "operator delete", "_malloc", "malloc", "free", "memcpy", "memmove", "memset"})
        if (name.starts_with(prefix)) return ProfileSource::library;
    return row.stub || row.name.starts_with("[stub] ") ? ProfileSource::system : ProfileSource::app;
}
std::string classQualifier(const std::string& name) {
    // Share the template, return type, operator and lambda parsing used by display names.
    const auto shortened = shortFunctionName(withoutStub(name));
    const auto arguments = shortened.find('(');
    const auto scope = shortened.rfind("::", arguments);
    return scope == std::string::npos ? std::string{} : shortened.substr(0, scope);
}
std::vector<ProfileRow> foldStubs(std::vector<ProfileRow> functions) {
    return foldStubs(std::move(functions), "");
}
std::vector<ProfileRow> foldStubs(std::vector<ProfileRow> functions, const std::string& executable) {
    std::vector<bool> merged(functions.size(), false);
    for (size_t i = 0; i < functions.size(); ++i) {
        auto& stub = functions[i];
        if (!stub.name.starts_with("[stub] ")) continue;
        const auto name = withoutStub(stub.name);
        size_t target = functions.size();
        for (size_t j = 0; j < functions.size(); ++j) {
            if (i == j || merged[j] || functions[j].name != name) continue;
            // Prefer the same image, then an imported implementation, then the executable.
            const auto rank = [&](size_t index) {
                if (functions[index].module == stub.module) return 0;
                const std::filesystem::path candidate(functions[index].module);
                const bool app = !executable.empty()
                    ? candidate.filename() == std::filesystem::path(executable).filename()
                    : (candidate.extension().empty() || candidate.extension() == ".exe") && functions[index].module.find(".framework/") == std::string::npos;
                return app ? 2 : 1;
            };
            if (target == functions.size() || rank(j) < rank(target)) target = j;
            if (functions[j].module == stub.module) break;
        }
        if (target != functions.size()) {
            auto& row = functions[target];
            if (stub.self) row.self = row.self.value_or(0) + *stub.self;
            if (stub.total) row.total = (std::max)(row.total.value_or(0), *stub.total);
            merged[i] = true;
        } else {
            stub.name = name;
            stub.stub = true;
        }
    }
    std::vector<ProfileRow> result;
    for (size_t i = 0; i < functions.size(); ++i) if (!merged[i]) result.push_back(std::move(functions[i]));
    return result;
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
