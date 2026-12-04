"""Headless structure graph adapters, background cache and layered layout."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class StructureTest(unittest.TestCase):
    def test_graphs(self):
        with tempfile.TemporaryDirectory(prefix="structure-") as temporary:
            source = Path(temporary) / "test.cpp"
            source.write_text(r'''
#include "ClassGraph.h"
#include "IncludeGraph.h"
#include "IncludeGraphMonitor.h"
#include "GraphLayout.h"
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <random>
using namespace projectOps;
namespace fs = std::filesystem;
using Json = nlohmann::json;
void put(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path) << text;
}
int box(const IncludeGraph& graph, const std::string& name) {
    for (int i = 0; i < int(graph.boxes.size()); ++i) if (graph.boxes[i].name == name) return i;
    return -1;
}
bool edge(const IncludeGraph& graph, const std::string& from, const std::string& to, bool conditional) {
    for (const auto& e : graph.edges) if (e.from == box(graph, from) && e.to == box(graph, to)) return e.conditional == conditional;
    return false;
}
std::string escaped(const fs::path& path) {
    std::string result;
    for (char c : path.string()) {
        if (c == ' ') result += '\\';
        result += c;
    }
    return result;
}
int main(int argc, char** argv) {
    assert(argc == 2);
    auto reply = Json::parse(R"({"classes":[
        {"type":"Spinner","instances":3,"bases":["Particle"],"inheritanceAvailable":true},
        {"type":"Particle","instances":0,"bases":["trussc::RectNode"],"inheritanceAvailable":true},
        {"type":"trussc::RectNode","instances":0,"bases":["trussc::Node"],"inheritanceAvailable":true},
        {"type":"trussc::Node","instances":0,"bases":["std::enable_shared_from_this<trussc::Node>","trussc::Above"],"inheritanceAvailable":true},
        {"type":"trussc::Above","instances":0,"bases":["trussc::Highest"],"inheritanceAvailable":true},
        {"type":"trussc::Unused","instances":1,"bases":["trussc::Node"],"inheritanceAvailable":true}
    ]})");
    auto classes = parseClassGraph(reply);
    assert(classes.inheritanceAvailable && classes.nodes.size() == 4 && classes.edges.size() == 3);
    for (const auto& node : classes.nodes) {
        assert(node.type.find("Above") == std::string::npos);
        assert(node.type.find("enable_shared") == std::string::npos);
        assert(node.type.find("Unused") == std::string::npos);
        if (node.type == "trussc::Node") assert(node.framework && node.displayName == "Node");
    }
    for (const auto& [base, derived] : classes.edges) {
        const auto& a = classes.nodes[base].type;
        const auto& b = classes.nodes[derived].type;
        assert((a == "Particle" && b == "Spinner") || (a == "trussc::Node" && b == "trussc::RectNode") || (a == "trussc::RectNode" && b == "Particle"));
    }
    auto allClasses = parseClassGraph(reply, {true});
    assert(allClasses.nodes.size() == 7);
    for (const auto& node : allClasses.nodes) assert(!node.type.starts_with("std::"));
    std::string method;
    assert(classMethodName("Particle", "Particle::update()", method) && method == "update()");
    assert(!classMethodName("Particle", "Particle::Inner::f()", method));
    assert(classMethodName("trussc::Node", "trussc::Node::updateTree()", method));
    assert(classMethodName("Particle<int>", "Particle<int>::update()", method));
    auto tree = Json::parse(R"({"tree":{"type":"trussc::Node","id":1,"members":{"base":1},"children":[{"type":"Particle","id":3,"members":{"base":1,"own":2}},{"type":"Particle","id":2,"members":{"base":1,"own":3}}]}})");
    auto members = parseClassMembers(tree);
    assert(members.types.at("Particle").id == 2);
    auto own = ownClassMembers(members, classes, "Particle");
    assert(own.size() == 1 && own.at("own") == 3);
    members.types.erase("trussc::Node");
    own = ownClassMembers(members, classes, "Particle");
    assert(own.size() == 1 && own.contains("own"));
    reply["classes"][0]["inheritanceAvailable"] = false;
    classes = parseClassGraph(reply);
    assert(!classes.inheritanceAvailable && classes.edges.empty() && classes.nodes.size() == 4);
    classes = parseClassGraph(Json::parse(R"({"classes":[null,7,{}, {"type":5}, {"type":"User","instances":"bad","bases":false}]})"));
    assert(classes.nodes.size() == 1 && classes.nodes[0].instances == -1 && !classes.inheritanceAvailable);
    assert(parseClassGraph(Json()).nodes.empty());
    assert(parseClassGraph(Json::array()).nodes.empty());
    assert(parseClassGraph(Json{{"classes", false}}).nodes.empty());

    IncludeGraph commonGraph;
    commonGraph.boxes.push_back({"TrussC", "", true});
    commonGraph.boxes.push_back({"tcxAddon", "", true});
    commonGraph.boxes.push_back({"popular", ""});
    commonGraph.boxes.push_back({"less", ""});
    for (int i = 0; i < 10; ++i) commonGraph.boxes.push_back({std::to_string(i), ""});
    commonGraph.boxes.push_back({"root", ""});
    for (int i = 0; i < 10; ++i) {
        commonGraph.edges.push_back({14, i + 4});
        commonGraph.edges.push_back({i + 4, 0});
        commonGraph.edges.push_back({i + 4, 1});
        if (i < 6) commonGraph.edges.push_back({i + 4, 2});
        if (i < 4) commonGraph.edges.push_back({i + 4, 3});
    }
    auto common = commonFileBoxes(commonGraph);
    assert(common[0] && !common[1] && common[2] && !common[3]);
    for (int i = 4; i < 14; ++i) assert(!common[i]);
    IncludeGraph tiny;
    tiny.boxes = {{"header", ""}, {"a", ""}, {"b", ""}, {"c", ""}};
    tiny.edges = {{1, 0}, {2, 0}};
    assert(!commonFileBoxes(tiny)[0]);
    tiny.edges.push_back({3, 0});
    assert(commonFileBoxes(tiny)[0]);

    IncludeGraph shortcuts;
    shortcuts.boxes = {{"A", ""}, {"B", ""}, {"C", ""}, {"D", ""}};
    std::vector<bool> noCommon(4, false);
    shortcuts.edges = {{0, 1}, {1, 2}, {0, 2}};
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>({false, false, true}));
    shortcuts.edges = {{0, 1}, {1, 2}, {2, 3}, {0, 3}};
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>({false, false, false, true}));
    shortcuts.edges = {{0, 1}, {0, 2}, {1, 3}, {2, 3}};
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>(4, false));
    shortcuts.edges.push_back({0, 3, true});
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>({false, false, false, false, true}));
    shortcuts.edges = {{0, 1, true}, {1, 2, true}, {0, 2}};
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>({false, false, true}));
    shortcuts.edges = {{1, 2}, {2, 1}, {0, 1}, {0, 2}};
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>(4, false));
    // Reaching D through B -> C would require an internal cycle edge.
    shortcuts.edges = {{1, 2}, {2, 1}, {0, 1}, {2, 3}, {0, 3}};
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>(5, false));
    // A path through the same member of a cycle still proves a shortcut.
    shortcuts.edges.push_back({1, 3});
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>({false, false, false, false, true, false}));
    shortcuts.edges = {{0, 1}, {1, 2}, {0, 2}, {0, 0}, {-1, 2}, {0, 4}};
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>({false, false, true, false, false, false}));
    for (int commonBox = 0; commonBox < 3; ++commonBox) {
        auto shelf = noCommon;
        shelf[commonBox] = true;
        assert(shortcutFileEdges(shortcuts, shelf) == std::vector<bool>(6, false));
    }
    assert(shortcutFileEdges({}, {}).empty());
    std::reverse(shortcuts.edges.begin(), shortcuts.edges.end());
    assert(shortcutFileEdges(shortcuts, noCommon) == std::vector<bool>({false, false, false, true, false, false}));

    const fs::path root = argv[1];
    const auto project = root / "project space";
    const auto build = project / "build-macos";
    const auto dep = build / "CMakeFiles/App.dir/src/main.cpp.o.d";
    const auto main = project / "src/main.cpp";
    const auto model = project / "src/Model.h";
    const auto modelCpp = project / "src/Model.cpp";
    const auto conditional = project / "src/Conditional.hpp";
    const auto shared = project / "src/space name.h";
    const auto core = root / "framework/core/include/TrussC.h";
    const auto addon = root / "framework/addons/tcxOsc/src/tcxOsc.h";
    const auto sdk = root / "SDK/stdio.h";
    put(main, R"cpp(
// #include "Missing.h"
/* start
#include "Missing.h"
*/
const char* a = "#include <Missing.h>";
const char* b = R"raw(
#include "Missing.h"
)raw";
char c = '\'';
# include /*comment*/ "Model.h"
#include \
"space name.h"
#if FEATURE
# include "Conditional.hpp"
#elif OTHER
#include "Model.h"
#else
#include "Conditional.hpp"
#endif
#include MACRO_HEADER
#include <TrussC.h>
#include <tcxOsc.h>
#include <stdio.h>
)cpp");
    put(model, "#pragma once\n#include <TrussC.h>\n");
    put(modelCpp, "#include \"Model.h\"\n");
    put(conditional, "");
    put(shared, "");
    put(core, "");
    put(addon, "");
    put(sdk, "");
    assert(buildIncludeGraph(project, build, "App").status == IncludeGraph::Status::notBuilt);
    put(build / ".ninja_deps", "");
    assert(buildIncludeGraph(project, build, "App").status == IncludeGraph::Status::unsupported);
    const auto extra = project / "other/Extra.cpp";
    put(extra, "#include \"../src/Model.h\"\n");
    std::string dependencies = "obj: " + escaped(main) + " \\\n " + escaped(model) + " " + escaped(modelCpp) + " " + escaped(conditional) + " \\\n " + escaped(shared) + " " + escaped(core) + " " + escaped(addon) + " " + escaped(sdk) + " " + escaped(extra) + "\n";
    put(dep, dependencies);
    auto graph = buildIncludeGraph(project, "build-macos", "App");
    assert(graph.status == IncludeGraph::Status::ok && !graph.possiblyStale);
    assert(graph.unresolvedIncludes == 1);
    assert(graph.boxes.size() == 7);
    const auto& merged = graph.boxes[box(graph, "Model")];
    assert(merged.hasHeader && merged.hasSource && merged.relPath == "src/Model.h");
    assert(graph.boxes[box(graph, "TrussC")].framework);
    assert(graph.boxes[box(graph, "tcxOsc")].framework);
    assert(edge(graph, "main", "Model", false));
    assert(edge(graph, "main", "space name", false));
    assert(edge(graph, "main", "Conditional", true));
    assert(edge(graph, "main", "TrussC", false));
    assert(edge(graph, "main", "tcxOsc", false));
    assert(edge(graph, "Extra", "Model", false));
    for (const auto& e : graph.edges) assert(e.from != e.to);
    fs::last_write_time(main, fs::last_write_time(dep) + std::chrono::seconds(5));
    assert(buildIncludeGraph(project, build, "App").possiblyStale);
    fs::last_write_time(main, fs::last_write_time(dep) - std::chrono::seconds(5));
    put(project / "src/New.cpp", "");
    assert(buildIncludeGraph(project, build, "App").possiblyStale);
    fs::remove(project / "src/New.cpp");
    put(project / "other/New.cpp", "");
    assert(buildIncludeGraph(project, build, "App").possiblyStale);
    fs::remove(project / "other/New.cpp");
    const auto example = root / "framework/addons/tcxOsc/example";
    put(example / "src/main.cpp", "");
    // Depfile paths are relative to the build directory, not the depfile itself.
    put(example / "build/CMakeFiles/Example.dir/main.cpp.o.d", "obj: ../src/main.cpp\n");
    const auto exampleGraph = buildIncludeGraph(example, "build", "Example");
    assert(exampleGraph.boxes.size() == 1 && !exampleGraph.boxes[0].framework && !exampleGraph.possiblyStale);
    IncludeGraphMonitor cache;
    cache.filesVisible(true, project, build, "App");
    auto wait = [&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (cache.snapshot().loading) {
            assert(std::chrono::steady_clock::now() < deadline);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    };
    wait();
    assert(cache.snapshot().graph.boxes.size() == 7);
    const auto revision = cache.snapshot().revision;
    cache.filesVisible(true, project, build, "App");
    assert(cache.snapshot().revision == revision);
    cache.filesVisible(false, project, build, "App");
    cache.filesVisible(true, project, build, "App");
    wait();
    assert(cache.snapshot().revision > revision);
    cache.buildFinished(root / "other project", "build-linux", "Other");
    wait();
    assert(cache.snapshot().projectDir == root / "other project");
    assert(cache.snapshot().graph.status == IncludeGraph::Status::notBuilt);

    std::vector<Size> sizes = {{100, 28, "root"}, {72, 30, "B"}, {130, 28, "A"}, {90, 40, "leaf"}};
    std::vector<std::pair<int,int>> edges = {{0,1},{0,2},{1,3},{2,3},{3,0}};
    const auto layout = layoutLayered(sizes, edges, 44, 12);
    assert(layout.reversed == std::vector<int>{4});
    assert(layout.boxes[0].y == 0 && layout.boxes[3].y > layout.boxes[1].y);
    assert(layout.boxes[2].x < layout.boxes[1].x);
    auto check = [&](const GraphLayout& result) {
        for (size_t i = 0; i < result.boxes.size(); ++i) {
            const auto& a = result.boxes[i];
            assert(a.x >= 0 && a.y >= 0 && std::isfinite(a.x) && std::isfinite(a.y));
            assert(a.x + a.w <= result.size.w + .001f && a.y + a.h <= result.size.h + .001f);
            for (size_t j = 0; j < i; ++j) {
                const auto& b = result.boxes[j];
                assert(a.x >= b.x + b.w || b.x >= a.x + a.w || a.y >= b.y + b.h || b.y >= a.y + a.h);
                if (a.y == b.y) assert(a.x >= b.x + b.w + 12 || b.x >= a.x + a.w + 12);
            }
        }
    };
    check(layout);
    const auto again = layoutLayered(sizes, edges, 44, 12);
    assert(layout.size.w == again.size.w && layout.reversed == again.reversed);
    for (size_t i = 0; i < sizes.size(); ++i) {
        assert(layout.boxes[i].x == again.boxes[i].x && layout.boxes[i].y == again.boxes[i].y);
    }
    assert(layoutLayered({}, {}, 44, 12).boxes.empty());
    assert(layoutLayered({{10,20,"single"}}, {{0,0},{-1,5}}, 44, 12).reversed == std::vector<int>{0});
    sizes.clear();
    edges.clear();
    std::mt19937 random(7);
    for (int i = 0; i < 150; ++i) sizes.push_back({float(72 + random() % 108), 28, std::to_string(i)});
    for (int i = 0; i < 300; ++i) edges.emplace_back(random() % 150, random() % 150);
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i) check(layoutLayered(sizes, edges, 44, 12));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 100;
    std::cout << "150 nodes / 300 edges: " << ms << " ms per layout (including overlap checks)\n";
    assert(ms < 10);
}
''', encoding="utf-8")
            driver = Path(temporary) / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-O2", "-pthread",
                            "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "core/include"),
                            "-I", str(ROOT / "tools/src"), str(source),
                            *[str(ROOT / ("tools/src/" + name + ".cpp")) for name in
                              ("ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout")],
                            "-o", str(driver)], check=True)
            subprocess.run([str(driver), str(Path(temporary) / "fixture")], check=True)

    def test_class_worker_without_sockets(self):
        # Replace only transport; run the production worker and locking unchanged.
        monitor = (ROOT / "tools/src/RunMonitor.cpp").read_text(encoding="utf-8")
        start = monitor.index("Json RunMonitor::call(")
        end = monitor.index("void RunMonitor::profileAction", start)
        monitor = monitor[:start] + r'''
Json structureTestReply(const char*, const Json&, bool*);
Json RunMonitor::call(const char* name, const Json& arguments, bool* toolError) {
    return structureTestReply(name, arguments, toolError);
}
''' + monitor[end:]
        with tempfile.TemporaryDirectory(prefix="structure-worker-") as temporary:
            patched = Path(temporary) / "RunMonitor.cpp"
            patched.write_text(monitor, encoding="utf-8")
            source = Path(temporary) / "test.cpp"
            source.write_text(r'''
#include "RunMonitor.h"
#include <cassert>
#include <chrono>
#include <functional>
using namespace projectOps;
using Json = nlohmann::json;
std::atomic<int> calls{0}, healthPid{456};
std::atomic<bool> reject{false};
std::thread::id mainThread;
namespace projectOps {
Json structureTestReply(const char* name, const Json& args, bool* toolError) {
    assert(std::this_thread::get_id() != mainThread);
    if (toolError) *toolError = false;
    if (std::string(name) == "tc_get_health") return {{"pid", healthPid.load()}, {"rssBytes", 1024}, {"fps", 60}};
    if (std::string(name) == "tc_get_status") return {{"values", Json::array()}};
    assert(std::string(name) == "tc_get_node_tree");
    assert(args.at("depth") == 0 && args.at("includeClasses") == true);
    ++calls;
    if (reject) {
        *toolError = true;
        return {};
    }
    return {{"classes", Json::array({{{"type", "User"}, {"instances", 3}, {"bases", Json::array()}, {"inheritanceAvailable", true}}})}};
}
}
void until(const std::function<bool()>& condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
    while (!condition()) {
        assert(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
int main() {
    mainThread = std::this_thread::get_id();
    RunMonitor monitor;
    monitor.structureVisible(true);
    monitor.start(123, 1, "test");
    until([&] { return monitor.snapshot().state == MonitorSnapshot::State::Unavailable; });
    assert(calls == 0);
    monitor.structureVisible(false);
    healthPid = 123;
    until([&] { return monitor.snapshot().state == MonitorSnapshot::State::Connected; });
    assert(calls == 0);
    monitor.structureVisible(true);
    until([&] { return monitor.snapshot().classGraphRevision == 1; });
    assert(monitor.snapshot().classGraphLive && monitor.snapshot().classGraph.nodes[0].instances == 3);
    const auto first = std::chrono::steady_clock::now();
    until([&] { return monitor.snapshot().classGraphRevision == 2; });
    const auto elapsed = std::chrono::steady_clock::now() - first;
    assert(elapsed >= std::chrono::milliseconds(2800) && elapsed < std::chrono::milliseconds(4500));
    monitor.structureVisible(false);
    const int hidden = calls;
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    assert(calls == hidden);
    const auto reopened = std::chrono::steady_clock::now();
    monitor.structureVisible(true);
    until([&] { return monitor.snapshot().classGraphRevision == 3; });
    assert(std::chrono::steady_clock::now() - reopened < std::chrono::milliseconds(500));
    monitor.finish();
    assert(!monitor.snapshot().classGraphLive && monitor.snapshot().classGraph.nodes.size() == 1);
    reject = true;
    RunMonitor old;
    old.structureVisible(true);
    old.start(123, 1, "test");
    until([&] { return old.snapshot().classGraphUnsupported; });
    assert(!old.snapshot().classGraphLive);
    const int unsupported = calls;
    old.structureVisible(false);
    old.structureVisible(true);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    assert(calls == unsupported);
    old.finish();
}
''', encoding="utf-8")
            driver = Path(temporary) / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-O2", "-pthread",
                            "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "core/include"),
                            "-I", str(ROOT / "tools/src"), str(source), str(patched),
                            *[str(ROOT / ("tools/src/" + name + ".cpp")) for name in
                              ("RunProfile", "ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout")],
                            "-o", str(driver)], check=True)
            subprocess.run([str(driver)], check=True)
