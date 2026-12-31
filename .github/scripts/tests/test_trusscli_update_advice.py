"""Shared offline Update evidence and build diagnostic classification; no CMake runs."""
import json
import os
import shutil
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


@unittest.skipIf(shutil.which(os.environ.get("CXX", "c++")) is None, "builds its driver with a GCC/Clang-style c++")
class UpdateAdviceTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="update-advice-driver-")
        cls.addClassCleanup(cls.temp.cleanup)
        scratch = Path(cls.temp.name)
        (scratch / "TrussC.h").write_text(
            '#pragma once\n#include <nlohmann/json.hpp>\n'
            'namespace tc { using Json = nlohmann::json; }\n', encoding="utf-8")
        source = scratch / "driver.cpp"
        source.write_text(r'''
#include "ProjectOps.h"
#include "ProjectGenerator.h"
#include "GeneratedFile.h"
#include "TrussC.h"
#include <fstream>
#include <iostream>
#include <sstream>
namespace fs = std::filesystem;
void writeGeneratedFile(const fs::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}
void removeBuildDirectory(const fs::path& path) { fs::remove_all(path); }
int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::string mode = argv[1];
    fs::path project = argv[2];
    if (mode == "render") {
        std::cout << ProjectGenerator::renderCMakeLists(project.filename().string());
        return 0;
    }
    if (mode == "generate") {
        if (argc < 4) return 2;
        ProjectSettings settings;
        settings.projectName = project.filename().string();
        settings.projectDir = project.parent_path().string();
        settings.tcRoot = argv[3];
        settings.templatePath = (fs::path(argv[3]) / "examples/templates/emptyExample").string();
        settings.ideType = IdeType::CMakeOnly;
        ProjectGenerator generator(settings);
        const auto error = generator.generate();
        if (error.empty()) return 0;
        std::cerr << error << "\n";
        return 1;
    }
    projectOps::AdviceInput in;
    in.projectPath = project;
    in.buildDir = "build-test";
    in.frameworkRoot = project / "framework";
    if (mode == "record") {
        projectOps::recordSuccessfulBuild(in);
        return 0;
    }
    std::ostringstream output;
    BuildOutputFilter::Options options;
    options.verbose = mode == "verbose";
    if (mode == "configure") options.phase = BuildOutputFilter::Phase::Configure;
    BuildOutputFilter filter(output, nullptr, options);
    filter.begin();
    std::string text((std::istreambuf_iterator<char>(std::cin)), {});
    // Exercise chunk boundaries too.
    for (char c : text) filter.write(&c, 1);
    filter.end(1, 0);
    in.failure = filter.failure();
    const auto advice = projectOps::adviseUpdate(in);
    std::cout << tc::Json({{"reason", static_cast<int>(advice.reason)},
        {"detail", advice.detail}, {"stage", static_cast<int>(in.failure.stage)},
        {"file", in.failure.firstErrorFile}, {"header", in.failure.missingHeader}}).dump();
}
''', encoding="utf-8")
        sources = ["ProjectDist", "Dist", "ProjectRun", "RunMcpInfo", "RunMonitor", "RunProfile", "AddressSymbolizer", "ClassGraph", "IncludeGraph", "IncludeGraphMonitor", "GraphLayout", "ProjectBuild", "UpdateAdvice",
                   "ProjectOps", "ProjectGenerator", "ProjectState", "BuildSetup", "BuildOutputFilter",
                   "IdeHelper", "VsDetector", "AddonVersions", "TrussCVersion", "ProcessCapture"]
        cls.driver = scratch / "driver"
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread", "-Wall", "-Wextra", "-Werror",
                        "-Wno-missing-field-initializers", "-include", str(scratch / "TrussC.h"),
                        "-I", str(scratch), "-I", str(ROOT / "tools/trusscli/src"), "-I", str(ROOT / "core/include"),
                        str(source), *[str(ROOT / "tools/trusscli/src" / (s + ".cpp")) for s in sources],
                        "-o", str(cls.driver)], check=True)

    def setUp(self):
        self.temp_project = tempfile.TemporaryDirectory(prefix="update-advice-")
        self.addCleanup(self.temp_project.cleanup)
        self.project = Path(self.temp_project.name) / "sample"
        self.project.mkdir()
        self.build = self.project / "build-test"
        self.build.mkdir()
        (self.project / "src").mkdir()
        (self.project / "CMakeLists.txt").write_text(self.command("render"), encoding="utf-8")
        (self.project / "CMakePresets.json").write_text('{"machineSpecific": "ignored"}', encoding="utf-8")
        (self.project / "addons.make").touch()
        (self.build / "CMakeCache.txt").touch()
        self.addon_time(False)

    def command(self, mode, diagnostic=""):
        return subprocess.run([str(self.driver), mode, str(self.project), str(ROOT)], input=diagnostic,
                              text=True, capture_output=True, check=True, encoding="utf-8").stdout

    def advice(self, diagnostic="", mode="advice"):
        return json.loads(self.command(mode, diagnostic))

    def addon_time(self, newer):
        os.utime(self.project / "addons.make", (200 if newer else 100,) * 2)
        os.utime(self.build / "CMakeCache.txt", (150,) * 2)

    def framework(self, version="2c99f89" + "b" * 33):
        root = self.project / "framework"
        root.mkdir(exist_ok=True)
        (root / ".git_archival.txt").write_text("describe: " + version + "\n", encoding="utf-8")

    def old_record(self):
        (self.build / ".trussc_last_build.json").write_text(json.dumps({
            "framework": "5ab586e" + "a" * 33, "frameworkRoot": "old-root"}), encoding="utf-8")

    def test_no_evidence(self):
        self.assertEqual(self.advice()["reason"], 0)

    def test_freshly_generated_project_is_not_stale(self):
        for name in ("nativeOnly", "with space"):
            with self.subTest(name=name):
                self.project = Path(self.temp_project.name) / name
                self.command("generate")
                for diagnostic, mode in (("configuration unavailable\n", "configure"),
                                         ("framework/core/file.h:2:1: error: bad type\n", "advice"),
                                         ("Undefined symbols\n", "advice")):
                    self.assertEqual(self.advice(diagnostic, mode)["reason"], 0)

    def test_addons_link_and_configure(self):
        self.addon_time(True)
        self.assertEqual(self.advice("Undefined symbols for architecture arm64:\n")["reason"], 1)
        self.assertEqual(self.advice("configuration unavailable\n", "configure")["reason"], 1)

    def test_addons_headers(self):
        self.addon_time(True)
        for name in ("tcxGui.h", "tcxGui/widget.h", "addons/myAddon/include/widget.h"):
            with self.subTest(name=name):
                result = self.advice(f"src/main.cpp:3:2: fatal error: '{name}' file not found\n")
                self.assertEqual(result["header"], name)
                self.assertEqual(result["reason"], 1)

    def test_selected_addon_header(self):
        self.addon_time(True)
        (self.project / "addons.make").write_text("owner/widgetAddon@v1\n", encoding="utf-8")
        self.assertEqual(self.advice("src/main.cpp:1:2: fatal error: 'widgetAddon/widget.h' file not found\n")["reason"], 1)

    def test_addons_negative(self):
        self.assertEqual(self.advice("ld: symbol(s) not found for architecture arm64\n")["reason"], 0)
        self.addon_time(True)
        self.assertEqual(self.advice("src/main.cpp:2:1: error: bad syntax\n")["reason"], 0)
        self.assertEqual(self.advice("src/main.cpp:2:1: fatal error: 'ordinary.h' file not found\n")["reason"], 0)
        (self.build / "CMakeCache.txt").unlink()
        self.assertEqual(self.advice("Undefined symbols\n")["reason"], 0)

    def test_framework_changed(self):
        self.framework()
        self.old_record()
        result = self.advice("framework/core/file.h:2:1: error: bad type\n")
        self.assertEqual(result["reason"], 2)
        self.assertIn("5ab586e → 2c99f89", result["detail"])
        self.assertEqual(self.advice("CMake Error at CMakeLists.txt:3 (include):\n")["reason"], 2)
        self.assertEqual(self.advice("src/main.cpp:1:1: error: broken\nld: symbol(s) not found\n")["reason"], 2)

    def test_framework_own_source(self):
        self.framework()
        self.old_record()
        for name in ("src/main.cpp", "../src/main.cpp", str(self.project / "src/../src/main.cpp")):
            with self.subTest(name=name):
                self.assertEqual(self.advice(f"{name}:2:1: error: bad syntax\n")["reason"], 0)

    def test_framework_without_record_or_version(self):
        self.framework()
        self.assertEqual(self.advice("Undefined symbols\n")["reason"], 0)
        self.old_record()
        (self.project / "framework/.git_archival.txt").unlink()
        self.assertEqual(self.advice("Undefined symbols\n")["reason"], 0)

    def test_framework_same_version(self):
        self.framework("5ab586e" + "a" * 33)
        self.old_record()
        self.assertEqual(self.advice("Undefined symbols\n")["reason"], 0)

    def test_missing_generated_files(self):
        for name in ("CMakePresets.json", "CMakeLists.txt"):
            path = self.project / name
            original = path.read_text(encoding="utf-8")
            path.unlink()
            result = self.advice()
            self.assertEqual(result["reason"], 3)
            self.assertIn(name, result["detail"])
            path.write_text(original, encoding="utf-8")

    def test_modified_generated_file_is_not_evidence_of_age(self):
        (self.project / "CMakeLists.txt").write_text("project(old)\n", encoding="utf-8")
        self.assertEqual(self.advice()["reason"], 0)
        self.assertEqual(self.advice("framework/core/file.h:2:1: error: bad type\n")["reason"], 0)
        self.assertEqual(self.advice("src/main.cpp:1:2: fatal error: 'sub.h' file not found\n")["reason"], 0)
        self.assertEqual(self.advice("src/main.cpp:2:1: error: bad syntax\n")["reason"], 0)

    def test_text_format_and_presets_are_not_evidence_of_age(self):
        path = self.project / "CMakeLists.txt"
        path.write_bytes(path.read_bytes().replace(b"\n", b" \t\r\n") + b"\r\n \t\r\n")
        self.assertEqual(self.advice()["reason"], 0)

    def test_priority(self):
        self.framework()
        self.old_record()
        self.addon_time(True)
        (self.project / "CMakeLists.txt").unlink()
        self.assertEqual(self.advice("Undefined symbols\n")["reason"], 1)
        self.addon_time(False)
        self.assertEqual(self.advice("Undefined symbols\n")["reason"], 2)

    def test_classification(self):
        cases = [
            ("src/main.cpp:3:4: error: bad syntax", 2, ""),
            ("Undefined symbols for architecture arm64:", 3, ""),
            ("ld: symbol(s) not found for architecture arm64", 3, ""),
            ("/usr/bin/ld: main.o: undefined reference to `thing'", 3, ""),
            ("app.obj : error LNK2019: unresolved external symbol thing", 3, ""),
            ("app.exe : fatal error LNK1120: 1 unresolved externals", 3, ""),
            ("C:\\project\\src\\main.cpp(12): fatal error C1083: Cannot open include file: 'tcxGui.h': No such file or directory", 2, "tcxGui.h"),
            ("src/main.cpp:2:1: fatal error: tcxGui.h: No such file or directory", 2, "tcxGui.h"),
            ("CMake Error at CMakeLists.txt:3 (include):", 1, ""),
            ("unclassified failure", 0, ""),
        ]
        for line, stage, header in cases:
            for mode in ("advice", "verbose"):
                with self.subTest(line=line, mode=mode):
                    result = self.advice(line, mode)
                    self.assertEqual(result["stage"], stage)
                    self.assertEqual(result["header"], header)

    def test_record_writer(self):
        self.command("record")
        path = self.build / ".trussc_last_build.json"
        self.assertFalse(path.exists())
        self.framework()
        self.command("record")
        record = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual(record["framework"], "2c99f89" + "b" * 33)
        self.assertEqual(record["frameworkRoot"], str(self.project / "framework"))
        self.assertEqual(self.advice("Undefined symbols\n")["reason"], 0)


if __name__ == "__main__":
    unittest.main()
