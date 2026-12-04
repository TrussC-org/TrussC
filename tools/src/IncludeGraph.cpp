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
std::string joined(const std::string& text) {
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\' && i + 1 < text.size()) {
            if (text[i + 1] == '\n') {
                ++i;
                continue;
            }
            if (text[i + 1] == '\r' && i + 2 < text.size() && text[i + 2] == '\n') {
                i += 2;
                continue;
            }
        }
        result += text[i];
    }
    return result;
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
std::map<std::string, std::vector<std::string>> classFiles(const std::filesystem::path& projectDir) {
    namespace fs = std::filesystem;
    std::map<std::string, std::vector<std::string>> result;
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
        if (!it->is_regular_file(error) || !headers.count(path.extension().string())) continue;
        std::ifstream input(path, std::ios::binary);
        std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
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
        for (std::sregex_iterator match(text.begin(), text.end(), definition), last; match != last; ++match) {
            const size_t start = static_cast<size_t>(match->position());
            size_t previous = start;
            while (previous && std::isspace(static_cast<unsigned char>(text[previous - 1]))) --previous;
            size_t word = previous;
            while (word && (std::isalnum(static_cast<unsigned char>(text[word - 1])) || text[word - 1] == '_')) --word;
            if (text.substr(word, previous - word) == "friend") continue;
            auto relative = path.lexically_relative(projectDir).generic_string();
            auto& files = result[(*match)[4].str()];
            files.push_back(relative);
            for (const auto& ext : sources) {
                auto sourcePath = path; sourcePath.replace_extension(ext);
                if (fs::is_regular_file(sourcePath, error)) { files.push_back(sourcePath.lexically_relative(projectDir).generic_string()); break; }
                error.clear();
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
        }
        std::sort(pairs.begin(), pairs.end());
        pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
        files.clear();
        for (const auto& pair : pairs) files.insert(files.end(), pair.begin(), pair.end());
    }
    return result;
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
    // Keep these reverse edges local: they are not includes or drawn links.
    for (const auto& edge : graph.edges) {
        if (!included(edge.from) || !included(edge.to) || edge.from == edge.to) continue;
        const auto& implementation = graph.boxes[edge.from];
        const auto& headerBox = graph.boxes[edge.to];
        if (!implementation.hasSource || implementation.entry || hasIncluders[edge.from] ||
            !headerBox.hasHeader || headerBox.framework) continue;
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
        int nesting = 0;
        while (std::getline(lines, line)) {
            line = trim(line);
            if (line.empty() || line[0] != '#') continue;
            line = trim(line.substr(1));
            size_t split = 0;
            while (split < line.size() && (std::isalnum(static_cast<unsigned char>(line[split])) || line[split] == '_')) ++split;
            const auto directive = line.substr(0, split);
            const auto operand = trim(line.substr(split));
            if (directive == "if" || directive == "ifdef" || directive == "ifndef") ++nesting;
            else if (directive == "endif") nesting = std::max(0, nesting - 1);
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
                includes[path].push_back({resolved, nesting > 0});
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
