#pragma once
// Shared profiler classification and symbol normalization; also used by trusscli.
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#ifndef _WIN32
#include <cstdlib>
#include <cxxabi.h>
#endif

namespace trussc::internal {
inline std::string profileDemangledName(const std::string& name) {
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
// Compiler-split parts of a function carry a suffix after the signature: clang's
// " (.cold.1)", GCC's " [clone .cold]" / " [clone .isra.0]". They are the same function.
inline std::string withoutCloneSuffix(std::string name) {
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
inline std::string shortFunctionName(const std::string& original) noexcept {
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
inline std::string withoutStub(const std::string& name) {
    return name.starts_with("[stub] ") ? name.substr(7) : name;
}
inline std::optional<std::string> profileThreadCallable(const std::string& name) {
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
inline std::string profileClassQualifier(const std::string& name) {
    const auto shortened = shortFunctionName(withoutStub(name));
    const auto arguments = shortened.find('(');
    const auto scope = shortened.rfind("::", arguments);
    return scope == std::string::npos ? std::string{} : shortened.substr(0, scope);
}
inline bool isProfileWaitFunction(std::string_view name) {
    auto leaf = withoutStub(std::string(name));
    leaf = leaf.substr(0, leaf.find('('));
    while (!leaf.empty() && leaf.back() == ' ') leaf.pop_back();
    // ntdll exports every Nt* system call under a Zw* alias too; symbols may resolve to either.
    if (leaf.starts_with("Zw")) leaf.replace(0, 2, "Nt");
    static constexpr std::string_view waits[] = {
        "mach_msg2_trap", "mach_msg_trap", "semaphore_wait_trap", "semaphore_timedwait_trap",
        "__psynch_cvwait", "__psynch_mutexwait", "__semwait_signal", "__ulock_wait", "__ulock_wait2",
        "__select", "kevent", "kevent64", "kevent_id", "__workq_kernreturn", "poll", "__pselect",
        "NtWaitForSingleObject", "NtWaitForMultipleObjects", "NtDelayExecution",
        "NtUserMsgWaitForMultipleObjectsEx", "NtUserGetMessage", "NtUserWaitMessage",
        // SRW locks / condition variables / WaitOnAddress, the thread pool's idle wait, IOCP, keyed events.
        "NtWaitForAlertByThreadId", "NtWaitForWorkViaWorkerFactory", "NtRemoveIoCompletion", "NtRemoveIoCompletionEx",
        "NtWaitForKeyedEvent", "NtSignalAndWaitForSingleObject",
        "epoll_wait", "epoll_pwait", "ppoll", "select", "pselect", "nanosleep", "clock_nanosleep", "futex",
        "__futex_abstimed_wait_common", "__futex_abstimed_wait_common64", "pthread_cond_wait", "pthread_cond_timedwait",
        // glibc exports these waits under a GLOBAL "__" name beside the WEAK public alias.
        "__poll", "__ppoll", "__nanosleep", "pthread_cond_clockwait", "sem_wait", "sem_timedwait", "sem_clockwait"
    };
    return std::find(std::begin(waits), std::end(waits), leaf) != std::end(waits);
}
inline bool isProfileExecutableModule(const std::string& module, const std::string& executable) {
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
inline bool isProfileAppModule(const std::string& module, const std::string& executable) {
    const auto name = std::filesystem::path(module).filename().string();
    if (isProfileExecutableModule(module, executable)) return true;
    // Hot reload keeps the app's code in the guest library, loaded from a numbered copy
    // ("libguest.dylib.3.tmp.so", "guest.dll.3.tmp.dll").
    for (const char* guest : {"libguest.dylib", "libguest.so", "guest.dll"})
        if (name == guest || name.starts_with(std::string(guest) + ".")) return true;
    return false;
}
enum class ProfileCodeSource { app, trussc, addon, library, system };
inline ProfileCodeSource profileCodeSource(const std::string& nameInput, const std::string& module, bool stub, const std::string& executable) {
    if (!stub && !nameInput.starts_with("[stub] ") && !module.empty() && !isProfileAppModule(module, executable))
        return ProfileCodeSource::system;
    // Classify the display name: template functions demangle with a leading return type
    // ("void trussc::Node::forEach<...>(...)"), which shortFunctionName removes.
    auto raw = withoutCloneSuffix(withoutStub(nameInput));
    // MSVC names lambdas "`trussc::Window::prepareAppEvents'::`2'::<lambda_1>::operator()".
    if (raw.starts_with("`")) raw.erase(0, raw.find_first_not_of('`'));
    const auto name = raw.starts_with("-[") || raw.starts_with("+[") ? raw : shortFunctionName(raw);
    for (const auto* prefix : {"trussc::", "tc::", "sg_", "_sg_", "sapp_", "_sapp_", "sgl_", "_sgl_",
                              "saudio_", "_saudio_", "sfetch_", "stbi_", "stbtt_", "-[_sapp_", "+[_sapp_"})
        if (name.starts_with(prefix)) return ProfileCodeSource::trussc;
    if (name.starts_with("tcx::") || name.starts_with("ImGui") ||
        (name.size() > 2 && name.starts_with("Im") && name[2] >= 'A' && name[2] <= 'Z')) return ProfileCodeSource::addon;
    for (const auto* prefix : {"std::", "__cxx", "nlohmann::", "fmt::", "boost::", "__gnu_cxx::",
                              "operator new", "operator delete", "_malloc", "malloc", "free", "memcpy", "memmove", "memset"})
        if (name.starts_with(prefix)) return ProfileCodeSource::library;
    return stub || nameInput.starts_with("[stub] ") ? ProfileCodeSource::system : ProfileCodeSource::app;
}
inline bool isProfileProgramEntry(const std::string& nameInput) {
    const auto name = shortFunctionName(nameInput);
    const auto entry = name.substr(0, name.find('('));
    // Program entries (and the CRT frames above them) are not interesting and would swallow everything.
    for (const char* skip : {"main", "_start", "WinMain", "wWinMain", "wmain", "__scrt_common_main_seh",
                             "__scrt_common_main", "invoke_main", "mainCRTStartup", "WinMainCRTStartup", "wWinMainCRTStartup", "wmainCRTStartup"})
        if (entry == skip) return true;
    return false;
}
} // namespace trussc::internal
