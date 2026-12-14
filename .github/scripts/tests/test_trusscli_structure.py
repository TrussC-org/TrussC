"""Headless structure graph adapters, background cache and layered layout."""
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class StructureTest(unittest.TestCase):
    @unittest.skipIf(shutil.which(os.environ.get("CXX", "c++")) is None, "builds its driver with a GCC/Clang-style c++")
    def test_graphs(self):
        pane = (ROOT / "tools/trusscli/src/hub/StructurePane.cpp").read_text(encoding="utf-8")
        self.assertNotIn("parseClassGraph(", pane)
        self.assertNotIn("structureOverview(", pane)
        self.assertNotIn("incomingContains", pane)
        self.assertNotIn("std::to_string(edge.count)", pane)
        self.assertNotIn("graph.contains.begin()", pane)
        self.assertNotIn("treeKey", (ROOT / "tools/trusscli/src/StructureOverview.cpp").read_text(encoding="utf-8"))
        with tempfile.TemporaryDirectory(prefix="structure-") as temporary:
            source = Path(temporary) / "test.cpp"
            source.write_text(r'''
#include "hub/LifecycleStrip.h"
#include "hub/StructurePane.h"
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
#include <set>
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
    // Nodes default resolves once from live data, then stays stable for this Hub session.
    gui2::StructurePaneState noData;
    MonitorSnapshot initial;
    noData.updateClassLinksDefault(nullptr);
    noData.updateClassLinksDefault(&initial);
    assert(noData.classLinks == 0 && !noData.classLinksDefaultDecided);
    initial.classGraph.contains.push_back({}); // Retained graph alone is not live data.
    noData.updateClassLinksDefault(&initial);
    assert(noData.classLinks == 0 && !noData.classLinksDefaultDecided);
    initial.classGraphLive = true;
    noData.updateClassLinksDefault(&initial);
    assert(noData.classLinks == 1 && noData.classLinksDefaultDecided);
    initial.classGraphLive = false;
    initial.classGraph.contains.clear();
    noData.updateClassLinksDefault(&initial);
    assert(noData.classLinks == 1); // Disconnect/poll changes cannot flicker the default.
    initial.classGraphLive = true;
    gui2::StructurePaneState liveWithoutContains;
    liveWithoutContains.updateClassLinksDefault(&initial);
    assert(liveWithoutContains.classLinks == 0 && liveWithoutContains.classLinksDefaultDecided);
    initial.classGraph.contains.push_back({});
    liveWithoutContains.updateClassLinksDefault(&initial);
    assert(liveWithoutContains.classLinks == 0); // First live graph decided it.
    for (int links : {0, 1}) {
        gui2::StructurePaneState picked;
        picked.pickClassLinks(links); // Includes clicking the already-selected Inheritance.
        picked.updateClassLinksDefault(&initial);
        assert(picked.classLinks == links && picked.classLinksUserPicked);
        picked.updateClassLinksDefault(nullptr); // New run, waiting for data.
        picked.updateClassLinksDefault(&initial);
        assert(picked.classLinks == links);
    }
    noData.pickClassLinks(0);
    noData.updateClassLinksDefault(&initial);
    assert(noData.classLinks == 0); // Manual override after the default also wins.

    // The same gate hides declarations and tooltip phases without moving boxes.
    ProfileView profile;
    assert(!gui2::lifecycleHasSamples(profile)); // profiler never started
    profile.running = true;
    profile.samples = 100; // unrelated (e.g. idle) samples do not reveal phases
    profile.classes.resize(1);
    profile.classes[0].byPhase[phaseIdle] = 100;
    profile.classes[0].byPhase[phaseDraw] = 0;
    assert(!gui2::lifecycleHasSamples(profile));
    profile.classes[0].byPhase[phaseDraw] = 1;
    assert(gui2::lifecycleHasSamples(profile)); // older app fallback
    profile.hasLifecycleStacks = true;
    assert(!gui2::lifecycleHasSamples(profile)); // empty opt-in data wins over fallback
    profile.lifecycleStacks.resize(1);
    assert(!gui2::lifecycleHasSamples(profile)); // started, no phase samples yet
    for (size_t slot = 0; slot < lifecycleCount; ++slot) {
        profile.lifecycleStacks[0].byPhase[slot] = 1;
        assert(gui2::lifecycleHasSamples(profile)); // any phase, including Audio/Threads
        profile.lifecycleStacks[0].byPhase[slot] = 0;
    }

    // Tiny shares remain visible; full opacity uses width, independent of declarations.
    assert(gui2::lifecycleFillWidth(0, 12, 1) == 0);
    assert(gui2::lifecycleFillWidth(.001, 12, 1) == 2);
    assert(gui2::lifecycleFillWidth(.5, 12, 1) == 6);
    assert(gui2::lifecycleFillWidth(1, 12, 1) == 12);
    assert(gui2::lifecycleFillWidth(.001, 24, 2) == 4);
    assert(gui2::lifecycleDeclarationAlpha(true, false, false) == .30f);
    assert(gui2::lifecycleDeclarationAlpha(true, false, true) == .35f);
    assert(gui2::lifecycleDeclarationAlpha(false, false, false) == 0);
    assert(gui2::lifecycleDeclarationAlpha(true, true, false) == 0);

    assert(argc == 2);
    const fs::path classProject = fs::path(argv[1]) / "class-files";
    put(classProject / "src/A.h", "class A : public B {}; struct C final {}; class D; friend class E; // class Commented {};\nconst char* s = \"class Literal {};\";\ntemplate<class T> class [[nodiscard]] alignas(8) Template {};\n");
    put(classProject / "src/A.cpp", "");
    put(classProject / "other/A.hpp", "class A {};\n");
    put(classProject / "build/Hidden.h", "class BuildOnly {};\n");
    put(classProject / "addons/Hidden.h", "class AddonOnly {};\n");
    put(classProject / "src/Lifecycle.h", R"src(
class Lifecycle {
    void setup() override;
    void update() override;
    void draw() override;
    void mousePressed(int, int, int) override;
    void keyPressed(int) override;
    void audioOut(float*, int, int) override;
    std::thread worker;
};
class Empty {
    // void update() override; listen(event); std::thread fake;
    /* void setup(); void draw(); void mousePressed(); void audioOut(); */
    const char* text = "listen(event); std::thread fake; void update();";
    const char* raw = R"q(void draw(); listen(event);)q";
    class Nested { void draw(); };
    class OtherNested { void setup(); };
};
struct Listening { void work() { listen(event, callback); } };
struct InputNode { bool onMousePress(Vec2, int) override; bool onKeyPress(int) override; };
class Worker : public Thread { void threadedFunction() override; };
class DefinedInCpp {};
class EscapedComment {
    // continued comment \
    void draw(); std::thread fake;
};
)src");
    put(classProject / "src/Elsewhere.cpp", R"src(
void DefinedInCpp::update() { }
void DefinedInCpp::work() { listen(event, callback); std::thread job([] {}); }
// void Empty::update() {}
const char* fake = "void Empty::draw() {}";
struct CppOnly { void draw() {} };
)src");
    ClassLifecycle lifecycle;
    const auto foundClasses = classFiles(classProject, &lifecycle);
    for (const auto& slot : lifecycle.at("Lifecycle")) assert(slot == std::vector<std::string>{"src/Lifecycle.h"});
    for (const auto& slot : lifecycle.at("Empty")) assert(slot.empty());
    for (const auto& slot : lifecycle.at("EscapedComment")) assert(slot.empty());
    assert(lifecycle.at("Listening")[lifecycleEvents].size() == 1);
    assert(lifecycle.at("InputNode")[lifecycleEvents].size() == 1);
    assert(lifecycle.at("Worker")[lifecycleThreads] == std::vector<std::string>{"src/Lifecycle.h"});
    assert(lifecycle.at("DefinedInCpp")[lifecycleUpdate] == std::vector<std::string>{"src/Elsewhere.cpp"});
    assert(lifecycle.at("DefinedInCpp")[lifecycleEvents].size() == 1);
    assert(lifecycle.at("DefinedInCpp")[lifecycleThreads].size() == 1);
    assert(lifecycle.at("CppOnly")[lifecycleDraw].size() == 1);
    assert(foundClasses.at("DefinedInCpp").back() == "src/Elsewhere.cpp");
    assert((foundClasses.at("A") == std::vector<std::string>{"other/A.hpp", "src/A.h", "src/A.cpp"}));
    assert((foundClasses.at("C") == std::vector<std::string>{"src/A.h", "src/A.cpp"}));
    assert(foundClasses.count("Template"));
    for (const auto* name : {"D", "E", "Commented", "Literal", "T", "BuildOnly", "AddonOnly"}) assert(!foundClasses.count(name));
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
    reply["classes"][0]["inheritanceAvailable"] = false;
    classes = parseClassGraph(reply);
    assert(!classes.inheritanceAvailable && classes.edges.empty() && classes.nodes.size() == 4);
    classes = parseClassGraph(Json::parse(R"({"classes":[null,7,{}, {"type":5}, {"type":"User","instances":"bad","bases":false}]})"));
    assert(classes.nodes.size() == 1 && classes.nodes[0].instances == -1 && !classes.inheritanceAvailable);
    assert(parseClassGraph(Json()).nodes.empty());
    assert(parseClassGraph(Json::array()).nodes.empty());
    assert(parseClassGraph(Json{{"classes", false}}).nodes.empty());

    // Helper-created nesting is represented by the runtime tree regardless of source syntax.
    Json live = {{"classes", Json::array()}};
    for (const auto* name : {"Scene", "Panel", "Button", "trussc::Node", "trussc::WindowNode", "tc::ViewNode", "tcx::Bridge"})
        live["classes"].push_back({{"type", name}, {"instances", 1}, {"bases", Json::array()}, {"inheritanceAvailable", true}});
    auto node = [](const char* type, Json children = Json::array()) {
        return Json{{"type", type}, {"children", children}};
    };
    live["tree"] = node("Scene", Json::array({
        node("trussc::WindowNode", Json::array({node("tc::ViewNode", Json::array({
            node("Panel", Json::array({node("Button"), node("Button")})), node("Panel"), node("Panel")
        }))})), node("tcx::Bridge", Json::array({node("Panel")}))
    }));
    auto containment = parseClassGraph(live);
    assert(containment.contains.size() == 2);
    for (const auto& e : containment.contains) {
        const auto& from = containment.nodes[e.from].type;
        const auto& to = containment.nodes[e.to].type;
        if (from == "Scene") {
            assert(to == "Panel" && e.count == 4);
            assert(e.tooltip == "Scene → WindowNode → ViewNode → Panel ×3\nScene → tcx::Bridge → Panel ×1");
        } else {
            assert(from == "Panel" && to == "Button" && e.count == 2);
            assert(e.tooltip == "Panel → Button ×2");
        }
    }
    assert(parseClassGraph(live, {true}).contains.size() == 2);
    live["tree"] = node("Scene", Json::array({node("Panel")}));
    containment = parseClassGraph(live);
    assert(containment.contains.size() == 1 && containment.contains[0].count == 1);
    assert(containment.contains[0].tooltip == "Scene → Panel ×1");
    live["tree"] = node("trussc::Node", Json::array({
        node("Scene", Json::array({node("Panel")})),
        node("Scene", Json::array({node("Panel")})), node("Button")
    }));
    containment = parseClassGraph(live);
    assert(containment.contains.size() == 1 && containment.contains[0].count == 2);
    assert(containment.contains[0].tooltip == "Scene → Panel ×2");
    live["tree"] = node("Scene", Json::array({node("Scene")}));
    containment = parseClassGraph(live);
    assert(containment.contains.size() == 1 && containment.contains[0].from == containment.contains[0].to);
    live.erase("tree");
    assert(parseClassGraph(live).contains.empty());

    assert(sharedAreaThreshold(0) == 3 && sharedAreaThreshold(10) == 3);
    assert(sharedAreaThreshold(11) == 4 && sharedAreaThreshold(20) == 6);
    for (const auto* ext : {"glsl", "vert", "frag", "metal", "hlsl", "wgsl"}) {
        FileBox shader{"shader", std::string("src/shader.") + ext};
        shader.hasHeader = true;
        assert(fileBoxBadge(shader) == ext);
    }
    IncludeGraph entries;
    for (const auto* name : {"main", "header", "leaf", "unused", "unusedLeaf"}) entries.boxes.push_back({name, name});
    entries.boxes[0].entry = true;
    entries.edges = {{0, 1}, {1, 2}, {3, 4}, {3, 1}};
    const auto entryOwnership = fileOwnership(entries, {});
    assert(entryOwnership.unreached == std::vector<bool>({false, false, false, true, true}));
    assert(entryOwnership.spine[0] && entryOwnership.spine[1] && entryOwnership.spine[2]);
    assert(entryOwnership.frame[3] == -1 && entryOwnership.frame[4] == -1);
    assert(!entryOwnership.spine[3] && !entryOwnership.spine[4]);
    assert(entryOwnership.frames.empty());
    const auto entryLayout = layoutFileAreas(std::vector<Size>(5, {100, 28, ""}), {{0, 1}, {1, 2}, {3, 4}}, entryOwnership, {}, {});
    assert(entryLayout.graph.boxes[3].w == 0 && entryLayout.graph.boxes[4].w == 0);
    entries.boxes[0].entry = false;
    assert(fileOwnership(entries, {}).unreached == std::vector<bool>(5, false));
    entries.boxes[0].entry = true;
    entries.boxes[3].entry = true;
    assert(fileOwnership(entries, {}).unreached == std::vector<bool>(5, false));

    IncludeGraph linked;
    for (const auto* name : {"main", "Hub", "Ops", "main2", "Buttons", "Unused", "orphan", "framework"})
        linked.boxes.push_back({name, name});
    linked.boxes[0].entry = true;
    for (int node : {0, 3, 6}) linked.boxes[node].hasSource = true;
    for (int node : {1, 2, 4, 5, 7}) linked.boxes[node].hasHeader = true;
    linked.boxes[7].framework = true;
    linked.edges = {{0, 1}, {0, 2}, {3, 1}, {3, 2}, {3, 4}, {6, 7}};
    const auto linkedOwnership = fileOwnership(linked, {});
    assert(linkedOwnership.unreached == std::vector<bool>({false, false, false, false, false, true, true, true}));
    const auto& linkedFrame = linkedOwnership.frames[linkedOwnership.frame[3]];
    assert(linkedFrame.owner == 3 && linkedFrame.parent == -1); // Hub and Ops meet at the main spine.
    assert(linked.edges.size() == 6 && !edge(linked, "Hub", "main2", false));
    auto commonHeaders = std::vector<bool>(8, false);
    commonHeaders[1] = commonHeaders[2] = commonHeaders[4] = true;
    assert(fileOwnership(linked, commonHeaders).unreached[3]);
    linked.edges.push_back({5, 3}); // A real includer prevents synthetic ownership parents.
    assert(fileOwnership(linked, {}).unreached[3]);

    // An unused class (own header included by nobody) that includes a shared header is not
    // adopted into that header's area; a same-name implementation still joins its header.
    IncludeGraph leftovers;
    for (const auto* name : {"main", "App", "Common", "Listener", "Foo", "Foo"})
        leftovers.boxes.push_back({name, name});
    leftovers.boxes[0].entry = true;
    leftovers.boxes[0].hasSource = true;
    for (int node : {1, 2, 3, 4}) leftovers.boxes[node].hasHeader = true;
    leftovers.boxes[3].hasSource = true; // Listener.h + Listener.cpp, merged
    leftovers.boxes[5].hasSource = true; // Foo.cpp in another directory than Foo.h
    leftovers.boxes[5].hasHeader = true;
    leftovers.edges = {{0, 1}, {1, 2}, {1, 4}, {3, 2}, {5, 4}};
    const auto leftoverOwnership = fileOwnership(leftovers, {});
    assert(leftoverOwnership.unreached[3]);
    assert(leftoverOwnership.frame[3] < 0 || leftoverOwnership.frames[leftoverOwnership.frame[3]].owner != 2);
    assert(!leftoverOwnership.unreached[5]);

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

    IncludeGraph crossAreas;
    for (const auto* name : {"main", "tcApp", "A", "B", "C", "a", "b", "c", "shared", "internal", "d", "e"}) {
        crossAreas.boxes.push_back({name, std::string(name) + ".h"});
    }
    crossAreas.edges = {{0, 1}, {1, 2}, {1, 3}, {1, 4}, {2, 5}, {3, 6}, {4, 7},
        {5, 8}, {6, 8}, {7, 8}, {2, 10}, {2, 11}, {5, 9}, {10, 9}, {11, 9}};
    const std::vector<bool> noShelf(crossAreas.boxes.size(), false);
    const auto cross = crossAreaFileBoxes(crossAreas, noShelf);
    assert(cross[8] == std::vector<std::string>({"A", "B", "C"}));
    assert(cross[9].empty()); // Three direct includers, all inside A.
    assert(cross[0].empty() && cross[1].empty()); // Root and spine stay in place.
    assert(cross[2].empty() && cross[3].empty() && cross[4].empty()); // Frame owners stay.
    auto shuffledAreas = crossAreas;
    std::reverse(shuffledAreas.edges.begin(), shuffledAreas.edges.end());
    assert(crossAreaFileBoxes(shuffledAreas, noShelf) == cross);
    crossAreas.edges.erase(crossAreas.edges.begin() + 9);
    assert(crossAreaFileBoxes(crossAreas, noShelf)[8].empty()); // Only two areas.
    crossAreas.edges.push_back({7, 8});
    crossAreas.edges.push_back({8, 7});
    assert(crossAreaFileBoxes(crossAreas, noShelf)[8].empty()); // Cycle members stay.
    crossAreas.edges.pop_back();
    crossAreas.boxes[8].framework = true;
    assert(crossAreaFileBoxes(crossAreas, noShelf)[8].empty()); // Addons stay.
    crossAreas.boxes[8].framework = false;
    auto alreadyCommon = noShelf;
    alreadyCommon[8] = true;
    assert(crossAreaFileBoxes(crossAreas, alreadyCommon)[8].empty());

    auto unreachedShared = crossAreas;
    unreachedShared.boxes[0].entry = true;
    unreachedShared.edges = {{0, 1}, {1, 8}, {2, 8}, {3, 8}, {4, 8}};
    assert(crossAreaFileBoxes(unreachedShared, {})[8].empty());
    // Eleven loose top-level units need four distinct includer units.
    IncludeGraph scaledShared;
    for (int i = 0; i < 11; ++i) scaledShared.boxes.push_back({std::to_string(i), ""});
    scaledShared.edges = {{0, 10}, {1, 10}, {2, 10}};
    assert(crossAreaFileBoxes(scaledShared, {})[10].empty());
    scaledShared.edges.push_back({3, 10});
    assert(crossAreaFileBoxes(scaledShared, {})[10].size() == 4);

    IncludeGraph cycleAreas;
    for (const auto* name : {"root", "A", "B", "C", "shared"}) cycleAreas.boxes.push_back({name, name});
    cycleAreas.edges = {{0, 1}, {0, 2}, {0, 3}, {1, 2}, {2, 3}, {3, 1}, {1, 4}, {2, 4}, {3, 4}};
    assert(crossAreaFileBoxes(cycleAreas, {})[4].empty()); // One top-level cycle unit.
    cycleAreas.boxes.push_back({"D", "D"});
    cycleAreas.boxes.push_back({"E", "E"});
    cycleAreas.edges.insert(cycleAreas.edges.end(), {{0, 5}, {0, 6}, {5, 4}, {6, 4}});
    const auto cycleShared = crossAreaFileBoxes(cycleAreas, {});
    assert(cycleShared[4] == std::vector<std::string>({"A / B / C", "D", "E"}));
    cycleAreas.edges.push_back({5, 4}); // Duplicate and invalid edges do not add units.
    cycleAreas.edges.push_back({-1, 4});
    cycleAreas.edges.push_back({99, 4});
    assert(crossAreaFileBoxes(cycleAreas, {}) == cycleShared);
    assert(crossAreaFileBoxes({}, {}).empty());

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

    IncludeGraph owned;
    owned.boxes = {{"main", ""}, {"tcApp", ""}, {"A", ""}, {"B", ""},
        {"a1", ""}, {"a2", ""}, {"a3", ""}, {"b1", ""}};
    owned.edges = {{0, 1}, {1, 2}, {1, 3}, {2, 4}, {2, 5}, {4, 6}, {3, 7}};
    std::vector<bool> ownedCommon(8, false);
    auto ownership = fileOwnership(owned, ownedCommon);
    assert(ownership.frames.size() == 3);
    assert(ownership.frames[0].owner == 2 && ownership.frames[0].parent == -1);
    assert(ownership.frames[0].members == std::vector<int>({2, 4, 5, 6}));
    assert(ownership.frames[1].owner == 3 && ownership.frames[1].members == std::vector<int>({3, 7}));
    assert(ownership.frames[2].owner == 4 && ownership.frames[2].parent == 0);
    assert(ownership.frames[2].members == std::vector<int>({4, 6}));
    assert(ownership.frame == std::vector<int>({-1, -1, 0, 1, 2, 0, 2, 1}));
    owned.edges.push_back({3, 5, true});
    ownership = fileOwnership(owned, ownedCommon);
    assert(ownership.frame[5] == -1);
    assert(ownership.frames[0].members == std::vector<int>({2, 4, 6}));
    owned.edges.push_back({1, 6});
    assert(fileOwnership(owned, ownedCommon).frame[6] == -1);
    owned.edges.pop_back();
    owned.boxes.push_back({"common", ""});
    ownedCommon.push_back(true);
    owned.edges.push_back({8, 4});
    owned.edges.push_back({4, 8});
    auto withCommon = fileOwnership(owned, ownedCommon);
    assert(withCommon.frame[8] == -1);
    for (size_t i = 0; i < ownership.frame.size(); ++i) assert(withCommon.frame[i] == ownership.frame[i]);
    ownership = withCommon;
    owned.edges.push_back({6, 4});
    assert(fileOwnership(owned, ownedCommon).frame == ownership.frame);
    owned.boxes.push_back({"a4", ""});
    ownedCommon.push_back(false);
    owned.edges.push_back({6, 9});
    ownership = fileOwnership(owned, ownedCommon);
    assert(ownership.frames.size() == 3 && ownership.frame[9] == ownership.frame[6]);
    std::reverse(owned.edges.begin(), owned.edges.end());
    assert(fileOwnership(owned, ownedCommon).frame == ownership.frame);
    IncludeGraph diamond;
    diamond.boxes = {{"root", ""}, {"A", ""}, {"B", ""}, {"x", ""}, {"y", ""}, {"z", ""}};
    diamond.edges = {{0, 1}, {0, 2}, {1, 3}, {1, 4}, {3, 5}, {4, 5}};
    const auto diamondOwnership = fileOwnership(diamond, {});
    assert(diamondOwnership.frames.size() == 1);
    assert(diamondOwnership.frames[0].members == std::vector<int>({1, 3, 4, 5}));
    IncludeGraph disconnected;
    disconnected.boxes = {{"A", ""}, {"a", ""}, {"B", ""}, {"b", ""}, {"cycle1", ""}, {"cycle2", ""}};
    disconnected.edges = {{0, 1}, {2, 3}, {4, 5}, {5, 4}};
    const auto disconnectedOwnership = fileOwnership(disconnected, {});
    assert(disconnectedOwnership.frames.size() == 2);
    assert(disconnectedOwnership.frame[4] == -1 && disconnectedOwnership.frame[5] == -1);
    assert(fileOwnership({}, {}).frames.empty());

    std::vector<Size> areaSizes;
    std::vector<std::pair<int, int>> areaEdges;
    for (const auto& file : owned.boxes) areaSizes.push_back({100, 28, file.name});
    for (const auto& include : owned.edges) areaEdges.emplace_back(include.from, include.to);
    auto overlaps = [](const GraphRect& a, const GraphRect& b) {
        return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
    };
    auto contains = [](const GraphRect& a, const GraphRect& b) {
        return b.x >= a.x + 10 && b.y >= a.y + 10 && b.x + b.w <= a.x + a.w - 10 + .001f && b.y + b.h <= a.y + a.h - 10 + .001f;
    };
    auto checkAreas = [&](const FileAreaLayout& areas) {
        for (size_t i = 0; i < areas.frames.size(); ++i) {
            if (!areas.frameVisible[i]) continue;
            const auto& frame = ownership.frames[i];
            const auto& rect = areas.frames[i];
            if (frame.parent >= 0) assert(contains(areas.frames[frame.parent], rect));
            for (int member : frame.members) {
                if (areas.representative[member] == member) assert(contains(rect, areas.graph.boxes[member]));
            }
            for (size_t j = 0; j < areas.graph.boxes.size(); ++j) {
                if (ownedCommon[j] || areas.representative[j] != static_cast<int>(j)) continue;
                if (std::find(frame.members.begin(), frame.members.end(), j) == frame.members.end()) assert(!overlaps(rect, areas.graph.boxes[j]));
            }
            for (size_t j = 0; j < i; ++j) {
                if (!areas.frameVisible[j] || frame.parent == static_cast<int>(j) || ownership.frames[j].parent == static_cast<int>(i)) continue;
                assert(!overlaps(rect, areas.frames[j]));
            }
            for (int member : frame.members) {
                if (areas.representative[member] == member) assert(areas.graph.boxes[frame.owner].y <= areas.graph.boxes[member].y);
            }
        }
        for (size_t i = 0; i < areaSizes.size(); ++i) {
            if (ownedCommon[i] || areas.representative[i] != static_cast<int>(i)) continue;
            for (size_t j = 0; j < i; ++j) {
                if (!ownedCommon[j] && areas.representative[j] == static_cast<int>(j)) assert(!overlaps(areas.graph.boxes[i], areas.graph.boxes[j]));
            }
        }
    };
    const auto areas = layoutFileAreas(areaSizes, areaEdges, ownership, ownedCommon, {});
    checkAreas(areas);
    const auto areasAgain = layoutFileAreas(areaSizes, areaEdges, ownership, ownedCommon, {});
    auto equalRect = [](const GraphRect& a, const GraphRect& b) {
        return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
    };
    for (size_t i = 0; i < areas.frames.size(); ++i) assert(equalRect(areas.frames[i], areasAgain.frames[i]));
    for (size_t i = 0; i < areas.graph.boxes.size(); ++i) assert(equalRect(areas.graph.boxes[i], areasAgain.graph.boxes[i]));
    const std::vector<Size> cycleSizes = {{100, 28, "parent"}, {100, 28, "C"},
        {100, 28, "A"}, {100, 28, "B"}, {100, 28, "child"}};
    const std::vector<std::pair<int, int>> cycleEdges = {{0, 1}, {1, 2}, {2, 3}, {3, 1}, {2, 4}};
    FileOwnership cycleOwnership;
    cycleOwnership.frame.assign(5, -1);
    auto checkCycle = [&](const FileAreaLayout& cycleLayout) {
        assert(cycleLayout.cycles.size() == 1);
        const auto& boxes = cycleLayout.graph.boxes;
        const auto& rect = cycleLayout.cycles[0].rect;
        assert(boxes[1].y == boxes[2].y && boxes[2].y == boxes[3].y);
        assert(boxes[0].y + boxes[0].h < rect.y);
        assert(boxes[4].y > rect.y + rect.h);
        assert(boxes[2].x < boxes[3].x && boxes[3].x < boxes[1].x);
        for (int node : {1, 2, 3}) {
            assert(boxes[node].x >= rect.x + 8 && boxes[node].y == rect.y + 24);
            assert(boxes[node].x + boxes[node].w <= rect.x + rect.w - 8);
        }
    };
    const auto sourceCycle = layoutFileAreas(cycleSizes, cycleEdges, cycleOwnership, {}, {});
    assert(sourceCycle.cycles.size() == 1 && !sourceCycle.cycles[0].headerCycle);
    const auto headerCycle = layoutFileAreas(cycleSizes, cycleEdges, cycleOwnership, {}, {}, 14, cycleEdges);
    assert(headerCycle.cycles.size() == 1 && headerCycle.cycles[0].headerCycle);
    auto partialHeaders = cycleEdges;
    partialHeaders.erase(std::remove(partialHeaders.begin(), partialHeaders.end(), std::make_pair(3, 1)), partialHeaders.end());
    assert(!layoutFileAreas(cycleSizes, cycleEdges, cycleOwnership, {}, {}, 14, partialHeaders).cycles[0].headerCycle);
    checkCycle(layoutFileAreas(cycleSizes, cycleEdges, cycleOwnership, {}, {}));
    cycleOwnership.frame.assign(5, 0);
    cycleOwnership.frames = {{0, -1, {0, 1, 2, 3, 4}}};
    const auto innerCycle = layoutFileAreas(cycleSizes, cycleEdges, cycleOwnership, {}, {});
    checkCycle(innerCycle);
    assert(contains(innerCycle.frames[0], innerCycle.cycles[0].rect));
    // Moving a frame also moves its enclosed cycle and arc endpoints.
    const std::vector<Size> nestedCycleSizes = {{100, 28, "root"}, {100, 28, "owner"},
        {100, 28, "A"}, {100, 28, "B"}, {100, 28, "C"}, {100, 28, "leaf"}};
    const std::vector<std::pair<int, int>> nestedCycleEdges = {{0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 2}, {4, 5}};
    FileOwnership nestedCycleOwnership;
    nestedCycleOwnership.frame = {-1, 0, 0, 0, 0, 0};
    nestedCycleOwnership.frames = {{1, -1, {1, 2, 3, 4, 5}}};
    const auto nestedCycle = layoutFileAreas(nestedCycleSizes, nestedCycleEdges, nestedCycleOwnership, {}, {});
    assert(nestedCycle.cycles.size() == 1);
    assert(contains(nestedCycle.frames[0], nestedCycle.cycles[0].rect));
    for (const auto& unit : nestedCycle.cycles[0].units) {
        assert(equalRect(unit.rect, nestedCycle.graph.boxes[unit.members.front()]));
    }
    // A child frame participates in its container's SCC as a single unit.
    cycleOwnership.frame = {-1, 0, -1, -1, 0};
    cycleOwnership.frames = {{1, -1, {1, 4}}};
    const auto framedCycle = layoutFileAreas(cycleSizes, cycleEdges, cycleOwnership, {}, {});
    assert(framedCycle.cycles.size() == 1 && framedCycle.frameVisible[0]);
    const auto& groupRect = framedCycle.cycles[0].rect;
    const auto& frameRect = framedCycle.frames[0];
    assert(frameRect.x >= groupRect.x + 8 && frameRect.y > groupRect.y + groupRect.h);
    assert(frameRect.x + frameRect.w <= groupRect.x + groupRect.w - 8);
    assert(!contains(groupRect, frameRect));
    assert(framedCycle.graph.boxes[1].y >= groupRect.y && framedCycle.graph.boxes[1].y + 28 <= groupRect.y + groupRect.h);
    assert(!contains(groupRect, framedCycle.graph.boxes[4]));
    std::set<int> actualCycle;
    for (const auto& unit : framedCycle.cycles[0].units) actualCycle.insert(unit.members.begin(), unit.members.end());
    assert(actualCycle == std::set<int>({1, 2, 3}));
    auto checkSameCycle = [&](const FileAreaLayout& other) {
        assert(equalRect(groupRect, other.cycles[0].rect));
        assert(equalRect(frameRect, other.frames[0]));
        for (size_t i = 0; i < cycleSizes.size(); ++i) {
            assert(equalRect(framedCycle.graph.boxes[i], other.graph.boxes[i]));
        }
    };
    auto checkEndpoints = [&](const FileAreaLayout& layout, const std::vector<std::pair<int, int>>& links) {
        for (const auto& edge : links) {
            const int from = layout.representative[edge.first];
            const int to = layout.representative[edge.second];
            if (from == to) continue;
            const auto route = routeFileEdge(layout, from, to);
            const auto& a = layout.graph.boxes[from];
            const auto& b = layout.graph.boxes[to];
            assert(route.ax >= a.x && route.ax <= a.x + a.w && (route.ay == a.y || route.ay == a.y + a.h));
            assert(route.bx >= b.x && route.bx <= b.x + b.w && (route.by == b.y || route.by == b.y + b.h));
        }
    };
    checkEndpoints(framedCycle, cycleEdges);
    checkEndpoints(layoutFileAreas(cycleSizes, cycleEdges, cycleOwnership, {}, {true}), cycleEdges);
    checkEndpoints(innerCycle, cycleEdges);
    checkEndpoints(nestedCycle, nestedCycleEdges);
    checkSameCycle(layoutFileAreas(cycleSizes, cycleEdges, cycleOwnership, {}, {}));
    auto shuffledCycleEdges = cycleEdges;
    std::reverse(shuffledCycleEdges.begin(), shuffledCycleEdges.end());
    checkSameCycle(layoutFileAreas(cycleSizes, shuffledCycleEdges, cycleOwnership, {}, {}));
    // A cycle can contain several members from the same dominated area.
    IncludeGraph spanningCycle;
    for (const auto* name : {"main", "A", "B", "C", "branch", "leaf"}) spanningCycle.boxes.push_back({name, name});
    spanningCycle.boxes[0].entry = true;
    spanningCycle.edges = {{0, 1}, {1, 2}, {2, 3}, {3, 1}, {1, 4}, {2, 5}};
    const auto spanningOwnership = fileOwnership(spanningCycle, {});
    std::vector<std::pair<int, int>> spanningEdges;
    for (const auto& link : spanningCycle.edges) spanningEdges.emplace_back(link.from, link.to);
    const auto spanning = layoutFileAreas(std::vector<Size>(6, {100, 28, ""}), spanningEdges, spanningOwnership, {}, {});
    assert(spanning.cycles.size() == 1);
    const auto& spanningRect = spanning.cycles[0].rect;
    for (int member : {1, 2, 3}) {
        const auto& rect = spanning.graph.boxes[member];
        assert(rect.y >= spanningRect.y && rect.y + rect.h <= spanningRect.y + spanningRect.h);
    }
    assert(!overlaps(spanningRect, spanning.graph.boxes[5]));
    for (size_t frame = 0; frame < spanning.frames.size(); ++frame) if (spanning.frameVisible[frame]) assert(!overlaps(spanningRect, spanning.frames[frame]));
    checkEndpoints(spanning, spanningEdges);
    const auto collapsedSpanning = layoutFileAreas(std::vector<Size>(6, {100, 28, ""}), spanningEdges, spanningOwnership, {}, std::vector<bool>(spanningOwnership.frames.size(), true), 14, spanningEdges);
    assert(collapsedSpanning.cycles.size() == 1 && collapsedSpanning.cycles[0].headerCycle);
    for (int mask = 0; mask < 8; ++mask) {
        std::vector<bool> collapsedAreas = {bool(mask & 1), bool(mask & 2), bool(mask & 4)};
        const auto collapsedLayout = layoutFileAreas(areaSizes, areaEdges, ownership, ownedCommon, collapsedAreas);
        checkAreas(collapsedLayout);
        if (mask & 1) {
            assert(!collapsedLayout.frameVisible[0] && !collapsedLayout.frameVisible[2]);
            for (int member : ownership.frames[0].members) assert(collapsedLayout.representative[member] == 2);
        } else if (mask & 4) {
            assert(collapsedLayout.frameVisible[0] && !collapsedLayout.frameVisible[2]);
            assert(collapsedLayout.representative[6] == 4 && collapsedLayout.representative[9] == 4);
        }
    }
    std::vector<Size> wideSizes = {{100, 28, "root"}};
    std::vector<std::pair<int, int>> wideEdges;
    for (int i = 1; i <= 15; ++i) {
        wideSizes.push_back({100, 28, std::to_string(i)});
        wideEdges.emplace_back(0, i);
    }
    const auto wrapped = layoutLayered(wideSizes, wideEdges, 44, 12, true);
    std::set<float> leafRows;
    for (int i = 1; i <= 15; ++i) leafRows.insert(wrapped.boxes[i].y);
    assert(leafRows.size() == 3);
    for (float row : leafRows) {
        float left = wrapped.size.w;
        float right = 0;
        for (int i = 1; i <= 15; ++i) if (wrapped.boxes[i].y == row) {
            left = std::min(left, wrapped.boxes[i].x);
            right = std::max(right, wrapped.boxes[i].x + wrapped.boxes[i].w);
        }
        assert(right - left <= 600);
    }

    // Both shelves wrap to the original graph width and reserve the caption on every row.
    std::vector<Size> shelfSizes(18, {100, 28, ""});
    shelfSizes[0].h = 40;
    GraphLayout shelves;
    shelves.boxes.resize(shelfSizes.size());
    shelves.size = {580, 100, ""};
    layoutFileShelf(shelves, shelfSizes, {0, 1, 2, 3, 4, 5, 6, 7, 8}, 120, 144, 580);
    assert(shelves.boxes[0].x == 136 && shelves.boxes[4].x == 136);
    assert(shelves.boxes[4].y == 196 && shelves.boxes[8].y == 236);
    assert(shelves.size.w <= 600 && shelves.size.h == 264);
    layoutFileShelf(shelves, shelfSizes, {9, 10, 11, 12, 13, 14, 15, 16, 17}, 100, 308, 800);
    assert(shelves.boxes[15].x == 116 && shelves.boxes[15].y == 348);
    assert(shelves.size.w <= 800 && shelves.size.h == 376);
    const auto shelfHeight = shelves.size.h;
    layoutFileShelf(shelves, shelfSizes, {}, 100, 1000, 600);
    assert(shelves.size.h == shelfHeight);

    const fs::path root = argv[1];
    const auto linkedProject = root / "linked";
    put(linkedProject / "src/main.cpp", "#include \"Hub.h\"\nint main() {}\n");
    put(linkedProject / "src/Hub.h", "void runHub();\n");
    put(linkedProject / "src/main2.cpp", "#include \"Hub.h\"\n#include \"Buttons.h\"\nvoid runHub() {}\n");
    put(linkedProject / "src/Buttons.h", "");
    put(linkedProject / "src/Unused.h", "");
    put(linkedProject / "build/CMakeFiles/App.dir/main.cpp.o.d", "obj: ../src/main.cpp ../src/Hub.h\n");
    const auto linkedFiles = buildIncludeGraph(linkedProject, "build", "App");
    const auto linkedFilesOwnership = fileOwnership(linkedFiles, {});
    assert(!linkedFilesOwnership.unreached[box(linkedFiles, "main2")]);
    assert(!linkedFilesOwnership.unreached[box(linkedFiles, "Buttons")]);
    assert(linkedFilesOwnership.unreached[box(linkedFiles, "Unused")]);
    assert(!edge(linkedFiles, "Hub", "main2", false));

    const auto shaders = root / "shaders";
    std::string shaderMain = "int main() {}\n";
    std::string shaderDeps = "obj: ../src/main.cpp";
    for (const auto* ext : {"glsl", "vert", "frag", "metal", "hlsl", "wgsl"}) {
        const std::string filename = std::string("effect_") + ext + "." + ext;
        put(shaders / "src/shaders" / filename, "");
        put(shaders / "build/shaders" / (filename + ".h"), "");
        shaderMain += "#include \"shaders/" + filename + ".h\"\n";
        shaderDeps += " shaders/" + filename + ".h";
    }
    put(shaders / "src/shaders/develop.glsl", "");
    put(shaders / "src/shaders/develop.glsl.h", "");
    put(shaders / "src/shaders/missing.glsl", "");
    put(shaders / "src/shaders/fallback.glsl", "");
    put(shaders / "src/other/effect_glsl.glsl", ""); // Path suffix wins over duplicate filename.
    shaderMain += "#include \"shaders/develop.glsl.h\"\n#include \"shaders/missing.glsl.h\"\n#include \"fallback.glsl.h\"\n";
    shaderDeps += " ../src/shaders/develop.glsl.h\n";
    put(shaders / "src/main.cpp", shaderMain);
    put(shaders / "build/CMakeFiles/App.dir/main.cpp.o.d", shaderDeps);
    const auto shaderGraph = buildIncludeGraph(shaders, "build", "App");
    assert(shaderGraph.unresolvedIncludes == 0 && shaderGraph.boxes.size() == 11);
    const auto shaderOwnership = fileOwnership(shaderGraph, {});
    for (int node = 0; node < int(shaderGraph.boxes.size()); ++node) {
        const auto& shaderBox = shaderGraph.boxes[node];
        assert(shaderOwnership.unreached[node] == (shaderBox.relPath == "src/other/effect_glsl.glsl"));
        if (shaderBox.relPath == "src/shaders/develop.glsl.h") {
            assert(shaderBox.name == "develop.glsl" && shaderBox.hasHeader);
            assert(fileBoxBadge(shaderBox) == "glsl|h");
        }
        assert(shaderBox.relPath != "src/shaders/develop.glsl");
    }
    // An ambiguous filename remains unresolved, as does an ambiguous path suffix.
    put(shaders / "src/shaders/clash.glsl", "");
    put(shaders / "src/other/clash.glsl", "");
    shaderMain += "#include \"clash.glsl.h\"\n";
    put(shaders / "src/main.cpp", shaderMain);
    assert(buildIncludeGraph(shaders, "build", "App").unresolvedIncludes == 1);
    put(shaders / "src/other/shaders/missing.glsl", "");
    assert(buildIncludeGraph(shaders, "build", "App").unresolvedIncludes == 2);

    const auto merging = root / "merging";
    const auto mergeBuild = merging / "build";
    const std::vector<std::pair<std::string, std::string>> mergeFiles = {
        {"src/main.cpp", "#include \"ProjectOps.h\"\n#include \"../lib/foo/include/x.h\"\nint main() {}\n"},
        {"src/ProjectOps.h", "#include \"Other.h\"\n"},
        {"src/ProjectOps.cpp", "#include \"ProjectOps.h\"\n"},
        {"src/ProjectOpsAction.cpp", "#include \"ProjectOps.h\"\n#include \"Other.h\"\n"},
        {"src/ProjectOpsAddons.cpp", "#include \"ProjectOps.h\"\n"},
        {"src/ProjectOpsMain.cpp", "#include \"ProjectOps.h\"\nint main() {}\n"},
        {"src/ProjectOpsString.cpp", "#include \"ProjectOps.h\"\n// int main()\nconst char* s = R\"(int main() {})\";\n"},
        {"src/Win.cpp", "int WinMain() {}\n"},
        {"src/Other.h", "#include \"ProjectOps.h\"\n"},
        {"src/Unused.cpp", ""},
        {"src/ProjectOpsBuild.h", ""},
        {"src/ProjectOpsBuildMore.cpp", "#include \"ProjectOps.h\"\n#include \"ProjectOpsBuild.h\"\n#include \"../other/ProjectOpsBuild.h\"\n"},
        {"other/ProjectOpsBuild.h", ""},
        {"lib/foo/include/x.h", "#include \"missing-vendor.h\"\n"},
        {"lib/foo/include/y.h", ""},
        {"nested/VENDOR/bar/include/x.h", ""},
        {"lib/direct.h", ""},
        {"src/effect.glsl", ""},
    };
    std::string mergeDeps = "obj:";
    for (const auto& [path, contents] : mergeFiles) {
        put(merging / path, contents);
        mergeDeps += " " + escaped(merging / path);
    }
    put(mergeBuild / "CMakeFiles/App.dir/main.cpp.o.d", mergeDeps + "\n");
    const auto mergedGraph = buildIncludeGraph(merging, mergeBuild, "App");
    assert(mergedGraph.status == IncludeGraph::Status::ok && mergedGraph.unresolvedIncludes == 0);
    const auto& ops = mergedGraph.boxes[box(mergedGraph, "ProjectOps")];
    assert(ops.relPath == "src/ProjectOps.h" && ops.sourceCount == 4 && !ops.entry);
    assert(fileBoxBadge(ops) == "h|4 cpp");
    assert(box(mergedGraph, "ProjectOpsBuildMore") == -1);
    int implementationHeaders = 0;
    for (const auto& node : mergedGraph.boxes) if (node.name == "ProjectOpsBuild") {
        ++implementationHeaders;
        assert(node.sourceCount == (node.relPath == "other/ProjectOpsBuild.h" ? 1 : 0));
    }
    assert(implementationHeaders == 2);
    assert(box(mergedGraph, "ProjectOpsAction") == -1 && box(mergedGraph, "ProjectOpsString") == -1);
    assert(mergedGraph.boxes[box(mergedGraph, "main")].entry);
    assert(mergedGraph.boxes[box(mergedGraph, "ProjectOpsMain")].entry);
    assert(mergedGraph.boxes[box(mergedGraph, "Win")].entry);
    for (const auto* name : {"foo", "bar", "lib"}) {
        const auto& vendor = mergedGraph.boxes[box(mergedGraph, name)];
        assert(vendor.framework && vendor.vendored);
    }
    assert(fileBoxBadge(mergedGraph.boxes[box(mergedGraph, "effect")]) == "glsl");
    for (const auto& link : mergedGraph.edges) {
        if (link.from == box(mergedGraph, "ProjectOps") && link.to == box(mergedGraph, "Other")) assert(link.fromHeader);
    }
    assert(fileOwnership(mergedGraph, {}).unreached[box(mergedGraph, "Unused")]);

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
#if defined(_WIN32)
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
    // An include guard and an app feature flag do not make an include conditional.
    put(extra, "#ifndef EXTRA_H\n#define EXTRA_H\n#if USE_MODEL\n#include \"../src/Model.h\"\n#endif\n#endif\n");
    std::string dependencies = "obj: " + escaped(main) + " \\\n " + escaped(model) + " " + escaped(modelCpp) + " " + escaped(conditional) + " \\\n " + escaped(shared) + " " + escaped(core) + " " + escaped(addon) + " " + escaped(sdk) + " " + escaped(extra) + "\n";
    put(dep, dependencies);
    auto graph = buildIncludeGraph(project, "build-macos", "App");
    assert(graph.status == IncludeGraph::Status::ok && !graph.possiblyStale);
    assert(graph.unresolvedIncludes == 1);
    assert(graph.boxes.size() == 7);
    const auto& merged = graph.boxes[box(graph, "Model")];
    assert(merged.hasHeader && merged.hasSource && merged.sourceCount == 1 && merged.relPath == "src/Model.h");
    assert(fileBoxBadge(merged) == "h|cpp");
    assert(graph.boxes[box(graph, "TrussC")].framework);
    assert(graph.boxes[box(graph, "tcxOsc")].framework);
    assert(edge(graph, "main", "Model", false));
    for (const auto& link : graph.edges) {
        if (link.from == box(graph, "main")) assert(!link.fromHeader);
        if (link.from == box(graph, "Model") && link.to == box(graph, "TrussC")) assert(link.fromHeader);
    }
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
    // Containment depth uses the longest ownership path: Button is below Panel
    // even though Scene also owns Buttons directly. No inheritance edges participate.
    const auto ownershipRows = layoutLayered({{80,28,"tcApp"}, {80,28,"Scene"},
        {80,28,"Panel"}, {80,28,"Button"}, {100,28,"HeavyDraw"}},
        {{0,1},{0,4},{1,2},{1,3},{2,3}}, 44, 44);
    assert(ownershipRows.boxes[0].y == 0);
    assert(ownershipRows.boxes[1].y == ownershipRows.boxes[4].y);
    assert(ownershipRows.boxes[2].y > ownershipRows.boxes[1].y);
    assert(ownershipRows.boxes[3].y > ownershipRows.boxes[2].y);
    // Depth-skipping routes never intersect an intermediate box.
    const std::vector<GraphRect> obstacles{{0,0,120,28}, {0,72,120,28}, {0,144,120,28}};
    const auto detour = routeContainmentPath(obstacles, 0, 2, 0, 1);
    assert(!detour.empty());
    for (size_t i = 1; i < detour.size(); ++i) {
        const auto [ax, ay] = detour[i - 1];
        const auto [bx, by] = detour[i];
        for (size_t k = 0; k < obstacles.size(); ++k) {
            const auto& rect = obstacles[k];
            const float pad = k == 1 ? 5 : 0;
            const GraphRect box{rect.x - pad, rect.y - pad, rect.w + 2 * pad, rect.h + 2 * pad};
            assert(!(ax == bx && ax > box.x && ax < box.x + box.w && std::max(ay, by) > box.y && std::min(ay, by) < box.y + box.h));
            assert(!(ay == by && ay > box.y && ay < box.y + box.h && std::max(ax, bx) > box.x && std::min(ax, bx) < box.x + box.w));
        }
    }
    const auto lightweight = parseStructureTree(nlohmann::json::parse(R"json({"tree":{"type":"Root","id":1,"members":{"huge":"ignored"},"mods":[1,2,3],"children":[{"type":"Child","id":2}]}})json"));
    assert(lightweight->at(0).children.at(0).id == "2");
    assert(lightweight->at(0).identity != lightweight->at(0).children.at(0).identity);
    const GraphRect container{100,0,80,28}, child{0,72,90,28};
    const auto down = routeContainment(container, child, 0, 1);
    assert(down.ax == 140 && down.ay == 28 && down.bx == 45 && down.by == 72);
    assert(down.controlY > down.ay && down.controlY < down.by);
    const auto leftPort = routeContainment(container, child, 0, 2);
    const auto rightPort = routeContainment(container, child, 1, 2);
    assert(leftPort.bx == 30 && rightPort.bx == 60);
    assert(leftPort.by == child.y && rightPort.by == child.y);
    assert(rightPort.bx - leftPort.bx >= 24); // room for the demo's ×3 / ×8 labels
    const auto up = routeContainment(child, container, 0, 1);
    assert(up.ay == child.y + child.h && up.by == container.y);
    assert(up.sourceControlY > up.ay);
    assert(up.controlY < up.by && up.controlY < up.ay);
    const auto self = routeContainment(child, child, 0, 1);
    assert(self.ay == child.y + child.h && self.by == child.y && self.controlY < child.y);
    sizes.clear();
    edges.clear();
    std::mt19937 random(7);
    for (int i = 0; i < 150; ++i) sizes.push_back({float(72 + random() % 108), 28, std::to_string(i)});
    for (int i = 0; i < 300; ++i) edges.emplace_back(random() % 150, random() % 150);
    IncludeGraph largeAreas;
    for (int i = 0; i < 150; ++i) largeAreas.boxes.push_back({std::to_string(i), ""});
    largeAreas.edges.push_back({0, 1});
    for (int i = 2; i < 150; ++i) {
        const int parent = i < 14 ? 1 : 2 + (i - 14) % 12;
        largeAreas.edges.push_back({parent, i});
        if (i >= 26) largeAreas.edges.push_back({14 + (i - 26) % 12, i, true});
    }
    const auto areaStart = std::chrono::steady_clock::now();
    for (int iteration = 0; iteration < 100; ++iteration) {
        const auto largeCommon = commonFileBoxes(largeAreas);
        const auto largeCrossArea = crossAreaFileBoxes(largeAreas, largeCommon);
        assert(largeCrossArea.size() == largeAreas.boxes.size());
        const auto largeOwnership = fileOwnership(largeAreas, largeCommon);
        const auto largeShortcuts = shortcutFileEdges(largeAreas, largeCommon);
        std::vector<std::pair<int, int>> visibleEdges;
        for (size_t i = 0; i < largeAreas.edges.size(); ++i) {
            if (!largeShortcuts[i]) visibleEdges.emplace_back(largeAreas.edges[i].from, largeAreas.edges[i].to);
        }
        const auto compound = layoutFileAreas(sizes, visibleEdges, largeOwnership, largeCommon, {});
        assert(compound.frames.size() >= 12 && compound.graph.size.w > 0);
    }
    const double areaMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - areaStart).count() / 100;
    std::cout << "150 files ownership / shortcuts / compound layout: " << areaMs << " ms per update\n";
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 100; ++i) check(layoutLayered(sizes, edges, 44, 12));
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 100;
    std::cout << "150 nodes / 300 edges: " << ms << " ms per layout (including overlap checks)\n";
}
''', encoding="utf-8")
            driver = Path(temporary) / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-O2", "-pthread",
                            "-Wall", "-Wextra", "-Werror", "-I", str(ROOT / "core/include"),
                            "-I", str(ROOT / "tools/trusscli/src"), str(source),
                            *[str(ROOT / ("tools/trusscli/src/" + name + ".cpp")) for name in
                              ("ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout")],
                            "-o", str(driver)], check=True)
            subprocess.run([str(driver), str(Path(temporary) / "fixture")], check=True)

    @unittest.skipIf(shutil.which(os.environ.get("CXX", "c++")) is None, "builds its driver with a GCC/Clang-style c++")
    def test_class_worker_without_sockets(self):
        # Replace only transport; run the production worker and locking unchanged.
        monitor = (ROOT / "tools/trusscli/src/RunMonitor.cpp").read_text(encoding="utf-8")
        start = monitor.index("Json RunMonitor::call(")
        end = monitor.index("void RunMonitor::profileAction", start)
        monitor = monitor[:start] + r'''
Json structureTestReply(const char*, const Json&, bool*);
Json RunMonitor::call(const char* name, const Json& arguments, bool* toolError, Json*) {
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
    assert(args.at("depth") == -1 && args.at("includeClasses") == true);
    ++calls;
    if (reject) {
        *toolError = true;
        return {};
    }
    Json children = Json::array();
    for (int i = 0; i < 20000 + calls.load(); ++i) children.push_back({{"type", "User"}, {"id", i + 2}});
    return {{"tree", {{"type", "User"}, {"id", 1}, {"children", children}}},
        {"classes", Json::array({{{"type", "User"}, {"instances", 3}, {"bases", Json::array()}, {"inheritanceAvailable", true}}})}};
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
    until([&] { return monitor.snapshot()->state == MonitorSnapshot::State::Unavailable; });
    assert(calls == 0);
    monitor.structureVisible(false);
    healthPid = 123;
    until([&] { return monitor.snapshot()->state == MonitorSnapshot::State::Connected; });
    assert(calls == 0);
    monitor.structureVisible(true);
    until([&] { return monitor.snapshot()->classGraphRevision == 1; });
    assert(monitor.snapshot()->classGraphLive && monitor.snapshot()->classGraph.nodes[0].instances == 3);
    const auto prepared = monitor.snapshot();
    const auto* tree = prepared->structureTree.get();
    assert(tree && tree->at(0).children.size() == 20001);
    assert(prepared->classGraph.contains.at(0).label == "×20001");
    assert(prepared->classGraph.contains.at(0).port == 0 && prepared->classGraph.contains.at(0).ports == 1);
    assert(prepared->classGraph.containmentNodes.size() == 1);
    // Real snapshot copies retain the same prepared 20,000-node scene across
    // frames; they neither copy reflected payloads nor aggregate containment.
    for (int frame = 0; frame < 120; ++frame) {
        const auto snapshot = monitor.snapshot();
        assert(snapshot->structureTree.get() == tree);
        assert(snapshot->classGraph.contains.at(0).label == prepared->classGraph.contains.at(0).label);
    }
    assert(monitor.snapshot()->classGraph.contains.at(0).count == 20001);
    assert(monitor.snapshot()->structureTree->at(0).children.at(0).id == "2");
    assert(monitor.snapshot()->classGraphFramework.contains.at(0).count == 20001);
    until([&] { return monitor.snapshot()->classGraphRevision == 2; });
    assert(monitor.snapshot()->classGraph.contains.at(0).count == 20002);
    monitor.structureVisible(false);
    const int hidden = calls;
    std::this_thread::sleep_for(std::chrono::milliseconds(1100));
    assert(calls == hidden);
    monitor.structureVisible(true);
    until([&] { return monitor.snapshot()->classGraphRevision == 3; });
    monitor.finish();
    assert(!monitor.snapshot()->classGraphLive && monitor.snapshot()->classGraph.nodes.size() == 1);
    reject = true;
    RunMonitor old;
    old.structureVisible(true);
    old.start(123, 1, "test");
    until([&] { return old.snapshot()->classGraphUnsupported; });
    assert(!old.snapshot()->classGraphLive);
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
                            "-I", str(ROOT / "tools/trusscli/src"), str(source), str(patched),
                            *[str(ROOT / ("tools/trusscli/src/" + name + ".cpp")) for name in
                              ("RunProfile", "AddressSymbolizer", "ProcessCapture", "ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout")],
                            "-o", str(driver)], check=True)
            subprocess.run([str(driver)], check=True)
