#include "WebBuildWarnings.h"
#include <cassert>
#include <fstream>
#include <iostream>
int main(int argc, char** argv) {
    assert(argc == 2);
    namespace fs = std::filesystem;
    fs::path project = fs::path(argv[1]) / "framework/addons/tcxExample/example";
    fs::create_directories(project / "src");
    fs::create_directories(project / "build-web");
    fs::create_directories(project / "addons/tcxInternal");
    std::ofstream(project / "src/helper.h") << "// source\n";
    projectOps::WebBuildWarnings collector(project,
        {project.parent_path().parent_path(), project / "addons", project / "build-web"},
        project / "build-web");
    auto warning = [](const std::string& file) {
        return file + ":3:27: warning: not available on Web (works on: linux) use WebSocket [-Wuser-defined-warnings]\n"
            "    3 | hintedFunction(); // warning: comment\n"
            "api.h:1:1: note: from 'diagnose_if' attribute on 'hintedFunction':\n";
    };
    std::string transcript = "\x1b[33m" + warning("../src/helper.h") + "\x1b[0m" + warning("src/helper.h") +
        warning("addons/tcxInternal/api.h") + warning("build-web/generated.cpp") + warning((fs::path(argv[1]) / "outside/library.h").generic_string());
    for (char byte : transcript) collector.write(&byte, 1);
    auto result = collector.finish();
    assert(result.size() == 1);
    assert(result[0].file == "src/helper.h");
    assert(result[0].line == 3 && result[0].column == 27);
    assert(result[0].api == "hintedFunction");
    assert(result[0].message == "not available on Web (works on: linux) use WebSocket");
    std::cout << "collector PASS\n";
}
