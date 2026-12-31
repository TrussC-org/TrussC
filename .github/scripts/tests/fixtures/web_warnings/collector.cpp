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
            "    3 | hintedFunction(); // : warning: comment\n"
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
    // Both a single huge write and fragmented unterminated lines are bounded.
    // A diagnostic-looking suffix on a discarded line must stay discarded.
    projectOps::WebBuildWarnings bounded(project, {});
    const std::string huge(100000, 'x');
    bounded.write(huge.data(), huge.size());
    const auto suffix = warning("src/helper.h");
    bounded.write(suffix.data(), suffix.size());
    const std::string chunk(4096, 'x');
    for (int i = 0; i < 4096; ++i) bounded.write(chunk.data(), chunk.size());
    bounded.write("\n", 1);
    // Exercise the exact 64 KiB boundary, ANSI sequences, and no final newline.
    const std::string boundary(64 * 1024, 'x');
    bounded.write(boundary.data(), boundary.size());
    bounded.write("\n", 1);
    const auto unlabeled = std::string("src/helper.h:3:27: warning: not available on Web ") +
        "(works on: linux) use WebSocket\r\n" + huge + "\n" +
        "api.h:1:1: note: from 'diagnose_if' attribute on 'hintedFunction':";
    bounded.write(unlabeled.data(), unlabeled.size());
    const auto recovered = bounded.finish();
    assert(recovered.size() == 1 && recovered[0].api == "hintedFunction");
    assert(recovered[0].message == result[0].message);

    // Invalid paths/numbers are ignored, including errors in constructor paths.
    const auto invalidPath = project / std::string(300, 'x');
    projectOps::WebBuildWarnings invalid(invalidPath, {invalidPath}, invalidPath);
    invalid.write(suffix.data(), suffix.size());
    assert(invalid.finish().empty());
    projectOps::WebBuildWarnings malformed(project, {invalidPath});
    const auto bad = warning(invalidPath.generic_string()) +
        "src/helper.h:999999999999999999999999:1: warning: not available on Web (works on: linux)\n" +
        "src/helper.h:1:999999999999999999999999: warning: not available on Web (works on: linux)\n";
    malformed.write(bad.data(), bad.size());
    assert(malformed.finish().empty());
    projectOps::WebBuildWarnings variants(project, {});
    const std::string messages[] = {
        "not available with the WebGPU backend (works with: webgl2) use async readback",
        "not available on Web without pthreads (works on: linux)"
    };
    for (const auto& message : messages) {
        const auto diagnostic = "src/helper.h:4:2: warning: " + message + "\n";
        variants.write(diagnostic.data(), diagnostic.size());
        variants.write(suffix.data(), suffix.size());
    }
    assert(variants.finish().size() == 3);
    std::cout << "collector PASS\n";
}
