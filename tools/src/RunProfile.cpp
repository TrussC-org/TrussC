#include "RunProfile.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <filesystem>
#include <string_view>
#include <tuple>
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
    // Darwin can append a dollar-delimited linker suffix. Try the complete
    // symbol first: Clang also uses dollars inside valid lambda names.
    if (status != 0 || !text) {
        std::free(text);
        const auto dollar = symbol.rfind('$');
        if (dollar == std::string::npos) return name;
        const auto base = symbol.substr(0, dollar);
        text = abi::__cxa_demangle(base.c_str(), nullptr, nullptr, &status);
        if (status != 0 || !text) {
            std::free(text);
            // Clang's local lambda encoding embeds $_0 in a length-prefixed
            // identifier; older system demanglers may reject the whole name.
            // Recover the enclosing function and retain the lambda identity.
            const auto local = symbol.find("ENK", 3);
            if (!symbol.starts_with("_ZZ") || local == std::string::npos || dollar <= local + 3)
                return name;
            const auto length = symbol.substr(local + 3, dollar - local - 3);
            if (length.empty() || !std::all_of(length.begin(), length.end(), [](unsigned char c) { return std::isdigit(c); }))
                return name;
            const auto parent = "_Z" + symbol.substr(3, local - 3);
            text = abi::__cxa_demangle(parent.c_str(), nullptr, nullptr, &status);
            if (status != 0 || !text) { std::free(text); return name; }
            const auto lambdaEnd = symbol.find_first_not_of("0123456789_", dollar + 1);
            suffix = " [lambda " + symbol.substr(dollar, lambdaEnd - dollar) + "]" + suffix;
        } else suffix = " [" + symbol.substr(dollar) + "]" + suffix;
    }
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
            for (size_t i = 0; i < phases->size() && i < result.byPhase.size(); ++i) {
                if (!(*phases)[i].is_number()) continue;
                double count = (*phases)[i].get<double>();
                if (std::isfinite(count) && count >= 0) result.byPhase[i] = count;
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
// Compiler-split parts of a function carry a suffix after the signature: clang's
// " (.cold.1)", GCC's " [clone .cold]" / " [clone .isra.0]". They are the same function.
std::string withoutCloneSuffix(std::string name) {
    for (bool changed = true; changed;) {
        changed = false;
        while (!name.empty() && name.back() == ' ') name.pop_back();
        if (name.ends_with(")")) {
            const auto open = name.rfind(" (.");
            if (open != std::string::npos && name.find(')', open) == name.size() - 1) { name.resize(open); changed = true; continue; }
        }
        if (name.ends_with("]")) {
            const auto open = name.rfind(" [clone ");
            if (open != std::string::npos && name.find(']', open) == name.size() - 1) { name.resize(open); changed = true; }
        }
    }
    return name;
}
std::string shortFunctionName(const std::string& original) noexcept {
    try {
        const std::string input = withoutCloneSuffix(original);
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
        return original;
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
        "__futex_abstimed_wait_common", "__futex_abstimed_wait_common64", "pthread_cond_wait", "pthread_cond_timedwait",
        // glibc exports these waits under a GLOBAL "__" name beside the WEAK public alias.
        "__poll", "__ppoll", "__nanosleep", "pthread_cond_clockwait", "sem_wait", "sem_timedwait", "sem_clockwait"
    };
    return std::find(std::begin(waits), std::end(waits), leaf) != std::end(waits);
}
double waitingPhaseSamples(const ProfileRow& row) {
    return row.byPhase[phasePresent].value_or(0) + row.byPhase[phaseIdle].value_or(0);
}
double phaseIdleSamples(const ProfileView& profile) {
    double idle = 0;
    for (const auto& row : profile.classes) idle += row.byPhase[phaseIdle].value_or(0);
    return idle;
}
double idleSamples(const ProfileView& profile) {
    // Core attributes the wait between frames to the App's Idle phase; idle leaves beyond that
    // can only come from unattributed samples (a wait outside any scope).
    const double phase = phaseIdleSamples(profile);
    double leaves = 0;
    for (const auto& function : profile.functions)
        if (isIdleFunction(function.name)) leaves += function.self.value_or(0);
    return phase + std::clamp(leaves - phase, 0.0, profile.unattributed.value_or(0));
}
bool executableModule(const std::string& module, const std::string& executable) {
    const auto name = std::filesystem::path(module).filename().string();
    const auto exe = std::filesystem::path(executable).filename().string();
    if (exe.empty()) return false;
    if (name == exe) return true;
    // The Hub passes the bare target name; Windows module paths end in ".exe" (any case).
    const auto withExe = exe + ".exe";
    return name.size() == withExe.size() && std::equal(name.begin(), name.end(), withExe.begin(), [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    });
}
bool appModule(const std::string& module, const std::string& executable) {
    const auto name = std::filesystem::path(module).filename().string();
    if (executableModule(module, executable)) return true;
    // Hot reload keeps the app's code in the guest library, loaded from a numbered copy
    // ("libguest.dylib.3.tmp.so", "guest.dll.3.tmp.dll").
    for (const char* guest : {"libguest.dylib", "libguest.so", "guest.dll"})
        if (name == guest || name.starts_with(std::string(guest) + ".")) return true;
    return false;
}
std::optional<std::string> threadCallable(const std::string& name) {
    // The C++ runtime starts a std::thread in a template trampoline; an optimized build inlines the
    // user's callable into it, so the callable only survives as a template argument:
    //   libc++     std::__thread_proxy<std::tuple<std::unique_ptr<std::__thread_struct>, F, Args...>>
    //   libstdc++  std::thread::_State_impl<std::thread::_Invoker<std::tuple<F, Args...>>>::_M_run()
    //   MSVC       std::thread::_Invoke<std::tuple<F, Args...>, 0>
    if (name.find("__thread_proxy") == std::string::npos && name.find("thread::_State_impl") == std::string::npos &&
        name.find("thread::_Invoke") == std::string::npos) return std::nullopt;
    const auto tuple = name.find("tuple<");
    if (tuple == std::string::npos) return std::nullopt;
    int depth = 0, parens = 0;
    std::string argument;
    // Walk the tuple's top-level arguments: the first one outside std:: is the callable (libc++ puts its
    // own unique_ptr<__thread_struct> first). A TrussC callable or a bare function pointer names no app code.
    for (size_t i = tuple + 6; i < name.size(); ++i) {
        const char c = name[i];
        if ((c == ',' || c == '>') && depth == 0 && parens == 0) {
            const auto first = argument.find_first_not_of(' ');
            const auto trimmed = first == std::string::npos ? std::string{} : argument.substr(first);
            argument.clear();
            if (trimmed.starts_with("std::") && c == ',') continue;
            if (trimmed.empty() || trimmed.starts_with("std::") || trimmed.starts_with("trussc::") ||
                trimmed.starts_with("tc::") || trimmed.find("*)") != std::string::npos) return std::nullopt;
            return trimmed;
        }
        if (c == '(') ++parens;
        else if (c == ')') --parens;
        else if (c == '<') ++depth;
        else if (c == '>') --depth;
        argument += c;
    }
    return std::nullopt;
}
std::string threadCallableLabel(const std::string& callable) {
    // "tcApp::setup()::$_0" / "tcApp::setup()::'lambda'()" read as "tcApp::setup lambda".
    for (const char* marker : {"::$_", "::'lambda", "::<lambda_", "::{lambda"}) {
        const auto at = callable.find(marker);
        if (at == std::string::npos) continue;
        auto scope = shortFunctionName(callable.substr(0, at));
        if (scope.ends_with("()")) scope.resize(scope.size() - 2);
        return scope + " lambda";
    }
    auto name = shortFunctionName(callable);
    if (name.ends_with("()")) name.resize(name.size() - 2);
    return name;
}
ProfileSource profileSource(const ProfileRow& row, const std::string& executable) {
    if (!row.stub && !row.name.starts_with("[stub] ") && !row.module.empty() && !appModule(row.module, executable))
        return ProfileSource::system;
    // Classify the display name: template functions demangle with a leading return type
    // ("void trussc::Node::forEach<...>(...)"), which shortFunctionName removes.
    auto raw = withoutCloneSuffix(withoutStub(row.name));
    // MSVC names lambdas "`trussc::Window::prepareAppEvents'::`2'::<lambda_1>::operator()".
    if (raw.starts_with("`")) raw.erase(0, raw.find_first_not_of('`'));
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
                    ? appModule(functions[index].module, executable)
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
namespace {
void sortCallRows(std::vector<ProfileRow>& rows) {
    std::stable_sort(rows.begin(), rows.end(), [](const ProfileRow& a, const ProfileRow& b) {
        if (a.total.value_or(0) != b.total.value_or(0)) return a.total.value_or(0) > b.total.value_or(0);
        return a.name < b.name;
    });
}
// Callees of a wait are waiting too (glibc's syscall stubs under __poll are unnamed).
void markIdle(ProfileRow& node) {
    node.idle = node.total.value_or(0);
    for (auto& child : node.children) markIdle(child);
}
// Merge before descending so children from different occurrences merge together too.
std::vector<ProfileRow> mergeCallRows(std::vector<ProfileRow> rows, bool byAddress) {
    std::vector<ProfileRow> result;
    std::map<std::tuple<bool, std::string, std::string>, size_t> indices;
    for (auto& node : rows) {
        if (!byAddress) {
            if (auto callable = threadCallable(node.name)) node.name = *callable;
        }
        if (!byAddress && node.name.starts_with("[stub] ")) {
            node.name = withoutStub(node.name);
            node.stub = true;
        }
        // A hot reload can map a changed guest function at a reused address: the module (.N.tmp
        // copy) or name tells them apart, so an address alone never merges two functions.
        const auto key = byAddress && !node.address.empty()
            ? std::make_tuple(true, node.address + '\n' + node.module, node.name)
            : std::make_tuple(false, node.name, node.module);
        const auto [it, inserted] = indices.emplace(key, result.size());
        if (inserted) result.push_back(std::move(node));
        else {
            auto& target = result[it->second];
            target.total = target.total.value_or(0) + node.total.value_or(0);
            target.self = target.self.value_or(0) + node.self.value_or(0);
            target.idle += node.idle;
            // A real implementation takes precedence over an imported stub.
            target.stub = target.stub && node.stub;
            for (auto& child : node.children) target.children.push_back(std::move(child));
        }
    }
    for (auto& node : result) {
        node.children = mergeCallRows(std::move(node.children), byAddress);
        if (!byAddress) {
            node.idle = 0;
            if (isIdleFunction(node.name)) markIdle(node);
            else for (const auto& child : node.children) node.idle += child.idle;
        }
    }
    sortCallRows(result);
    return result;
}
bool ownFrame(const ProfileRow& node, const std::string& executable) {
    const auto name = shortFunctionName(node.name);
    const auto entry = name.substr(0, name.find('('));
    // Program entries (and the CRT frames above them) are not interesting and would swallow everything.
    for (const char* skip : {"main", "_start", "WinMain", "wWinMain", "wmain", "__scrt_common_main_seh",
                             "__scrt_common_main", "invoke_main", "mainCRTStartup", "WinMainCRTStartup", "wWinMainCRTStartup", "wmainCRTStartup"})
        if (entry == skip) return false;
    return node.name != "(other)" && profileSource(node, executable) == ProfileSource::app;
}
double subtreeIdle(const ProfileRow& node) {
    if (isIdleFunction(node.name)) return node.total.value_or(0);
    double idle = 0;
    for (const auto& child : node.children) idle += subtreeIdle(child);
    return idle;
}
void projectOwn(const ProfileRow& node, const std::string& executable,
                std::vector<ProfileRow>& roots, ProfileRow* parent) {
    if (ownFrame(node, executable)) {
        auto kept = node;
        kept.children.clear();
        kept.idle = subtreeIdle(node);
        kept.self = isIdleFunction(node.name) ? 0 : node.self.value_or(0);
        for (const auto& child : node.children) projectOwn(child, executable, kept.children, &kept);
        roots.push_back(std::move(kept));
    } else {
        // subtreeIdle already counted a whole wait subtree in the own ancestor.
        if (isIdleFunction(node.name)) return;
        if (parent) parent->self = parent->self.value_or(0) + node.self.value_or(0);
        for (const auto& child : node.children) projectOwn(child, executable, roots, parent);
    }
}
// Return the only significant child without discarding anything on a failed collapse.
std::optional<size_t> singleCallChild(const std::vector<ProfileRow>& rows, double total) {
    std::optional<size_t> index;
    for (size_t i = 0; i < rows.size(); ++i) {
        if (rows[i].name == "(other)" && rows[i].total.value_or(0) <= total * .01) continue;
        if (index) return {};
        index = i;
    }
    if (index && rows[*index].name == "(other)") return {};
    return index;
}
ProfileRow hideCallParent(ProfileRow node, size_t index) {
    auto child = std::move(node.children[index]);
    auto names = std::move(node.collapsed);
    names.push_back(std::move(node.name));
    names.insert(names.end(), child.collapsed.begin(), child.collapsed.end());
    child.collapsed = std::move(names);
    return child;
}
ProfileRow collapseInside(ProfileRow node, const std::string& executable) {
    while (profileSource(node, executable) != ProfileSource::app && node.self.value_or(0) == 0) {
        const auto child = singleCallChild(node.children, node.total.value_or(0));
        if (!child || profileSource(node.children[*child], executable) == ProfileSource::app) break;
        node = hideCallParent(std::move(node), *child);
    }
    for (auto& child : node.children) child = collapseInside(std::move(child), executable);
    return node;
}
}
std::vector<ProfileRow> prepareCallTree(std::vector<ProfileRow> tree) {
    return mergeCallRows(std::move(tree), false);
}
std::vector<ProfileRow> ownCodeTree(const std::vector<ProfileRow>& tree, const std::string& executable) {
    std::vector<ProfileRow> result;
    for (const auto& node : tree) projectOwn(node, executable, result, nullptr);
    return mergeCallRows(std::move(result), true);
}
std::vector<ProfileRow> collapseCallChains(std::vector<ProfileRow> roots, const std::string& executable) {
    while (!roots.empty()) {
        const auto significant = std::find_if(roots.begin(), roots.end(), [](const ProfileRow& node) {
            return node.name != "(other)";
        });
        if (significant == roots.end()) break;
        const auto root = singleCallChild(roots, significant->total.value_or(0));
        if (!root || roots[*root].self.value_or(0) != 0) break;
        const auto child = singleCallChild(roots[*root].children, roots[*root].total.value_or(0));
        if (!child) break;
        auto next = hideCallParent(std::move(roots[*root]), *child);
        roots.clear();
        roots.push_back(std::move(next));
    }
    for (auto& root : roots) root = collapseInside(std::move(root), executable);
    return roots;
}
std::string profileThreadLabel(const ProfileThread& thread) {
    if (thread.main) return "Main";
    if (!thread.name.empty()) return thread.name;
    if (thread.entry.empty()) return "(unnamed) #" + thread.id;
    if (auto callable = threadCallable(thread.entry)) return "(unnamed) " + threadCallableLabel(*callable);
    auto name = shortFunctionName(thread.entry);
    // The OS's own worker threads (GCD / workqueue, thread pools started by system libraries)
    // start in reserved C names ("_dispatch_…", "__workq_kernreturn", "start_wqthread"): one row.
    const auto bare = name.substr(0, name.find('('));
    if (bare.find("::") == std::string::npos &&
        (bare.starts_with("_") || bare == "start_wqthread" || bare == "thread_start" || bare == "start_thread" ||
         bare == "RtlUserThreadStart" || bare == "BaseThreadInitThunk" || isIdleFunction(thread.entry)))
        return "(system threads)";
    // shortFunctionName reduces the argument list to (); keep operator() in the name.
    const auto arguments = name.rfind("()");
    if (arguments != std::string::npos) name.erase(arguments, 2);
    return "(unnamed) " + name;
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
    if (json.is_object() && json.contains("threads") && json["threads"].is_array()) {
        for (const auto& value : json["threads"]) {
            if (!value.is_object()) continue;
            const auto threadId = string(value, "id");
            const auto samples = number(value, "samples");
            const auto main = boolean(value, "main");
            if (threadId.empty() || threadId.find_first_not_of("0123456789") != std::string::npos ||
                !value.contains("name") || !value["name"].is_string() ||
                !value.contains("entry") || !value["entry"].is_string() || !samples || !main) continue;
            ProfileThread thread{threadId, string(value, "name"), demangled(string(value, "entry")), *samples, *main, std::nullopt, std::nullopt};
            thread.cpuSeconds = number(value, "cpuSeconds");
            if (thread.cpuSeconds && *thread.cpuSeconds < 0) thread.cpuSeconds.reset();
            thread.alive = boolean(value, "alive");
            result.threads.push_back(std::move(thread));
        }
    }
    result.functions = list(json, "functions");
    result.nodes = list(json, "nodes");
    result.classes = list(json, "classes");
    if (json.is_object() && json.contains("callTree") && json["callTree"].is_array()) {
        result.hasCallTree = true;
        const auto parse = [&](const auto& recurse, const Json& value) -> ProfileRow {
            auto node = row(value);
            node.total = number(value, "samples");
            node.self = number(value, "self");
            node.id = node.address;
            if (value.contains("children") && value["children"].is_array())
                for (const auto& child : value["children"])
                    if (child.is_object()) node.children.push_back(recurse(recurse, child));
            return node;
        };
        for (const auto& value : json["callTree"])
            if (value.is_object()) result.callTree.push_back(parse(parse, value));
    }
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
