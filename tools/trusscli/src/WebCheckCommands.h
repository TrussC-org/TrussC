#pragma once

#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace projectOps {
// CMake's compilation database uses host command-line quoting. Tokenize only:
// never run the database's command through a shell.
inline std::vector<std::string> splitWebCompileCommand(const std::string& command) {
    std::vector<std::string> result;
    std::string argument;
    char quote = 0;
    bool started = false;
    for (size_t i = 0; i < command.size(); ++i) {
        const char c = command[i];
        if (!quote && (c == ' ' || c == '\t' || c == '\n')) {
            if (started) result.push_back(std::move(argument));
            argument.clear();
            started = false;
            continue;
        }
        started = true;
#ifdef _WIN32
        // Windows argv quoting: backslashes are literal except before a quote.
        if (c == '\\') {
            size_t end = i;
            while (end < command.size() && command[end] == '\\') ++end;
            if (end < command.size() && command[end] == '"') {
                argument.append((end - i) / 2, '\\');
                if ((end - i) % 2) argument += '"';
                else quote = quote ? 0 : '"';
                i = end;
            } else {
                argument.append(end - i, '\\');
                i = end - 1;
            }
        } else if (c == '"') quote = quote ? 0 : '"';
        else argument += c;
#else
        if (c == '\\' && quote != '\'') {
            if (++i == command.size()) throw std::runtime_error("unfinished escape in Web compile command");
            // Inside double quotes only these characters are escaped by sh.
            if (quote == '"' && command[i] != '"' && command[i] != '\\' &&
                command[i] != '$' && command[i] != '`' && command[i] != '\n') argument += '\\';
            if (command[i] != '\n') argument += command[i];
        } else if ((c == '\'' || c == '"') && (!quote || quote == c)) {
            quote = quote ? 0 : c;
        } else argument += c;
#endif
    }
    if (quote) throw std::runtime_error("unfinished quote in Web compile command");
    if (started) result.push_back(std::move(argument));
    return result;
}

inline std::vector<std::string> webSyntaxCommand(const std::vector<std::string>& compile) {
    if (compile.empty()) throw std::runtime_error("empty Web compile command");
    std::vector<std::string> result{compile.front()};
    for (size_t i = 1; i < compile.size(); ++i) {
        const auto& flag = compile[i];
        // Keep all language, include, define and addon settings. Drop object,
        // dependency outputs. Keep CMake's textual PCH include, but discard its
        // precompiled input so a fresh check needs no compiled .pch file.
        if (flag == "-Xclang" && i + 1 < compile.size() && compile[i + 1] == "-include-pch") {
            if (i + 3 >= compile.size() || compile[i + 2] != "-Xclang")
                throw std::runtime_error("missing value for Web precompiled header");
            i += 3;
            continue;
        }
        if (flag == "-c" || flag == "-MD" || flag == "-MMD" || flag == "-MP") continue;
        if (flag == "-o" || flag == "-MF" || flag == "-MT" || flag == "-MQ" || flag == "-MJ" ||
            flag == "-include-pch") {
            if (++i == compile.size()) throw std::runtime_error("missing value for " + flag);
            continue;
        }
        if (flag.rfind("-o", 0) == 0 || flag.rfind("-MF", 0) == 0 ||
            flag.rfind("-MT", 0) == 0 || flag.rfind("-MQ", 0) == 0 || flag.rfind("-MJ", 0) == 0) continue;
        result.push_back(flag);
    }
    result.push_back("-fsyntax-only");
    result.push_back("-Wno-error=user-defined-warnings");
    return result;
}
} // namespace projectOps
