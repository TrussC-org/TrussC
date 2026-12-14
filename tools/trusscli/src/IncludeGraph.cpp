#include "IncludeGraph.h"
#include "GraphLayout.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <sstream>

namespace projectOps {
namespace {
namespace fs = std::filesystem;
bool shader(const fs::path& path) {
    const auto ext = path.extension().string();
    return ext == ".glsl" || ext == ".vert" || ext == ".frag" || ext == ".metal" || ext == ".hlsl" || ext == ".wgsl";
}
std::string joined(const std::string& text, std::vector<size_t>* lineStarts = nullptr) {
    // Map joined token offsets back to physical lines, including spliced newlines.
    if (lineStarts) *lineStarts = {0};
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            if (text[i + 1] == '\n') {
                if (lineStarts) lineStarts->push_back(result.size());
                ++i;
                continue;
            }
            if (text[i + 1] == '\r' && i + 2 < text.size() && text[i + 2] == '\n') {
                if (lineStarts) lineStarts->push_back(result.size());
                i += 2;
                continue;
            }
        }
        result += text[i];
        if (lineStarts && text[i] == '\n') lineStarts->push_back(result.size());
    }
    return result;
}
#ifndef _WIN32
std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
fs::path normalized(const fs::path& path) {
    std::error_code error;
    auto result = fs::weakly_canonical(path, error);
    return error ? path.lexically_normal() : result;
}
bool under(const fs::path& path, const fs::path& directory) {
    const auto relative = path.lexically_relative(directory);
    return !relative.empty() && *relative.begin() != ".." && !relative.is_absolute();
}
bool source(const fs::path& path) {
    const auto ext = path.extension().string();
    return ext == ".cpp" || ext == ".cc" || ext == ".cxx" || ext == ".c" || ext == ".mm";
}
bool header(const fs::path& path) {
    const auto ext = path.extension().string();
    return ext == ".h" || ext == ".hpp" || ext == ".hh" || ext == ".hxx";
}
std::vector<std::string> dependencies(const std::string& text) {
    std::vector<std::string> result;
    std::istringstream lines(joined(text));
    std::string line;
    while (std::getline(lines, line)) {
        bool escaped = false;
        size_t colon = std::string::npos;
        for (size_t i = 0; i < line.size(); ++i) {
            if (!escaped && line[i] == ':') {
                colon = i;
                break;
            }
            if (!escaped && line[i] == '\\') escaped = true;
            else escaped = false;
        }
        if (colon == std::string::npos) continue;
        std::string word;
        for (size_t i = colon + 1; i <= line.size(); ++i) {
            if (i < line.size() && line[i] == '\\' && i + 1 < line.size()) word += line[++i];
            else if (i == line.size() || std::isspace(static_cast<unsigned char>(line[i]))) {
                if (!word.empty()) result.push_back(word);
                word.clear();
            } else if (line[i] == '#') break;
            else if (line[i] == '$' && i + 1 < line.size() && line[i + 1] == '$') {
                word += '$';
                ++i;
            } else word += line[i];
        }
    }
    return result;
}
std::string trim(const std::string& value) {
    const auto first = value.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    return value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1);
}
// Preserve include operands, blank other literals and comments, including raw strings.
std::string directives(const std::string& input) {
    const auto text = joined(input);
    std::string out;
    size_t lineStart = 0;
    auto blank = [&](size_t start, size_t end) {
        for (size_t j = start; j < end; ++j) {
            out += text[j] == '\n' ? '\n' : ' ';
            if (text[j] == '\n') lineStart = out.size();
        }
    };
    for (size_t i = 0; i < text.size();) {
        if (text.compare(i, 2, "//") == 0 || text.compare(i, 2, "/*") == 0) {
            const bool block = text[i + 1] == '*';
            auto end = block ? text.find("*/", i + 2) : text.find('\n', i + 2);
            end = end == std::string::npos ? text.size() : end + (block ? 2 : 0);
            blank(i, end);
            i = end;
            continue;
        }
        if (text.compare(i, 2, "R\"") == 0) {
            const auto open = text.find('(', i + 2);
            if (open != std::string::npos && open - i <= 18) {
                const auto ending = ")" + text.substr(i + 2, open - i - 2) + "\"";
                const auto close = text.find(ending, open + 1);
                const auto end = close == std::string::npos ? text.size() : close + ending.size();
                blank(i, end);
                i = end;
                continue;
            }
        }
        const auto prefix = trim(out.substr(lineStart));
        bool operand = false;
        if (!prefix.empty() && prefix[0] == '#') operand = trim(prefix.substr(1)) == "include";
        if (operand && (text[i] == '"' || text[i] == '<')) {
            const auto end = text.find(text[i] == '"' ? '"' : '>', i + 1);
            if (end != std::string::npos) {
                out += text.substr(i, end - i + 1);
                i = end + 1;
                continue;
            }
        }
        if (text[i] == '"' || text[i] == '\'') {
            const char quote = text[i];
            size_t end = i + 1;
            while (end < text.size()) {
                if (text[end] == '\\' && end + 1 < text.size()) end += 2;
                else if (text[end++] == quote) break;
            }
            blank(i, end);
            i = end;
            continue;
        }
        out += text[i++];
        if (out.back() == '\n') lineStart = out.size();
    }
    return out;
}
#endif
}
namespace {
std::string sourceTokens(std::string text, std::vector<size_t>& lineStarts) {
    text = joined(text, &lineStarts);
    // Blank comments and literals while preserving token boundaries.
    for (size_t i = 0; i < text.size();) {
        size_t stop = i;
        if (text.compare(i, 2, "//") == 0) { stop = text.find('\n', i + 2); }
        else if (text.compare(i, 2, "/*") == 0) { stop = text.find("*/", i + 2); if (stop != std::string::npos) stop += 2; }
        else if (text.compare(i, 2, "R\"") == 0) {
            const auto open = text.find('(', i + 2);
            if (open != std::string::npos && open - i <= 18) {
                const auto ending = ")" + text.substr(i + 2, open - i - 2) + "\"";
                stop = text.find(ending, open + 1);
                if (stop != std::string::npos) stop += ending.size();
            }
        } else if (text[i] == '\"' || text[i] == '\'') {
            const char quote = text[i]; stop = i + 1;
            while (stop < text.size()) {
                if (text[stop] == '\\' && stop + 1 < text.size()) stop += 2;
                else if (text[stop++] == quote) break;
            }
        }
        if (stop == i) { ++i; continue; }
        if (stop == std::string::npos) stop = text.size();
        std::fill(text.begin() + i, text.begin() + stop, ' '); i = stop;
    }
    return text;
}
size_t bodyEnd(const std::string& text, size_t opening) {
    int depth = 0;
    for (size_t i = opening; i < text.size(); ++i) {
        if (text[i] == '{') ++depth;
        if (text[i] == '}' && --depth == 0) return i + 1;
    }
    return text.size();
}
void scanLifecycle(const std::string& tokens, const std::string& file, LifecycleDeclarations& slots, ClassDetails* details, const std::function<int(size_t)>& lineAt) {
    static const std::array<std::regex, lifecycleCount> patterns = {
        std::regex(R"(\bvoid\s+setup\s*\()"), std::regex(R"(\bvoid\s+update\s*\()"),
        std::regex(R"(\bvoid\s+draw\s*\()"),
        std::regex(R"(\b((void|bool)\s+(mousePressed|mouseReleased|mouseMoved|mouseDragged|mouseScrolled|mouseEntered|mouseExited|keyPressed|keyReleased|windowResized|dragEvent|gotMessage|touchDown|touchPressed|touchMoved|touchUp|touchReleased|touchCancelled|filesDropped|onMousePress|onMouseRelease|onMouseMove|onMouseDrag|onMouseScroll|onMouseEnter|onMouseLeave|onKeyPress|onKeyRelease)\s*\(|listen\s*\())"),
        std::regex(R"(\bvoid\s+audioOut\s*\()"), std::regex(R"(\b(std\s*::\s*(thread|jthread)\b|void\s+threadedFunction\s*\())")};
    if (details) {
        const std::regex reaction(R"(\b(?:void|bool)\s+(mousePressed|mouseReleased|mouseMoved|mouseDragged|mouseScrolled|mouseEntered|mouseExited|keyPressed|keyReleased|windowResized|dragEvent|gotMessage|touchDown|touchPressed|touchMoved|touchUp|touchReleased|touchCancelled|filesDropped|onMousePress|onMouseRelease|onMouseMove|onMouseDrag|onMouseScroll|onMouseEnter|onMouseLeave|onKeyPress|onKeyRelease)\s*\()");
        for (std::sregex_iterator it(tokens.begin(), tokens.end(), reaction), end; it != end; ++it) {
            const auto name = (*it)[1].str();
            if (std::find(details->reactions.begin(), details->reactions.end(), name) == details->reactions.end()) details->reactions.push_back(name);
            details->methodLocations.try_emplace(name, SourceLocation{file, lineAt(static_cast<size_t>(it->position()))});
        }
        const std::regex listener(R"(\.\s*([A-Za-z_][A-Za-z_0-9]*)\s*\.\s*listen\s*\()");
        for (std::sregex_iterator it(tokens.begin(), tokens.end(), listener), end; it != end; ++it) {
            const auto name = (*it)[1].str();
            if (std::find(details->reactions.begin(), details->reactions.end(), name) == details->reactions.end()) details->reactions.push_back(name);
            details->methodLocations.try_emplace(name, SourceLocation{file, lineAt(static_cast<size_t>(it->position()))});
        }
    }
    for (size_t i = 0; i < slots.size(); ++i) {
        for (std::sregex_iterator match(tokens.begin(), tokens.end(), patterns[i]), end; match != end; ++match) {
            if (std::find(slots[i].begin(), slots[i].end(), file) == slots[i].end()) slots[i].push_back(file);
            const char* methodNames[] = {"setup", "update", "draw", "", "audioOut", "threadedFunction"};
            if (details && i != lifecycleEvents && (i != lifecycleThreads || match->str().find("threadedFunction") != std::string::npos))
                details->methodLocations.try_emplace(methodNames[i], SourceLocation{file, lineAt(static_cast<size_t>(match->position()))});
        }
    }
}
}
std::map<std::string, std::vector<std::string>> classFiles(const std::filesystem::path& projectDir, ClassLifecycle* lifecycle, ClassSourceDetails* details) {
    ClassLifecycle localLifecycle;
    if (details && !lifecycle) lifecycle = &localLifecycle;
    if (lifecycle) lifecycle->clear();
    if (details) details->clear();
    namespace fs = std::filesystem;
    std::map<std::string, std::vector<std::string>> result;
    struct SourceText {
        std::string tokens;
        std::vector<size_t> lineStarts;
        int lineAt(size_t offset) const {
            return static_cast<int>(std::upper_bound(lineStarts.begin(), lineStarts.end(), offset) - lineStarts.begin());
        }
    };
    std::map<std::string, SourceText> sourceTexts;
    const std::set<std::string> skipped = {"bin", "addons", "lib", "libs", "vendor", "vendors", "third_party", "thirdparty", "3rdparty", "external", "externals", "extern", "deps"};
    const std::set<std::string> headers = {".h", ".hpp", ".hh", ".hxx", ".inl"};
    const std::vector<std::string> sources = {".cpp", ".cc", ".cxx", ".mm", ".m"};
    const std::regex definition(R"(\b(class|struct)\s+((\[\[[^\]]*\]\]|alignas\s*\([^)]*\))\s*)*([A-Za-z_][A-Za-z_0-9]*)\s*(final\s*)?([:{]))");
    std::error_code error;
    fs::recursive_directory_iterator it(projectDir, fs::directory_options::skip_permission_denied, error), end;
    for (; it != end; it.increment(error)) {
        if (error) { error.clear(); continue; }
        const auto path = it->path();
        if (it->is_directory(error)) {
            const auto name = path.filename().string();
            if ((!name.empty() && name[0] == '.') || name.rfind("build", 0) == 0 || skipped.count(name)) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(error)) continue;
        const bool isHeader = headers.count(path.extension().string()) > 0;
        if (!isHeader && std::find(sources.begin(), sources.end(), path.extension().string()) == sources.end()) continue;
        std::ifstream input(path, std::ios::binary);
        std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        SourceText source;
        text = sourceTokens(std::move(text), source.lineStarts);
        for (std::sregex_iterator match(text.begin(), text.end(), definition), last; match != last; ++match) {
            const size_t start = static_cast<size_t>(match->position());
            size_t previous = start;
            while (previous && std::isspace(static_cast<unsigned char>(text[previous - 1]))) --previous;
            size_t word = previous;
            while (word && (std::isalnum(static_cast<unsigned char>(text[word - 1])) || text[word - 1] == '_')) --word;
            if (text.substr(word, previous - word) == "friend") continue;
            auto relative = path.lexically_relative(projectDir).generic_string();
            const auto name = (*match)[4].str();
            if (details) (*details)[name].declarationLines.try_emplace(relative, source.lineAt(start));
            if (lifecycle) {
                const auto opening = text.find('{', start + match->length() - 1);
                if (opening != std::string::npos) {
                    // Exclude nested classes from their enclosing class's evidence.
                    auto body = text.substr(opening + 1, bodyEnd(text, opening) - opening - 2);
                    size_t nestedOffset = 0;
                    std::smatch nested;
                    auto remaining = body;
                    while (std::regex_search(remaining, nested, definition)) {
                        const auto begin = nestedOffset + static_cast<size_t>(nested.position());
                        const auto brace = body.find('{', begin + nested.length() - 1);
                        if (brace == std::string::npos) break;
                        const auto stop = bodyEnd(body, brace);
                        std::fill(body.begin() + begin, body.begin() + stop, ' ');
                        nestedOffset = stop;
                        remaining = body.substr(stop);
                    }
                    scanLifecycle(body, relative, (*lifecycle)[name], details ? &(*details)[name] : nullptr,
                        [&](size_t offset) { return source.lineAt(opening + 1 + offset); });
                    if (details && (*match)[6].str() == ":") {
                        const auto bases = text.substr(start + match->length(), opening - start - match->length());
                        const std::regex base(R"((?:^|,)\s*(?:(?:public|protected|private|virtual)\s+)*((?:[A-Za-z_][A-Za-z_0-9]*::)*[A-Za-z_][A-Za-z_0-9]*))");
                        for (std::sregex_iterator it(bases.begin(), bases.end(), base), end; it != end; ++it)
                            (*details)[name].bases.push_back((*it)[1].str());
                    }
                }
            }
            auto& files = result[name];
            files.push_back(relative);
            for (const auto& ext : sources) {
                if (!isHeader) break;
                auto sourcePath = path; sourcePath.replace_extension(ext);
                if (fs::is_regular_file(sourcePath, error)) { files.push_back(sourcePath.lexically_relative(projectDir).generic_string()); break; }
                error.clear();
            }
        }
        if (lifecycle) {
            source.tokens = std::move(text);
            sourceTexts.emplace(path.lexically_relative(projectDir).generic_string(), std::move(source));
        }
    }
    if (lifecycle) {
        const std::regex method(R"(\b([A-Za-z_][A-Za-z_0-9]*)\s*::\s*([A-Za-z_][A-Za-z_0-9]*)\s*\([^;{}]*\)[^;{}]*\{)");
        for (const auto& [relative, source] : sourceTexts) {
            const auto& tokens = source.tokens;
            for (std::sregex_iterator match(tokens.begin(), tokens.end(), method), last; match != last; ++match) {
                const auto name = (*match)[1].str();
                if (!result.count(name)) continue;
                auto& files = result[name];
                if (std::find(files.begin(), files.end(), relative) == files.end()) files.push_back(relative);
                const auto opening = static_cast<size_t>(match->position() + match->length() - 1);
                const auto prefix = "void " + (*match)[2].str() + "(";
                scanLifecycle(prefix + tokens.substr(opening, bodyEnd(tokens, opening) - opening), relative, (*lifecycle)[name], details ? &(*details)[name] : nullptr,
                    [&](size_t offset) { return source.lineAt(offset < prefix.size() ? static_cast<size_t>(match->position()) : opening + offset - prefix.size()); });
            }
        }
    }
    // Sort header/source pairs by header, preserving header-first order.
    for (auto& entry : result) {
        auto& files = entry.second;
        std::vector<std::vector<std::string>> pairs;
        for (const auto& file : files) {
            if (headers.count(fs::path(file).extension().string())) pairs.push_back({file});
            else if (!pairs.empty()) pairs.back().push_back(file);
            else pairs.push_back({file});
        }
        std::sort(pairs.begin(), pairs.end());
        pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
        files.clear();
        for (const auto& pair : pairs) files.insert(files.end(), pair.begin(), pair.end());
    }
    return result;
}
// Read naming evidence off the UI thread. Comments/literals cannot manufacture calls.
std::vector<std::string> sourceThreadNames(const std::filesystem::path& directory, bool application) {
    namespace fs = std::filesystem;
    std::set<std::string> names;
    const std::set<std::string> extensions = {".h", ".hpp", ".hh", ".hxx", ".inl", ".cpp", ".cc", ".cxx", ".c", ".mm", ".m"};
    const std::set<std::string> skipped = {"bin", "lib", "libs", "vendor", "vendors", "third_party", "thirdparty", "external", "externals", "deps", "tests", "generated"};
    struct Token { std::string text; bool literal = false; };
    // Bound (source evidence memory): scan at most 64 MiB per directory, 16 MiB per file.
    size_t remaining = 64 * 1024 * 1024;
    std::error_code error;
    fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, error), end;
    for (; it != end; it.increment(error)) {
        if (error) { error.clear(); continue; }
        const auto path = it->path();
        if (it->is_directory(error)) {
            const auto name = path.filename().string();
            if (name.starts_with(".") || name.starts_with("build") || name.starts_with("example") || (application && name == "addons") || skipped.count(name)) it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(error) || !extensions.count(path.extension().string())) continue;
        const auto bytes = fs::file_size(path, error);
        if (error || bytes > 16 * 1024 * 1024 || bytes > remaining) { error.clear(); continue; }
        remaining -= static_cast<size_t>(bytes);
        std::ifstream input(path, std::ios::binary);
        std::string raw(static_cast<size_t>(bytes), '\0');
        input.read(raw.data(), static_cast<std::streamsize>(raw.size()));
        raw.resize(static_cast<size_t>(input.gcount()));
        // C++ line splicing happens before comments and literals. Compact in
        // place so continued comments cannot manufacture naming calls.
        size_t output = 0;
        for (size_t i = 0; i < raw.size(); ++i) {
            if (raw[i] == '\\' && i + 1 < raw.size()) {
                if (raw[i + 1] == '\n') { ++i; continue; }
                if (raw[i + 1] == '\r' && i + 2 < raw.size() && raw[i + 2] == '\n') { i += 2; continue; }
            }
            raw[output++] = raw[i];
        }
        raw.resize(output);
        std::vector<Token> tokens;
        auto identifier = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
        // Bound (token storage): stop evidence collection after one million tokens per file.
        for (size_t i = 0; i < raw.size() && tokens.size() < 1000000;) {
            if (std::isspace(static_cast<unsigned char>(raw[i]))) { ++i; continue; }
            if (raw.compare(i, 2, "//") == 0) {
                const auto end = raw.find('\n', i + 2);
                i = end == std::string::npos ? raw.size() : end;
                continue;
            }
            if (raw.compare(i, 2, "/*") == 0) {
                i += 2;
                size_t depth = 1;
                while (i < raw.size() && depth) {
                    if (raw.compare(i, 2, "/*") == 0) { ++depth; i += 2; }
                    else if (raw.compare(i, 2, "*/") == 0) { --depth; i += 2; }
                    else ++i;
                }
                continue;
            }
            if (raw.compare(i, 2, "R\"") == 0) {
                const auto start = i;
                i += 2;
                // Bound (C++ raw delimiter): the language permits at most 16 characters.
                while (i < raw.size() && i - start <= 18 && raw[i] != '(' && raw[i] != '\n') ++i;
                if (i < raw.size() && raw[i] == '(') {
                    const auto endMarker = ")" + raw.substr(start + 2, i - start - 2) + "\"";
                    const auto end = raw.find(endMarker, i + 1);
                    i = end == std::string::npos ? raw.size() : end + endMarker.size();
                }
                tokens.push_back({"?", false});
                continue;
            }
            if (raw[i] == '"' || raw[i] == '\'') {
                const auto quote = raw[i++];
                const auto start = i;
                bool escaped = false;
                while (i < raw.size() && raw[i] != quote) {
                    if (raw[i] == '\\') { escaped = true; i += std::min(size_t{2}, raw.size() - i); }
                    else ++i;
                }
                // Bound (thread evidence): OS names are short; retain at most 1024 literal bytes.
                const bool valid = quote == '"' && !escaped && i < raw.size() && i - start <= 1024;
                tokens.push_back({valid ? raw.substr(start, i - start) : "?", valid});
                if (i < raw.size()) ++i;
                continue;
            }
            const auto start = i++;
            if (identifier(raw[start])) while (i < raw.size() && identifier(raw[i])) ++i;
            // Bound (source token memory): oversized identifiers cannot name a thread API.
            tokens.push_back({i - start <= 256 ? raw.substr(start, i - start) : "?", false});
        }
        std::map<std::string, std::string> constants;
        for (size_t i = 0; i + 2 < tokens.size(); ++i) {
            size_t next = i + 1;
            if (next + 1 < tokens.size() && tokens[next].text == "[" && tokens[next + 1].text == "]") next += 2;
            if (next + 1 < tokens.size() && tokens[next].text == "=" && tokens[next + 1].literal)
                constants.emplace(tokens[i].text, tokens[next + 1].text);
        }
        for (size_t i = 0; i + 2 < tokens.size(); ++i) {
            if (tokens[i].literal || (tokens[i].text != "setCurrentThreadName" && tokens[i].text != "setThreadName" && tokens[i].text != "Thread") || tokens[i + 1].text != "(") continue;
            size_t arg = i + 2;
            if (tokens[arg].literal) { if (!tokens[arg].text.empty()) names.insert(tokens[arg].text); continue; }
            while (arg + 3 < tokens.size() && tokens[arg + 1].text == ":" && tokens[arg + 2].text == ":") arg += 3;
            const auto found = constants.find(tokens[arg].text);
            if (found != constants.end() && !found->second.empty()) names.insert(found->second);
        }
    }
    return {names.begin(), names.end()};
}
int sharedAreaThreshold(int units) {
    return (std::max)(kSharedAreaMinimum, static_cast<int>(std::ceil(kSharedAreaShare * units)));
}
std::string fileBoxBadge(const FileBox& box) {
    const auto ext = std::filesystem::path(box.relPath).extension().string();
    if (shader(box.relPath)) return ext.substr(1);
    if (box.hasHeader) {
        const auto shaderPath = std::filesystem::path(box.relPath).replace_extension();
        if (shader(shaderPath)) return shaderPath.extension().string().substr(1) + "|h";
        if (box.sourceCount > 1) return "h|" + std::to_string(box.sourceCount) + " cpp";
        return box.hasSource ? "h|cpp" : "h";
    }
    return box.hasSource ? "cpp" : "";
}
std::vector<bool> commonFileBoxes(const IncludeGraph& graph) {
    const int count = static_cast<int>(graph.boxes.size());
    std::vector<std::set<int>> includers(count);
    for (const auto& edge : graph.edges) {
        if (edge.from < 0 || edge.to < 0 || edge.from >= count || edge.to >= count || edge.from == edge.to) continue;
        includers[edge.to].insert(edge.from);
    }
    std::vector<bool> result(count, false);
    for (int i = 0; i < count; ++i) {
        const auto& box = graph.boxes[i];
        if (box.framework) {
            result[i] = box.name == "TrussC";
            continue;
        }
        if (includers[i].empty()) continue;
        int candidates = 0;
        int direct = 0;
        for (int j = 0; j < count; ++j) {
            if (j == i || graph.boxes[j].framework || includers[j].empty()) continue;
            ++candidates;
        }
        for (int j : includers[i]) if (!graph.boxes[j].framework) ++direct;
        const int threshold = (std::max)(3, static_cast<int>(std::ceil(kCommonIncludeShare * candidates)));
        result[i] = direct >= threshold;
    }
    return result;
}
std::vector<bool> shortcutFileEdges(const IncludeGraph& graph, const std::vector<bool>& common) {
    const int count = static_cast<int>(graph.boxes.size());
    std::vector<bool> result(graph.edges.size(), false);
    auto nonCommon = [&](int node) {
        return node >= 0 && node < count && (static_cast<size_t>(node) >= common.size() || !common[node]);
    };
    std::vector<std::vector<int>> children(count);
    for (const auto& edge : graph.edges) {
        if (nonCommon(edge.from) && nonCommon(edge.to)) children[edge.from].push_back(edge.to);
    }
    // Tarjan's SCCs identify the edges that must remain visible in cycles.
    std::vector<int> index(count, -1);
    std::vector<int> low(count);
    std::vector<int> component(count, -1);
    std::vector<int> stack;
    std::vector<bool> active(count, false);
    int nextIndex = 0;
    int components = 0;
    std::function<void(int)> visit = [&](int node) {
        index[node] = nextIndex;
        low[node] = nextIndex;
        ++nextIndex;
        stack.push_back(node);
        active[node] = true;
        for (int child : children[node]) {
            if (index[child] < 0) {
                visit(child);
                low[node] = (std::min)(low[node], low[child]);
            } else if (active[child]) low[node] = (std::min)(low[node], index[child]);
        }
        if (low[node] != index[node]) return;
        while (!stack.empty()) {
            const int member = stack.back();
            stack.pop_back();
            active[member] = false;
            component[member] = components;
            if (member == node) break;
        }
        ++components;
    };
    for (int node = 0; node < count; ++node) {
        if (nonCommon(node) && index[node] < 0) visit(node);
    }
    // Follow only condensation edges, preserving their original endpoints.
    // An alternate path must not require travel inside a cyclic component.
    std::vector<std::vector<bool>> reachable(count, std::vector<bool>(count, false));
    for (int node = 0; node < count; ++node) {
        for (int child : children[node]) {
            if (component[node] != component[child]) reachable[node][child] = true;
        }
    }
    for (int via = 0; via < count; ++via) {
        for (int from = 0; from < count; ++from) {
            if (!reachable[from][via]) continue;
            for (int to = 0; to < count; ++to) {
                if (reachable[via][to]) reachable[from][to] = true;
            }
        }
    }
    for (size_t i = 0; i < graph.edges.size(); ++i) {
        const auto& edge = graph.edges[i];
        if (!nonCommon(edge.from) || !nonCommon(edge.to) || component[edge.from] == component[edge.to]) continue;
        for (int child : children[edge.from]) {
            if (component[edge.from] != component[child] && reachable[child][edge.to]) {
                result[i] = true;
                break;
            }
        }
    }
    return result;
}
FileOwnership fileOwnership(const IncludeGraph& graph, const std::vector<bool>& common) {
    const int count = static_cast<int>(graph.boxes.size());
    const int root = count;
    FileOwnership result;
    result.frame.assign(count, -1);
    std::vector<std::vector<int>> children(count + 1), parents(count + 1);
    std::vector<bool> hasIncluders(count, false);
    auto included = [&](int node) {
        return node >= 0 && node < count && (node >= static_cast<int>(common.size()) || !common[node]);
    };
    for (const auto& edge : graph.edges) {
        if (edge.from >= 0 && edge.from < count && edge.to >= 0 && edge.to < count && edge.from != edge.to)
            hasIncluders[edge.to] = true;
        if (!included(edge.from) || !included(edge.to)) continue;
        children[edge.from].push_back(edge.to);
        parents[edge.to].push_back(edge.from);
    }
    // Linked implementations participate in ownership through their project headers.
    // A box that has its own header but nobody includes it is an unused class, not a
    // helper translation unit: it links only to a same-name header, never to a shared
    // header it happens to use. Keep these reverse edges local: they are not includes or drawn links.
    for (const auto& edge : graph.edges) {
        if (!included(edge.from) || !included(edge.to) || edge.from == edge.to) continue;
        const auto& implementation = graph.boxes[edge.from];
        const auto& headerBox = graph.boxes[edge.to];
        if (!implementation.hasSource || implementation.entry || hasIncluders[edge.from] ||
            !headerBox.hasHeader || headerBox.framework ||
            (implementation.hasHeader && implementation.name != headerBox.name)) continue;
        children[edge.to].push_back(edge.from);
        parents[edge.from].push_back(edge.to);
    }
    bool hasEntry = false;
    for (int node = 0; node < count; ++node) if (included(node) && graph.boxes[node].entry) hasEntry = true;
    for (int node = 0; node < count; ++node) {
        if (!included(node) || (hasEntry ? !graph.boxes[node].entry : !parents[node].empty())) continue;
        children[root].push_back(node);
        parents[node].push_back(root);
    }
    std::vector<bool> seen(count + 1, false);
    std::vector<int> order;
    std::function<void(int)> visit = [&](int node) {
        seen[node] = true;
        for (int child : children[node]) if (!seen[child]) visit(child);
        order.push_back(node);
    };
    visit(root);
    result.unreached.resize(count, false);
    for (int node = 0; node < count; ++node) result.unreached[node] = included(node) && !seen[node];
    std::reverse(order.begin(), order.end());
    std::vector<int> rank(count + 1, -1), idom(count + 1, -1);
    for (int i = 0; i < static_cast<int>(order.size()); ++i) rank[order[i]] = i;
    idom[root] = root;
    // Cooper-Harvey-Kennedy: intersect known dominator chains in reverse postorder.
    auto intersect = [&](int a, int b) {
        while (a != b) {
            while (rank[a] > rank[b]) a = idom[a];
            while (rank[b] > rank[a]) b = idom[b];
        }
        return a;
    };
    bool changed = true;
    while (changed) {
        changed = false;
        for (size_t i = 1; i < order.size(); ++i) {
            const int node = order[i];
            int owner = -1;
            for (int parent : parents[node]) {
                if (idom[parent] < 0) continue;
                owner = owner < 0 ? parent : intersect(owner, parent);
            }
            if (idom[node] == owner) continue;
            idom[node] = owner;
            changed = true;
        }
    }
    std::vector<std::vector<int>> dominated(count + 1), members(count + 1);
    for (int node = 0; node < count; ++node) if (idom[node] >= 0) dominated[idom[node]].push_back(node);
    std::function<void(int)> collect = [&](int node) {
        if (node != root) members[node].push_back(node);
        for (int child : dominated[node]) {
            collect(child);
            members[node].insert(members[node].end(), members[child].begin(), members[child].end());
        }
        std::sort(members[node].begin(), members[node].end());
    };
    collect(root);
    // The common entry chain is the spine, ending at the first dominator branch.
    std::vector<bool> spine(count + 1, false);
    int entry = root;
    while (dominated[entry].size() == 1) {
        entry = dominated[entry].front();
        spine[entry] = true;
    }
    std::function<void(int, int, int)> frame = [&](int node, int parent, int depth) {
        if (node != root && !spine[node] && members[node].size() >= 2 && depth < 2) {
            const int index = static_cast<int>(result.frames.size());
            result.frames.push_back({node, parent, members[node]});
            parent = index;
            ++depth;
        }
        if (node != root) result.frame[node] = parent;
        for (int child : dominated[node]) frame(child, parent, depth);
    };
    frame(root, -1, 0);
    result.spine.assign(spine.begin(), spine.begin() + count);
    std::vector<int> sorted(result.frames.size()), mapping(result.frames.size());
    for (int i = 0; i < static_cast<int>(sorted.size()); ++i) sorted[i] = i;
    std::sort(sorted.begin(), sorted.end(), [&](int a, int b) {
        const int x = result.frames[a].owner;
        const int y = result.frames[b].owner;
        if (graph.boxes[x].name != graph.boxes[y].name) return graph.boxes[x].name < graph.boxes[y].name;
        if (graph.boxes[x].relPath != graph.boxes[y].relPath) return graph.boxes[x].relPath < graph.boxes[y].relPath;
        return x < y;
    });
    for (int i = 0; i < static_cast<int>(sorted.size()); ++i) mapping[sorted[i]] = i;
    auto frames = result.frames;
    for (int i = 0; i < static_cast<int>(sorted.size()); ++i) {
        result.frames[i] = frames[sorted[i]];
        if (result.frames[i].parent >= 0) result.frames[i].parent = mapping[result.frames[i].parent];
    }
    for (int& index : result.frame) if (index >= 0) index = mapping[index];
    return result;
}
std::vector<std::vector<std::string>> crossAreaFileBoxes(const IncludeGraph& graph,
    const std::vector<bool>& common) {
    const int count = static_cast<int>(graph.boxes.size());
    std::vector<std::vector<std::string>> result(count);
    std::vector<bool> shelf(count, false);
    std::vector<bool> protectedBox(count, false);
    std::vector<std::set<int>> includers(count);
    std::vector<std::pair<int, int>> edges;
    std::vector<Size> sizes;
    for (int node = 0; node < count; ++node) {
        shelf[node] = node < static_cast<int>(common.size()) && common[node];
        sizes.push_back({1, 1, graph.boxes[node].name});
    }
    for (const auto& edge : graph.edges) {
        if (edge.from < 0 || edge.to < 0 || edge.from >= count || edge.to >= count || edge.from == edge.to) continue;
        includers[edge.to].insert(edge.from);
        edges.emplace_back(edge.from, edge.to);
    }
    for (int node = 0; node < count; ++node) {
        protectedBox[node] = graph.boxes[node].framework || includers[node].empty();
    }
    // Classify each pass against the same snapshot, then move its candidates together.
    for (int pass = 0; pass < 3; ++pass) {
        const auto ownership = fileOwnership(graph, shelf);
        const auto areas = layoutFileAreas(sizes, edges, ownership, shelf, {});
        std::vector<int> unit(count);
        std::vector<std::string> names(count);
        for (int node = 0; node < count; ++node) {
            unit[node] = node;
            names[node] = graph.boxes[node].name;
            if (ownership.spine[node]) protectedBox[node] = true;
            int frame = ownership.frame[node];
            if (frame < 0) continue;
            while (ownership.frames[frame].parent >= 0) frame = ownership.frames[frame].parent;
            unit[node] = ownership.frames[frame].owner;
        }
        for (const auto& frame : ownership.frames) protectedBox[frame.owner] = true;
        for (const auto& cycle : areas.cycles) {
            std::vector<int> members;
            for (const auto& part : cycle.units) {
                for (int node : part.members) {
                    protectedBox[node] = true;
                    members.push_back(node);
                }
            }
            if (cycle.scope >= 0) continue;
            std::sort(members.begin(), members.end(), [&](int a, int b) {
                if (names[a] != names[b]) return names[a] < names[b];
                return a < b;
            });
            const int key = members.front();
            std::string name;
            for (int node : members) {
                if (!name.empty()) name += " / ";
                name += graph.boxes[node].name;
                unit[node] = key;
            }
            names[key] = name;
        }
        std::set<int> topUnits;
        for (int node = 0; node < count; ++node) {
            if (!shelf[node] && !ownership.unreached[node]) topUnits.insert(unit[node]);
        }
        const int threshold = sharedAreaThreshold(static_cast<int>(topUnits.size()));
        bool changed = false;
        for (int node = 0; node < count; ++node) {
            if (shelf[node] || protectedBox[node] || ownership.unreached[node]) continue;
            std::set<int> units;
            for (int from : includers[node]) {
                if (!shelf[from] && !ownership.unreached[from]) units.insert(unit[from]);
            }
            if (static_cast<int>(units.size()) < threshold) continue;
            for (int key : units) result[node].push_back(names[key]);
            std::sort(result[node].begin(), result[node].end());
            changed = true;
        }
        if (!changed) break;
        for (int node = 0; node < count; ++node) {
            if (!result[node].empty()) shelf[node] = true;
        }
    }
    return result;
}
namespace {
// Macros whose #if/#ifdef decide which platform or build configuration (debug/release)
// compiles an include. Anything else (include guards, app feature flags) is not shown.
bool platformCondition(const std::string& condition) {
    static const std::regex macro(R"(\b(_WIN32|_WIN64|__APPLE__|__MACH__|TARGET_OS_[A-Z_]+|TARGET_IPHONE_SIMULATOR|__ANDROID__|__linux__|__unix__|__EMSCRIPTEN__|__FreeBSD__|NDEBUG|DEBUG|_DEBUG)\b)");
    return std::regex_search(condition, macro);
}
}

