#!/usr/bin/env python3
"""Headless checks for the Hub's document overview and source evidence."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class OverviewTest(unittest.TestCase):
    def test_rows(self):
        with tempfile.TemporaryDirectory() as temporary:
            work = Path(temporary)
            source = work / "test.cpp"
            source.write_text(r'''
#include "StructureOverview.h"
#include <cassert>
#include <algorithm>
#include <fstream>
using namespace projectOps;
int main(int, char** argv) {
    IncludeGraph files;
    std::map<std::string, std::vector<std::string>> classes;
    ClassLifecycle lifecycle;
    ClassSourceDetails details;
    assert(structureOverview(files, classes, lifecycle, details, {}, nullptr).empty());
    assert(overviewText({}).empty());
    const auto framework = std::filesystem::path(argv[2]);
    auto coreNames = sourceThreadNames(framework / "core/include");
    auto platformNames = sourceThreadNames(framework / "core/platform");
    coreNames.insert(coreNames.end(), platformNames.begin(), platformNames.end());
    for (const auto& name : {"audio", "audio-stream", "audio-writer", "mcp-http", "mcp-worker", "load-reaper", "tc-exit",
         "tc-scheduler", "tcp-accept", "tcp-read", "tcp-write", "tcp-connect", "udp-read", "serial-read",
         "video-decode", "video-capture", "tc-browser", "tc-console", "file-dialog", "tc-profiler", "async-loader", "tc-process"})
        assert(std::find(coreNames.begin(), coreNames.end(), name) != coreNames.end());
    const auto project = std::filesystem::path(argv[1]);
    std::filesystem::create_directories(project / "src");
    std::ofstream(project / "src/tcApp.h") << R"cpp(
// class Fake : App { void mousePressed(); };
class tcApp : public tc::App {
    void update();
    void keyPressed(int key) {}
    struct Button : Node { bool onMousePress() { return true; }
 auto listener = events().mousePressed.listen([] {}); };
};
class Worker { std::thread worker; };
class NamedWorker : public tc::Thread {};
void startWorkers() {
    tc::setCurrentThreadName("app-loader");
    worker.setThreadName("custom-worker-name");
    Thread("constructor-name");
    // setCurrentThreadName("comment-fake");
    const char* fake = R"name(setThreadName("string-fake"))name";
}
class Flower : Node { void draw(); };
)cpp";
    std::ofstream(project / "src/tcApp.cpp") << "void tcApp::draw() {}\n\nvoid tcApp::update() {}\n";
    files.appThreadNames = sourceThreadNames(project / "src");
    assert(files.appThreadNames == (std::vector<std::string>{"app-loader", "constructor-name", "custom-worker-name"}));
    // Fuzz-style hostile source: huge comments/literals, nested comments,
    // unterminated quotes, and a one-megabyte line must remain a linear scan.
    {
        std::ofstream fuzz(project / "src/fuzz.cpp");
        fuzz << "// setCurrentThreadName(\"" << std::string(100000, 'a') << "\");\n";
        fuzz << "/* /* setThreadName(\"nested-fake\") */ still commented */\n";
        fuzz << "const char* s = \"" << std::string(1024 * 1024, 'b') << "setThreadName(\\\"literal-fake\\\")\";\n";
        fuzz << "setCurrentThreadName(\"after-fuzz\");\n\"unterminated";
    }
    auto fuzzNames = sourceThreadNames(project / "src");
    assert(fuzzNames == (std::vector<std::string>{"after-fuzz", "app-loader", "constructor-name", "custom-worker-name"}));
    std::filesystem::remove(project / "src/fuzz.cpp");
    std::filesystem::create_directories(project / "framework/src");
    std::filesystem::create_directories(project / "framework/example-basic/src");
    std::ofstream(project / "framework/src/threads.cpp") << R"cpp(
void launch() {
    setCurrentThreadName("future-addon-worker");
    setCurrentThreadName("audio");
    setCurrentThreadName("mcp-worker");
    constexpr char samplerName[] = "tc-profiler";
    setCurrentThreadName(internal::samplerName);
}
)cpp";
    std::ofstream(project / "framework/example-basic/src/main.cpp") << "setCurrentThreadName(\"example-only\");";
    files.frameworkThreadNames = sourceThreadNames(project / "framework");
    assert(files.frameworkThreadNames == (std::vector<std::string>{"audio", "future-addon-worker", "mcp-worker", "tc-profiler"}));
    std::filesystem::remove_all(project / "framework");
    classes = classFiles(project, &lifecycle, &details);
    assert(details.at("tcApp").bases == std::vector<std::string>{"tc::App"});
    assert(details.at("tcApp").reactions == std::vector<std::string>{"keyPressed"});
    assert(details.at("Button").reactions == (std::vector<std::string>{"onMousePress", "mousePressed"}));
    assert(!details.count("Fake"));
    ClassSourceDetails detailsOnly;
    classFiles(project, nullptr, &detailsOnly);
    assert(detailsOnly.at("tcApp").bases == details.at("tcApp").bases);
    assert(lifecycle.at("tcApp")[lifecycleDraw] == std::vector<std::string>{"src/tcApp.cpp"});
    files.boxes.push_back({"main", "src/main.cpp", false, false, true, true});
    auto rows = structureOverview(files, classes, lifecycle, details, {"tcxOsc", "tcxImGui"}, nullptr);
    auto text = overviewText(rows);
    assert(text.find("Entry\tsrc/main.cpp · tcApp (App)\n") != std::string::npos);
    assert(text.find("Scene\t") == std::string::npos && text.find("Frame\t") == std::string::npos);
    assert(text.find("keyPressed → tcApp") != std::string::npos);
    assert(text.find("Worker: thread code") != std::string::npos);
    assert(text.find("Addons\ttcxOsc, tcxImGui\n") != std::string::npos);
    assert(text.find("(declared)") == std::string::npos);
    assert((std::vector<std::string>{rows[0].label, rows[1].label, rows[2].label, rows[3].label, rows[4].label} ==
        std::vector<std::string>{"Addons", "Entry", "Reacts", "Threads", "Roles"}));
    bool opensApp = false;
    for (const auto& row : rows) for (const auto& part : row.parts)
        if (part.text == "tcApp (App)") opensApp = part.file == "src/tcApp.h" && part.line == 3;
    assert(opensApp);
    auto expectPart = [](const auto& rows, const std::string& label, const std::string& value, const std::string& file, int line) {
        for (const auto& row : rows) if (row.label == label) for (const auto& part : row.parts)
            if (part.text == value) { assert(part.file == file && part.line == line); return; }
        assert(false);
    };
    expectPart(rows, "Entry", "src/main.cpp", "src/main.cpp", 0);
    expectPart(rows, "Reacts", "keyPressed → tcApp", "src/tcApp.h", 5);
    expectPart(rows, "Reacts", "onMousePress → Button", "src/tcApp.h", 6);
    expectPart(rows, "Reacts", "mousePressed → Button", "src/tcApp.h", 7);
    expectPart(rows, "Threads", "Worker: thread code", "src/tcApp.h", 9);
    expectPart(rows, "Roles", "tcApp: update, draw, events", "src/tcApp.h", 3);
    // update is declared in tcApp.h (line 4) and defined in tcApp.cpp: the definition wins.
    assert(details.at("tcApp").methodLocations.at("update").file == "src/tcApp.cpp");
    assert(details.at("tcApp").methodLocations.at("update").line == 3);
    assert(details.at("tcApp").methodLocations.at("draw").file == "src/tcApp.cpp");
    assert(details.at("tcApp").methodLocations.at("draw").line == 1);
    auto withoutLines = details;
    for (auto& [name, info] : withoutLines) { info.declarationLines.clear(); info.methodLocations.clear(); }
    const auto fallback = structureOverview(files, classes, lifecycle, withoutLines, {"tcxOsc", "tcxImGui"}, nullptr);
    assert(overviewText(fallback) == text); // Line metadata never changes Copy as text.
    expectPart(fallback, "Reacts", "keyPressed → tcApp", "src/tcApp.h", 0);
    MonitorSnapshot monitor;
    monitor.state = MonitorSnapshot::State::Connected;
    monitor.classGraphLive = true;
    StructureNode root, garden, flower;
    auto publishTree = [&](StructureTree tree) { prepareStructureTree(tree); monitor.structureTree = std::make_shared<const StructureTree>(std::move(tree)); };
    root.type = "tcApp"; root.id = "1";
    garden.type = "Garden"; garden.id = "2";
    flower.type = "Flower"; flower.id = "3";
    garden.children = {flower, flower};
    root.children = {garden};
    publishTree({root});
    monitor.profile.running = true;
    monitor.profile.sampleHz = 1000;
    monitor.profile.seconds = 2;
    monitor.profileFps = 50;
    ProfileRow app, button;
    app.type = "tcApp"; app.byPhase[phaseUpdate] = 30; app.byPhase[phaseDraw] = 210; app.byPhase[phaseEvent] = 0;
    button.type = "Button"; button.byPhase[phaseDraw] = 90;
    monitor.profile.classes = {app, button};
    ProfileThread thread; thread.main = true; thread.id = "7";
    monitor.profile.threads = {thread, thread};
    rows = structureOverview(files, classes, lifecycle, details, {"tcxOsc"}, &monitor);
    text = overviewText(rows);
    std::vector<std::string> labels;
    for (const auto& row : rows) labels.push_back(row.label);
    assert((labels == std::vector<std::string>{"Addons", "Entry", "Scene", "Reacts", "Frame", "Threads", "Roles"}));
    assert(text.find("(declared)") == std::string::npos);
    assert(text.find("Scene\ttcApp ×1 → (Garden ×1 → (Flower ×2)) (live)\n") != std::string::npos);
    assert(text.find("draw 70%") != std::string::npos);
    assert(text.find("Flower ×2: draw") != std::string::npos);
    assert(text.find("Threads\tMain ×2") != std::string::npos);
    auto named = [](const std::string& name, const std::string& entry = "") {
        ProfileThread thread; thread.name = name; thread.entry = entry; return thread;
    };
    monitor.profile.threads = {thread, named("Worker"), named("NamedWorker"), named("app-loader"),
        named(std::string("custom-worker-name").substr(0, 15)), named("audio"), named("mcp-worker"), named("mcp-worker"),
        named("future-addon-wo"), named("llvmpipe-0"), named("llvmpipe-1"), named("gmain"),
        named("lifecycle-demo"), named("lifecycle-demo"), named("lifecycle-demo"), named("pool-spawner"),
        named("", "std::thread::_State_impl<std::thread::_Invoker<std::tuple<Worker::run()::{lambda()#1}>>>::_M_run()")};
    // Use the exact 15-byte Linux truncation for a newly discovered framework name.
    monitor.profile.threads[8].name = std::string("future-addon-worker").substr(0, 15);
    auto grouped = structureOverview(files, classes, lifecycle, details, {}, &monitor);
    const auto groupedText = overviewText(grouped);
    assert(groupedText.find("Threads\tMain · Worker · NamedWorker · app-loader · custom-worker-n · (unnamed) Worker::run lambda · Worker: thread code · framework 4 · system 7\n") != std::string::npos);
    assert(groupedText.find("framework 4: audio · mcp-worker ×2 · future-addon-wo") != std::string::npos);
    assert(groupedText.find("system 7: llvmpipe-0 · llvmpipe-1 · gmain · lifecycle-demo ×3 · pool-spawner") != std::string::npos);
    for (const auto& row : grouped) if (row.label == "Threads") {
        assert(row.threadDetails.find("mcp-worker ×2") != std::string::npos);
        for (const auto& part : row.parts) {
            assert(part.text.find("llvmpipe") == std::string::npos);
            assert(part.text.find("lifecycle-demo") == std::string::npos);
        }
    }
    // Production truncation backs up to a UTF-8 boundary, on both OS limits.
    files.appThreadNames.push_back("physicsあいう");
    files.appThreadNames.push_back(std::string(70, 'm'));
    files.appThreadNames.push_back(std::string(61, 'u') + "あいう");
    monitor.profile.threads = {named("physicsあい"), named(std::string(63, 'm')), named(std::string(61, 'u'))};
    const auto truncated = overviewText(structureOverview(files, classes, lifecycle, details, {}, &monitor));
    assert(truncated.find("app: physicsあい · " + std::string(63, 'm') + " · " + std::string(61, 'u')) != std::string::npos);
    assert(truncated.find("system 0") != std::string::npos);
    monitor.profile.threads = {thread, thread};
    assert(text.find("Frame\tupdate 0.3 ms · draw 3.0 ms · events 0.0 ms\n") != std::string::npos);
    bool selectsFlower = false;
    for (const auto& row : rows) for (const auto& part : row.parts)
        if (part.text == "Flower ×2") selectsFlower = part.node == "3";
    assert(selectsFlower);
    monitor.profileFps.reset();
    assert(overviewText(structureOverview(files, classes, lifecycle, details, {}, &monitor)).find("Frame\t") == std::string::npos);
    monitor.profileLastRun = true;
    text = overviewText(structureOverview(files, classes, lifecycle, details, {}, &monitor));
    assert(text.find("70%") == std::string::npos);
    monitor.profileLastRun = false;
    monitor.profile.supported = false;
    assert(overviewText(structureOverview(files, classes, lifecycle, details, {}, &monitor)).find("70%") == std::string::npos);
    monitor.state = MonitorSnapshot::State::Exited;
    text = overviewText(structureOverview(files, classes, lifecycle, details, {}, &monitor));
    assert(text.find("(live)") == std::string::npos);
    // Same type with different children remains separate; no hierarchy is invented.
    monitor.state = MonitorSnapshot::State::Connected;
    root.children.push_back(flower);
    root.id = "0";
    publishTree({root});
    text = overviewText(structureOverview({}, {}, {}, {}, {}, &monitor));
    assert(text == "Scene\ttcApp ×1 → (Garden ×1 → (Flower ×2) | Flower ×1) (live)\n");
    for (const auto& row : structureOverview({}, {}, {}, {}, {}, &monitor))
        for (const auto& part : row.parts) assert(part.node != "0");
    // Current-main stack credit includes helper classes without overrides or
    // scope-attributed profile.classes entries, just like the lifecycle strip.
    auto stacked = monitor;
    stacked.profile = parseProfile(nlohmann::json::parse(R"json({"running":true,"lifecycleStacks":[
      {"frames":[{"name":"Renderer::render()"},{"name":"tcApp::draw()"}],"byPhase":[0,0,32,0,0,0]},
      {"frames":[{"name":"Other::render()"},{"name":"tcApp::draw()"}],"byPhase":[0,0,68,0,0,0]}
    ]})json"));
    prepareLifecycleWeights(stacked.profile);
    auto stackedDeclarations = lifecycle;
    stackedDeclarations["Renderer"] = {};
    const auto stackText = overviewText(structureOverview(files, classes, stackedDeclarations, details, {}, &stacked));
    assert(stackText.find("Renderer: draw 32%") != std::string::npos);
    assert(stackText.find("draw 100%") != std::string::npos);
    // Large synthetic live snapshot: all subsequent UI frames reuse the model.
    root.children.clear();
    for (int i = 0; i < 20000; ++i) {
        auto child = flower;
        child.name = "flower-" + std::to_string(i);
        root.children.push_back(std::move(child));
    }
    publishTree({root});
    StructureOverviewCache cache;
    const auto& cached = cache.get(files, classes, lifecycle, details, {}, &monitor, 1);
    assert(!cached.empty() && cache.rebuilds() == 1);
    for (int frame = 0; frame < 120; ++frame)
        assert(&cache.get(files, classes, lifecycle, details, {}, &monitor, 1) == &cached);
    assert(cache.rebuilds() == 1);
    ++monitor.classGraphRevision;
    cache.get(files, classes, lifecycle, details, {}, &monitor, 1);
    assert(cache.rebuilds() == 2);
    ++monitor.profileRevision;
    cache.get(files, classes, lifecycle, details, {}, &monitor, 1);
    assert(cache.rebuilds() == 3);
    cache.get(files, classes, lifecycle, details, {}, &monitor, 2);
    assert(cache.rebuilds() == 4);
    // A deep chain uses one fixed-size structural identity per node. It does
    // not recursively rebuild full-subtree strings at each level.
    StructureTree deep(1);
    auto* tail = &deep.front();
    for (int i = 0; i < 4000; ++i) {
        tail->type = "Link";
        tail->children.resize(1);
        tail = &tail->children.front();
    }
    tail->type = "End";
    prepareStructureTree(deep);
    monitor.structureTree = std::make_shared<const StructureTree>(std::move(deep));
    ++monitor.classGraphRevision;
    const auto& deepRows = cache.get(files, classes, lifecycle, details, {}, &monitor, 2);
    const auto rebuilds = cache.rebuilds();
    for (int frame = 0; frame < 120; ++frame) {
        const auto snapshot = monitor;
        assert(snapshot.structureTree == monitor.structureTree);
        assert(&cache.get(files, classes, lifecycle, details, {}, &snapshot, 2) == &deepRows);
    }
    assert(cache.rebuilds() == rebuilds);
    monitor.state = MonitorSnapshot::State::Exited;
    assert(overviewText(cache.get(files, classes, lifecycle, details, {}, &monitor, 2)).find("(live)") == std::string::npos);
    assert(cache.rebuilds() == rebuilds + 1);
    // Physical lines survive multiline comments/raw literals, nested classes,
    // CRLF and C++ line splicing. No second source parser is needed.
    const auto scan = project / "scan";
    std::filesystem::create_directories(scan);
    std::ofstream(scan / "Lines.h", std::ios::binary) <<
        "/* comment\nclass Fake {};\n*/\n" // 1-3
        "const char* raw = R\"tag(\nclass FakeToo {};\n)tag\";\n" // 4-6
        "// continued comment \\\nclass Hidden {};\n" // 7-8
        "class Lines : App {\r\n" // 9
        "  void setup();\r\n" // 10
        "  struct Nested {\n    void update();\n  };\n" // 11-13
        "  void draw();\n" // 14
        "  void keyPressed(int);\n" // 15
        "  std::thread worker;\n" // 16
        "  void threadedFunction();\n" // 17
        "};\n" // 18
        "// continued CRLF \\\r\nclass HiddenCRLF {};\r\n" // 19-20
        "class After {};\n"; // 21
    std::ofstream(scan / "Elsewhere.cpp") <<
        "/* multiline\n comment */\n" // 1-2
        "void Lines::audioOut() {}\n" // 3
        "void Lines::mousePressed(int) {\n" // 4
        "  events().mouseReleased.listen([] {});\n" // 5
        "}\n";
    const auto scanned = classFiles(scan, &lifecycle, &details);
    const auto& lines = details.at("Lines");
    assert(lines.declarationLines.at("Lines.h") == 9);
    assert(details.at("After").declarationLines.at("Lines.h") == 21);
    assert(!scanned.count("HiddenCRLF"));
    assert(details.at("Nested").declarationLines.at("Lines.h") == 11);
    assert(details.at("Nested").methodLocations.at("update").line == 12);
    assert(!lines.methodLocations.count("update"));
    assert(!scanned.count("Fake") && !scanned.count("FakeToo") && !scanned.count("Hidden"));
    for (const auto& [method, line] : std::map<std::string, int>{{"setup", 10}, {"draw", 14}, {"keyPressed", 15}, {"threadedFunction", 17}}) {
        assert(lines.methodLocations.at(method).file == "Lines.h");
        assert(lines.methodLocations.at(method).line == line);
    }
    for (const auto& [method, line] : std::map<std::string, int>{{"audioOut", 3}, {"mousePressed", 4}, {"mouseReleased", 5}}) {
        assert(lines.methodLocations.at(method).file == "Elsewhere.cpp");
        assert(lines.methodLocations.at(method).line == line);
    }
    const auto scannedRows = structureOverview({}, scanned, lifecycle, details, {}, nullptr);
    expectPart(scannedRows, "Reacts", "mousePressed → Lines", "Elsewhere.cpp", 4);
    expectPart(scannedRows, "Reacts", "mouseReleased → Lines", "Elsewhere.cpp", 5);
    expectPart(scannedRows, "Threads", "Lines: thread code", "Lines.h", 17);
}
''', encoding="utf-8")
            driver = work / "driver"
            subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror",
                            "-I", str(ROOT / "core/include"), "-I", str(ROOT / "tools/trusscli/src"), str(source),
                            *[str(ROOT / f"tools/trusscli/src/{name}.cpp") for name in
                              ("StructureOverview", "IncludeGraph", "RunProfile", "GraphLayout", "ClassGraph")], "-o", str(driver)], check=True)
            subprocess.run([str(driver), str(work / "fixture"), str(ROOT)], check=True)


if __name__ == "__main__":
    unittest.main()