IncludeGraph buildIncludeGraph(const fs::path& projectDir, const fs::path& buildDir, const std::string& appTarget) {
    IncludeGraph result;
#ifdef _WIN32
    (void)projectDir;
    (void)buildDir;
    (void)appTarget;
    result.status = IncludeGraph::Status::unsupported;
    return result;
#else
    const auto project = normalized(fs::absolute(projectDir));
    const auto build = normalized(buildDir.is_absolute() ? buildDir : project / buildDir);
    const auto target = build / "CMakeFiles" / (appTarget + ".dir");
    std::vector<fs::path> depfiles;
    std::error_code error;
    for (fs::recursive_directory_iterator it(target, fs::directory_options::skip_permission_denied, error), end;
         it != end; it.increment(error)) {
        if (error) break;
        if (it->is_regular_file(error) && it->path().string().ends_with(".o.d")) depfiles.push_back(it->path());
    }
    std::sort(depfiles.begin(), depfiles.end());
    if (depfiles.empty()) {
        result.status = fs::exists(build / ".ninja_deps", error) ? IncludeGraph::Status::unsupported : IncludeGraph::Status::notBuilt;
        return result;
    }
    result.status = IncludeGraph::Status::ok;
    std::set<fs::path> deps, files, covered;
    auto frameworkGroup = [&](const fs::path& path) -> std::string {
        // A project may itself live in an addon's examples directory. Only
        // descendants of that project, not its parent directories, classify it.
        const auto full = under(path, project) ? "/" + path.lexically_relative(project).generic_string() : path.generic_string();
        if (under(path, project)) {
            const auto relative = path.lexically_relative(project);
            fs::path prefix;
            static const std::set<std::string> vendorDirs = {"lib", "libs", "vendor", "vendors", "third_party", "thirdparty", "3rdparty", "external", "externals", "extern", "deps"};
            for (auto it = relative.begin(); it != relative.end(); ++it) {
                if (std::next(it) == relative.end()) break;
                prefix /= *it;
                auto name = it->string();
                std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return std::tolower(c); });
                if (!vendorDirs.contains(name)) continue;
                const auto child = std::next(it);
                if (std::next(child) != relative.end()) prefix /= *child;
                return "vendor:" + prefix.generic_string();
            }
        }
        const auto addon = full.find("/addons/");
        if (addon != std::string::npos) {
            const auto begin = addon + 8;
            const auto name = full.substr(begin, full.find('/', begin) - begin);
            if (name.starts_with("tcx")) return "addon:" + name;
        }
        if (full.find("/core/include/") != std::string::npos) return "core";
        return {};
    };
    auto own = [&](const fs::path& path) {
        return under(path, project) && !under(path, build) && frameworkGroup(path).empty();
    };
    for (const auto& depfile : depfiles) {
        error.clear();
        const auto depTime = fs::last_write_time(depfile, error);
        const bool haveTime = !error;
        for (const auto& name : dependencies(read(depfile))) {
            fs::path path(name);
            path = normalized(path.is_absolute() ? path : build / path);
            deps.insert(path);
            if (!own(path)) continue;
            files.insert(path);
            covered.insert(path);
            error.clear();
            const auto time = fs::last_write_time(path, error);
            if (!error && haveTime && time > depTime) result.possiblyStale = true;
        }
    }
    std::set<fs::path> directories{project / "src"};
    for (const auto& path : files) directories.insert(path.parent_path());
    for (const auto& directory : directories) {
        error.clear();
        for (fs::recursive_directory_iterator it(directory, fs::directory_options::skip_permission_denied, error), end;
             it != end; it.increment(error)) {
            if (error) break;
            if (under(normalized(it->path()), build)) {
                if (it->is_directory(error)) it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(error)) continue;
            const auto path = normalized(it->path());
            if (own(path) && (source(path) || header(path) || shader(path))) files.insert(path);
        }
    }
    std::map<fs::path, std::vector<std::pair<fs::path, bool>>> includes;
    auto shaderSource = [&](const std::string& name) -> fs::path {
        if (!name.ends_with(".h")) return {};
        const auto operand = name.substr(0, name.size() - 2);
        std::vector<fs::path> suffixMatches, filenameMatches;
        for (const auto& candidate : files) {
            if (!shader(candidate) || candidate.filename() != fs::path(operand).filename()) continue;
            filenameMatches.push_back(candidate);
            const auto relative = candidate.lexically_relative(project).generic_string();
            if (relative == operand || relative.ends_with("/" + operand)) suffixMatches.push_back(candidate);
        }
        const auto& matches = suffixMatches.empty() ? filenameMatches : suffixMatches;
        return matches.size() == 1 ? matches.front() : fs::path{};
    };
    std::set<fs::path> entries;
    const std::regex entryPattern(R"(\bint\s+main\s*\(|\bWinMain\s*\()");
    for (const auto& path : files) {
        if (source(path) && std::regex_search(directives(read(path)), entryPattern)) entries.insert(path);
    }
    for (const auto& path : files) {
        if (!own(path) || (!source(path) && !header(path) && !shader(path))) continue;
        std::istringstream lines(directives(read(path)));
        std::string line;
        // Only platform and build-configuration conditions make an include conditional.
        // Include guards and app feature flags are ignored: the stack keeps, per open
        // #if, whether that block is platform/config-dependent.
        std::vector<bool> blocks;
        auto conditional = [&] { return std::find(blocks.begin(), blocks.end(), true) != blocks.end(); };
        while (std::getline(lines, line)) {
            line = trim(line);
            if (line.empty() || line[0] != '#') continue;
            line = trim(line.substr(1));
            size_t split = 0;
            while (split < line.size() && (std::isalnum(static_cast<unsigned char>(line[split])) || line[split] == '_')) ++split;
            const auto directive = line.substr(0, split);
            const auto operand = trim(line.substr(split));
            if (directive == "if" || directive == "ifdef" || directive == "ifndef") blocks.push_back(platformCondition(operand));
            else if ((directive == "elif" || directive == "elifdef" || directive == "elifndef") && !blocks.empty()) blocks.back() = blocks.back() || platformCondition(operand);
            else if (directive == "endif" && !blocks.empty()) blocks.pop_back();
            else if (directive == "include") {
                if (operand.empty() || (operand[0] != '"' && operand[0] != '<')) {
                    ++result.unresolvedIncludes;
                    continue;
                }
                const auto close = operand.find(operand[0] == '"' ? '"' : '>', 1);
                if (close == std::string::npos) {
                    ++result.unresolvedIncludes;
                    continue;
                }
                const auto name = operand.substr(1, close - 1);
                fs::path resolved;
                if (operand[0] == '"') {
                    const auto local = normalized(path.parent_path() / name);
                    if (fs::is_regular_file(local, error)) resolved = local;
                }
                if (resolved.empty()) {
                    const std::string suffix = "/" + name;
                    for (const auto& dep : deps) {
                        if (dep.generic_string().ends_with(suffix)) {
                            if (!resolved.empty()) {
                                resolved.clear();
                                break;
                            }
                            resolved = dep;
                        }
                    }
                }
                if (resolved.empty() || !files.contains(resolved)) {
                    const auto matchingShader = shaderSource(name);
                    if (!matchingShader.empty()) resolved = matchingShader;
                }
                if (resolved.empty()) {
                    ++result.unresolvedIncludes;
                    continue;
                }
                includes[path].push_back({resolved, conditional()});
            }
        }
    }
    std::map<fs::path, fs::path> implementations;
    for (const auto& path : files) {
        if (shader(path)) {
            const fs::path generated(path.string() + ".h");
            if (files.contains(generated)) implementations[path] = generated;
        }
        if (!source(path) || entries.contains(path)) continue;
        bool sameStem = false;
        for (const auto& candidate : files) {
            if (header(candidate) && candidate.parent_path() == path.parent_path() && candidate.stem() == path.stem()) sameStem = true;
        }
        if (sameStem) continue;
        fs::path best;
        for (const auto& [candidate, conditional] : includes[path]) {
            if (!files.contains(candidate) || !header(candidate)) continue;
            const auto stem = candidate.stem().string();
            if (stem.size() < 3 || !path.stem().string().starts_with(stem)) continue;
            if (best.empty() || stem.size() > best.stem().string().size() ||
                (stem.size() == best.stem().string().size() && candidate < best)) best = candidate;
        }
        if (!best.empty()) implementations[path] = best;
    }
    std::map<std::string, FileBox> groups;
    std::map<std::string, std::vector<std::string>> groupFiles;
    std::map<fs::path, std::string> keys;
    auto classify = [&](const fs::path& path) {
        std::string key = frameworkGroup(path);
        FileBox box;
        if (key.starts_with("vendor:")) {
            box.name = fs::path(key.substr(7)).filename().string();
            box.framework = true;
            box.vendored = true;
        } else if (key.starts_with("addon:")) {
            box.name = key.substr(6);
            box.framework = true;
        } else if (key == "core") {
            box.name = "TrussC";
            box.framework = true;
        } else if (own(path)) {
            if (!header(path) && !source(path) && !shader(path)) return;
            auto stem = implementations.contains(path) ? implementations.at(path) : path;
            stem.replace_extension();
            key = "project:" + stem.generic_string();
            if (entries.contains(path)) key += ":entry:" + path.extension().string();
            const auto primary = implementations.contains(path) ? implementations.at(path) : path;
            box.name = primary.stem().string();
            box.relPath = primary.lexically_relative(project).generic_string();
        } else return;
        box.hasHeader = header(path);
        box.hasSource = source(path);
        box.sourceCount = source(path) ? 1 : 0;
        box.entry = entries.contains(path);
        if (keys.contains(path)) return;
        if (!box.framework) groupFiles[key].push_back(path.lexically_relative(project).generic_string());
        auto [it, inserted] = groups.try_emplace(key, box);
        if (!inserted) {
            if (box.hasHeader && (!it->second.hasHeader || box.relPath < it->second.relPath)) it->second.relPath = box.relPath;
            it->second.hasHeader |= box.hasHeader;
            it->second.hasSource |= box.hasSource;
            it->second.sourceCount += box.sourceCount;
            it->second.entry |= box.entry;
        }
        keys[path] = key;
    };
    for (const auto& path : deps) classify(path);
    for (const auto& path : files) {
        classify(path);
        if (source(path) && !covered.contains(path)) result.possiblyStale = true;
    }
    std::map<std::string, int> indices;
    for (const auto& [key, box] : groups) {
        indices[key] = int(result.boxes.size());
        auto boxFiles = groupFiles[key];
        std::sort(boxFiles.begin(), boxFiles.end(), [](const std::string& a, const std::string& b) {
            const bool ha = header(a), hb = header(b);
            return ha != hb ? ha : a < b;
        });
        result.boxFiles.push_back(std::move(boxFiles));
        result.boxes.push_back(box);
    }
    std::map<std::pair<int, int>, FileEdge> edges;
    for (const auto& [path, links] : includes) {
        if (!keys.contains(path)) continue;
        for (const auto& [resolved, conditional] : links) {
            if (!keys.contains(resolved)) continue;
            const int from = indices.at(keys.at(path));
            const int to = indices.at(keys.at(resolved));
            if (from == to) continue;
            auto [it, inserted] = edges.try_emplace({from, to}, FileEdge{from, to, conditional, header(path)});
            if (!inserted) {
                it->second.conditional &= conditional;
                it->second.fromHeader |= header(path);
            }
        }
    }
    for (const auto& [key, edge] : edges) result.edges.push_back(edge);
    return result;
#endif
}
}
