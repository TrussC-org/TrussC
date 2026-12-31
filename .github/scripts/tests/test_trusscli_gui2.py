"""Real read-only inspection and project creation, with offline temp fixtures.

Run through tcbuild.sh; only framework file output is shimmed.
"""
import json
import os
import re
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
EXE = ".exe" if sys.platform == "win32" else ""


@unittest.skipIf(shutil.which(os.environ.get("CXX", "c++")) is None, "builds its driver with a GCC/Clang-style c++")
class HubOperations(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(prefix="gui2-driver-")
        cls.addClassCleanup(cls.temp.cleanup)
        scratch = Path(cls.temp.name)
        (scratch / "TrussC.h").write_text(
            '#pragma once\n#include <nlohmann/json.hpp>\n'
            '#include "tc/utils/tcFileIO.h"\n'
            'namespace trussc { using Json = nlohmann::json; }\n'
            'namespace trussc { inline void setCurrentThreadName(const std::string&) {} }\n'
            'namespace tc = trussc;\n'
            '#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13\n'
            '#pragma GCC diagnostic ignored "-Wdangling-reference"\n'
            '#endif\n', encoding="utf-8")
        source = scratch / "main.cpp"
        # Compile the GUI's actual preference paths without an ImGui/display fixture.
        gui = (ROOT / "tools/trusscli/src/hub/main.cpp").read_text(encoding="utf-8")
        save = gui[gui.index("    void savePreferences() {"):gui.index("    void error(")]
        load = gui[gui.index("        mcp = true;"):gui.index("        recents.erase(")]
        cap = gui[gui.index("        recents.erase("):gui.index("        home = false;", gui.index("        recents.erase("))]
        load_recents = gui[gui.index('            if (preferences.contains("recents")'):gui.index('            root = preferences.value("framework"')]
        toggle = gui[gui.index("            healthOpen = !healthOpen;"):gui.index('        const ImVec2 chevron')].split("        }", 1)[0]
        default_open = gui[gui.index("    bool defaultHealthOpen() {"):gui.index("    void monitorGraphs(")]
        build_preferences = gui[gui.index("    int buildJobs() const {"):gui.index("    void useFallback() {")]
        fixture = """
using Json = tc::Json;
namespace gui2 {
struct Palette { bool light = true; };
struct Theme { Palette palette; };
Theme current;
}
const gui2::Theme& theme() { return gui2::current; }
struct PreferencesFixture {
    Json preferences = Json::object();
    std::vector<std::string> recents;
    std::string root;
    struct { std::string path; } project;
    bool mcp = true, healthOpen = true;
    int monitorTab = 0;
    int zoomIndex = 2;
    static constexpr float zoomSteps[6] = {.8f, .9f, 1.f, 1.1f, 1.25f, 1.5f};
    float uiZoom() const { return zoomSteps[zoomIndex]; }
    float frameZoom() const { return uiZoom(); }
    bool profilerSplit = false;
    struct {
        bool showFramework = false;
        bool allLinks = false;
    } structurePaneState;
    void log(const std::string& message) { throw std::runtime_error(message); }
    // No window in the fixture: defaultHealthOpen() takes its no-window branch.
    static constexpr float monitorSplitWidth = 680.0f;
    struct WindowStub { int getWidth() const { return 0; } int getHeight() const { return 0; } };
    WindowStub* getWindow() { return nullptr; }
    projectOps::UpdateInput updateInput() { return {}; }
""" + build_preferences + default_open + save + "void load() {" + load + "}\nvoid loadRecents() {" + load_recents + "}\nvoid addRecent() {" + cap + "}\nvoid toggle() {" + toggle + "}\n};\n"
        source.write_text(r'''
#include "TrussC.h"
#include "ProjectHub.h"
#include "GeneratedFile.h"
#include "BuildPreferences.h"
#include "EmbeddedFonts.h"
namespace gui2::embeddedFonts {
const Face InterRegular{nullptr, 0};
const Face InterSemiBold{nullptr, 0};
const Face JetBrainsMonoRegular{nullptr, 0};
const Face JetBrainsMonoMedium{nullptr, 0};
}
#include <fstream>
#include <iostream>
void writeGeneratedFile(const std::filesystem::path& path, const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
}
void removeBuildDirectory(const std::filesystem::path& path) { std::filesystem::remove_all(path); }
''' + fixture + r'''
int main(int argc, char** argv) {
    if (argc != 4) return 2;
    const std::string mode = argv[1];
    if (mode == "preferences") {
        // A legacy per-project HEALTH entry is ignored and dropped on save.
        PreferencesFixture first;
        first.preferences["healthOpen"] = tc::Json{{argv[3], false}};
        first.project.path = argv[3];
        first.load();
        const bool legacyIgnored = first.healthOpen;
        first.toggle();
        const bool toggledClosed = !first.healthOpen;
        first.savePreferences();
        PreferencesFixture second;
        std::ifstream(projectHub::preferencesPath()) >> second.preferences;
        second.project.path = argv[3];
        second.load();
        std::cout << tc::Json{{"legacyIgnored", legacyIgnored}, {"toggledClosed", toggledClosed},
            {"reopenedOpen", second.healthOpen}, {"keyDropped", !second.preferences.contains("healthOpen")}};
    } else if (mode == "build_jobs") {
        PreferencesFixture first;
        Json values = Json::array();
        for (const Json& value : Json::array({nullptr, false, "2", 2.5, -1, 0, 257,
                                             18446744073709551615ull, 1, 2, 7, 256})) {
            first.preferences["buildJobs"] = value;
            values.push_back(first.buildInput().jobs);
        }
        first.setBuildJobs(7);
        PreferencesFixture second;
        std::ifstream(projectHub::preferencesPath()) >> second.preferences;
        const int restored = second.buildInput().jobs;
        second.project.path = "another-project";
        const int otherProject = second.buildInput().jobs;
        second.setBuildJobs(0);
        PreferencesFixture third;
        std::ifstream(projectHub::preferencesPath()) >> third.preferences;
        std::cout << Json{{"values", values}, {"restored", restored}, {"otherProject", otherProject},
            {"auto", third.buildInput().jobs}, {"keyDropped", !third.preferences.contains("buildJobs")}};
    } else if (mode == "monitor_tab") {
        // The tab is kept for the session only: saved keys are ignored and dropped.
        PreferencesFixture legacy;
        legacy.preferences["profilerTab"] = true;
        legacy.preferences["monitorTab"] = 2;
        legacy.loadRecents();
        const int ignored = legacy.monitorTab;
        legacy.monitorTab = 2;
        legacy.savePreferences();
        PreferencesFixture restored;
        std::ifstream(projectHub::preferencesPath()) >> restored.preferences;
        restored.loadRecents();
        std::cout << tc::Json{{"ignored", ignored}, {"restored", restored.monitorTab},
            {"keysDropped", !restored.preferences.contains("profilerTab") && !restored.preferences.contains("monitorTab")}};
    } else if (mode == "structure_links") {
        PreferencesFixture first;
        first.loadRecents();
        const bool defaultOff = !first.structurePaneState.allLinks;
        first.structurePaneState.allLinks = true;
        first.savePreferences();
        PreferencesFixture second;
        std::ifstream(projectHub::preferencesPath()) >> second.preferences;
        second.loadRecents();
        const bool restoredOn = second.structurePaneState.allLinks;
        second.structurePaneState.allLinks = false;
        second.savePreferences();
        PreferencesFixture third;
        std::ifstream(projectHub::preferencesPath()) >> third.preferences;
        third.loadRecents();
        std::cout << tc::Json{{"defaultOff", defaultOff}, {"restoredOn", restoredOn},
            {"restoredOff", !third.structurePaneState.allLinks}};
    } else if (mode == "recents") {
        PreferencesFixture first;
        for (int i = 0; i < 25; ++i) {
            first.project.path = std::to_string(i);
            first.addRecent();
        }
        first.preferences["appearance"] = "dark";
        first.savePreferences();
        PreferencesFixture second;
        std::ifstream(projectHub::preferencesPath()) >> second.preferences;
        second.loadRecents();
        PreferencesFixture third;
        for (int i = 0; i < 25; ++i) third.preferences["recents"].push_back(std::to_string(i));
        third.loadRecents();
        std::cout << tc::Json{{"selected", first.recents}, {"loaded", third.recents},
            {"roundtrip", second.recents}, {"appearanceDropped", !second.preferences.contains("appearance")}};
    } else if (mode == "create" || mode == "create-web") {
        ProjectSettings settings;
        settings.tcRoot = argv[2];
        settings.generateWebBuild = mode == "create-web";
        settings.ideType = IdeType::CMakeOnly;
        auto result = projectHub::create(argv[3], settings);
        std::cout << tc::Json{{"success", result.success}, {"error", result.failureReason}};
    } else if (mode == "update-web") {
        projectOps::UpdateInput input;
        input.projectPath = argv[3];
        input.tcRoot = argv[2];
        input.flags.web = true;
        auto result = projectOps::update(input);
        std::cout << tc::Json{{"success", result.success}, {"error", result.failureReason}, {"logs", result.logLines}};
    } else if (mode == "copy" || mode == "copy-skip-list" || mode == "copy-local") {
        projectOps::CopyInput input;
        input.sourcePath = argv[3];
        input.destinationPath = std::string(argv[3]) + "-copy";
        if (mode != "copy-local") input.tcRoot = argv[2];
        input.keepSettings = true;
        input.noGit = mode != "copy";
        std::vector<std::string> logs;
        auto result = projectOps::copyProject(input, [&](const std::string& message, projectOps::MessageKind) {
            logs.push_back(message);
        });
        std::cout << tc::Json{{"success", result.success}, {"error", result.failureReason}, {"logs", logs}};
    } else if (mode == "store-type") {
        trusscliBuild::storeNativeBuildType(argv[3], argv[2]);
        auto state = readPresetState(argv[3]);
        std::cout << tc::Json{{"type", state.buildType}};
    } else if (mode == "documents") {
        std::cout << tc::Json{{"path", tc::pathToUtf8(projectHub::documentsDirectory())},
            {"checkout", projectHub::defaultIsFramework(argv[3])}};
    } else {
        auto result = projectHub::inspect(argv[3], argv[2]);
        std::cout << tc::Json{{"error", result.error}, {"path", result.path}, {"name", result.name},
            {"root", result.root}, {"pin", result.pin}, {"local", result.localRoot},
            {"missing", result.missing}, {"addons", result.addons}, {"diagnostics", result.diagnostics}};
    }
}
''', encoding="utf-8")
        cls.driver = scratch / "driver"
        sources = ["ProjectGenerator", "ProjectOps", "ProjectState", "IdeHelper",
                   "VsDetector", "AddonVersions", "TrussCVersion", "ProcessCapture"]
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread",
                        "-Wall", "-Wextra", "-Werror", "-include", str(scratch / "TrussC.h"),
                        "-I", str(scratch), "-I", str(ROOT / "core/include"),
                        "-I", str(ROOT / "tools/trusscli/src"), "-I", str(ROOT / "tools/trusscli/src/hub"),
                        str(source), str(ROOT / "tools/trusscli/src/hub/ProjectHub.cpp"),
                        *[str(ROOT / "tools/trusscli/src" / (name + ".cpp")) for name in sources],
                        "-o", str(cls.driver)] + (["-lobjc"] if sys.platform == "darwin" else []), check=True)

    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="gui2-project-")
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name).resolve()
        self.framework = self.base / "framework"
        (self.framework / "core/cmake").mkdir(parents=True)
        (self.framework / "core/cmake/trussc_app.cmake").touch()
        template = self.framework / "examples/templates/emptyExample"
        (template / "src").mkdir(parents=True)
        (template / "src/tcApp.cpp").write_text("// empty template\n", encoding="utf-8")
        (template / "CMakeLists.txt").write_text("# TRUSSC_DIR\n", encoding="utf-8")
        self.project = self.base / "光の実験"
        self.env = dict(os.environ, HOME=str(self.base), USERPROFILE=str(self.base),
                        XDG_CONFIG_HOME=str(self.base / ".config"))

    def call(self, mode, path=None, fallback=None):
        result = subprocess.run([str(self.driver), mode, str(fallback or self.framework), str(path or self.project)],
                                env=self.env, check=True, capture_output=True, text=True, encoding="utf-8")
        return json.loads(result.stdout)

    def snapshot(self):
        return {str(p.relative_to(self.base)): p.read_bytes()
                for p in self.base.rglob("*") if p.is_file()}

    def test_health_open_is_not_remembered(self):
        self.assertEqual(self.call("preferences"), {
            "legacyIgnored": True, "toggledClosed": True,
            "reopenedOpen": True, "keyDropped": True})
        saved = json.loads((self.base / ".trussc/gui2.json").read_text(encoding="utf-8"))
        self.assertNotIn("healthOpen", saved)

    def test_build_jobs_reaches_build_input_and_roundtrips(self):
        self.assertEqual(self.call("build_jobs"), {
            "values": [0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 7, 256],
            "restored": 7, "otherProject": 7, "auto": 0, "keyDropped": True})
        gui = (ROOT / "tools/trusscli/src/hub/main.cpp").read_text(encoding="utf-8")
        # RUN/build (including all targets and clean retries) and Pack use the same input.
        self.assertEqual(gui.count("input.build = buildInput();"), 2)
        self.assertNotIn("input.build.update = updateInput();", gui)

    def test_cli_ignores_hub_build_jobs(self):
        cli = os.environ.get("TRUSSCLI")
        if not cli:
            self.skipTest("TRUSSCLI is not set")
        self.assertTrue(self.call("create")["success"])
        preferences = self.base / ".trussc/gui2.json"
        preferences.parent.mkdir(exist_ok=True)
        outputs = []
        for saved in ({}, {"buildJobs": 2}):
            preferences.write_text(json.dumps(saved), encoding="utf-8")
            result = subprocess.run([cli, "build", "-p", str(self.project), "--dry-run"],
                                    env=self.env, capture_output=True, text=True, encoding="utf-8")
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertNotIn("(-j)", result.stdout)
            self.assertRegex(result.stdout, r"--parallel=[1-9][0-9]*")
            # Auto recomputes from free memory, which may change between invocations.
            outputs.append(re.sub(r"(CMAKE_BUILD_PARALLEL_LEVEL=|--parallel=)[0-9]+",
                                  r"\1<AUTO>", result.stdout))
        self.assertEqual(outputs[0], outputs[1])

    def test_monitor_tab_starts_on_console(self):
        self.assertEqual(self.call("monitor_tab"), {
            "ignored": 0, "restored": 0, "keysDropped": True})

    def test_recents_limit_and_appearance_dropped(self):
        result = self.call("recents")
        self.assertEqual(result["selected"], [str(i) for i in range(24, 4, -1)])
        self.assertEqual(result["roundtrip"], result["selected"])
        self.assertEqual(result["loaded"], [str(i) for i in range(20)])
        self.assertTrue(result["appearanceDropped"])

    def test_structure_all_links_roundtrip(self):
        self.assertEqual(self.call("structure_links"), {
            "defaultOff": True, "restoredOn": True, "restoredOff": True})

    def test_create_unicode_and_inspect_without_writes(self):
        self.assertTrue(self.call("create")["success"])
        self.assertTrue((self.project / "src/tcApp.cpp").exists())
        self.assertFalse((self.base / "____").exists())
        before = self.snapshot()
        selected = self.call("inspect")
        self.assertEqual(selected["error"], "")
        self.assertEqual(selected["name"], "光の実験")
        self.assertEqual(selected["path"], str(self.project))
        self.assertEqual(selected["root"], str(self.framework))
        self.assertEqual(self.snapshot(), before)
        self.assertFalse(self.call("create")["success"])
        self.assertEqual(self.snapshot(), before)

    @unittest.skipUnless(sys.platform == "linux", "POSIX fake CMake")
    def test_web_selection_defers_sdk_without_warning(self):
        commands = self.base / "commands"
        commands.mkdir()
        cmake = commands / "cmake"
        calls = self.base / "cmake-calls"
        cmake.write_text('#!/bin/sh\nprintf "%s\\n" "$*" >> "' + str(calls) + '"\nexit 0\n', encoding="utf-8")
        cmake.chmod(0o755)
        self.env.update(EMSDK="", PATH=str(commands) + ":/usr/bin:/bin",
                        TRUSSC_CACHE_DIR=str(self.base / "sdk-cache"))
        for mode in ("create-web", "update-web"):
            report = self.call(mode)
            self.assertTrue(report["success"], report)
            self.assertNotIn("Emscripten", "\n".join(report.get("logs", [])))
            self.assertNotIn("--preset web", calls.read_text(encoding="utf-8") if calls.exists() else "")
            data = json.loads((self.project / "CMakePresets.json").read_text(encoding="utf-8"))
            self.assertTrue(any(p["name"] == "web" for p in data["configurePresets"]))
            self.assertFalse((self.project / "build-web").exists())
            self.assertFalse((self.base / "sdk-cache/emsdk").exists())

    def prepare_copy_source(self):
        (self.framework / "core/cmake/trussc_app.cmake").write_text(
            'macro(trussc_app)\nendmacro()\n', encoding="utf-8")
        self.assertTrue(self.call("create")["success"])
        presets = self.project / "CMakePresets.json"
        data = json.loads(presets.read_text(encoding="utf-8"))
        data["vendor"]["trussc"]["ide"] = "cursor"
        data["vendor"]["trussc"]["graphics"] = "vulkan"
        data["configurePresets"].extend([
            {"name": "web", "cacheVariables": {"TC_WEB_BACKEND": "GLES3"}},
            {"name": "android"}])
        presets.write_text(json.dumps(data), encoding="utf-8")
        (self.project / "notes.txt").write_text("keep me", encoding="utf-8")
        (self.project / "bin/data").mkdir(parents=True, exist_ok=True)
        (self.project / "bin/data/asset.txt").write_text("asset", encoding="utf-8")
        (self.project / "build-generated").mkdir()
        (self.project / "build-generated/cache").touch()
        return Path(str(self.project) + "-copy")

    def assert_copy_settings(self, destination):
        data = json.loads((destination / "CMakePresets.json").read_text(encoding="utf-8"))
        self.assertEqual(data["vendor"]["trussc"]["ide"], "cursor")
        self.assertEqual(data["vendor"]["trussc"]["graphics"], "vulkan")
        presets = {entry["name"]: entry for entry in data["configurePresets"]}
        self.assertIn("android", presets)
        self.assertEqual(presets["web"]["cacheVariables"]["TC_WEB_BACKEND"], "GLES3")
        self.assertTrue((destination / ".vscode/settings.json").exists())
        self.assertEqual((destination / "notes.txt").read_text(encoding="utf-8"), "keep me")
        self.assertEqual((destination / "bin/data/asset.txt").read_text(encoding="utf-8"), "asset")
        self.assertFalse((destination / "build-generated").exists())

    def test_copy_non_git_keeps_settings_and_refuses_existing_destination(self):
        destination = self.prepare_copy_source()
        result = self.call("copy-skip-list")
        self.assertTrue(result["success"], result)
        self.assert_copy_settings(destination)
        before = self.snapshot()
        result = self.call("copy-skip-list")
        self.assertFalse(result["success"])
        self.assertIn("already exists", result["error"])
        self.assertEqual(self.snapshot(), before)

    def test_copy_regeneration_failure_keeps_files_and_names_missing_addons(self):
        destination = self.prepare_copy_source()
        (self.project / "addons.make").write_text("tcxMissingOne\ntcxMissingTwo\n", encoding="utf-8")
        presets = self.project / "CMakePresets.json"
        data = json.loads(presets.read_text(encoding="utf-8"))
        data["configurePresets"] = []
        presets.write_text(json.dumps(data), encoding="utf-8")
        (self.framework / "core/cmake/trussc_app.cmake").write_text(
            'message(FATAL_ERROR "addon resolution fixture failure")\n', encoding="utf-8")
        result = self.call("copy-skip-list")
        self.assertFalse(result["success"], result)
        self.assertTrue((destination / "src/tcApp.cpp").exists())
        warning = next(message for message in result["logs"] if message.startswith("Warning:"))
        self.assertIn("tcxMissingOne", warning.splitlines()[0])
        self.assertIn("tcxMissingTwo", warning.splitlines()[0])
        self.assertIn("CMake configure failed", result["error"])
        self.assertNotIn("Warning:", result["error"])

    @unittest.skipUnless(shutil.which("git"), "requires git")
    def test_copy_git_respects_ignore_and_keeps_tracked_and_untracked(self):
        destination = self.prepare_copy_source()
        (self.project / ".gitignore").write_text(
            "build*/\nbin/\nCMakePresets.json\n.vscode/\nignored.txt\n", encoding="utf-8")
        (self.project / "ignored.txt").touch()
        subprocess.run(["git", "init", str(self.project)], check=True, capture_output=True)
        subprocess.run(["git", "-C", str(self.project), "add", "src", "bin/data/asset.txt", "-f"],
                       check=True, capture_output=True)
        result = self.call("copy")
        self.assertTrue(result["success"], result)
        self.assert_copy_settings(destination)
        self.assertFalse((destination / "ignored.txt").exists())
        self.assertFalse((destination / ".git").exists())

    def test_copy_preserves_local_sources_and_ignored_version_pin(self):
        for mode in ("copy-skip-list", "copy", "copy-local"):
            with self.subTest(mode=mode):
                destination = self.prepare_copy_source()
                (self.framework / "core/cmake/use_addon.cmake").write_text(
                    "# TRUSSC_ADDON_PATHS\n", encoding="utf-8")
                presets_file = self.project / "CMakePresets.json"
                data = json.loads(presets_file.read_text(encoding="utf-8"))
                local_addon = self.base / "local-addon"
                local_addon.mkdir(exist_ok=True)
                (local_addon / "addon.json").write_text('{"name":"tcxLocal"}', encoding="utf-8")
                data["vendor"]["trussc"]["localPath"] = "../framework"
                data["vendor"]["trussc"]["addonLocalPaths"] = {"tcxLocal": "../local-addon"}
                presets_file.write_text(json.dumps(data), encoding="utf-8")
                (self.project / "addons.make").write_text("tcxLocal\n", encoding="utf-8")
                (self.project / ".trussc-version").write_text("v1.2.3\n", encoding="utf-8")
                if mode == "copy":
                    (self.project / ".gitignore").write_text("CMakePresets.json\n.trussc-version\n", encoding="utf-8")
                    subprocess.run(["git", "init", str(self.project)], check=True, capture_output=True)
                result = self.call(mode)
                self.assertTrue(result["success"], result)
                copied = json.loads((destination / "CMakePresets.json").read_text(encoding="utf-8"))
                self.assertEqual(copied["vendor"]["trussc"]["localPath"], str(self.framework))
                self.assertEqual(copied["vendor"]["trussc"]["addonLocalPaths"], {"tcxLocal": str(local_addon)})
                self.assertEqual(copied["vendor"]["trussc"]["addonPaths"]["tcxLocal"], str(local_addon))
                self.assertEqual((destination / ".trussc-version").read_text(encoding="utf-8"), "v1.2.3\n")
                shutil.rmtree(destination)
                shutil.rmtree(self.project)

    def test_shared_build_type_storage_is_read_by_cli(self):
        self.assertTrue(self.call("create")["success"])
        cli = Path(os.environ.get("TRUSSCLI", ROOT / ("tools/trusscli/bin/trusscli" + EXE)))
        for value in ("Debug", "Release", "RelWithDebInfo"):
            with self.subTest(value=value):
                self.assertEqual(self.call("store-type", fallback=value)["type"], value)
                data = json.loads((self.project / "CMakePresets.json").read_text(encoding="utf-8"))
                if value == "RelWithDebInfo":
                    self.assertNotIn("buildType", data["vendor"]["trussc"])
                else:
                    self.assertEqual(data["vendor"]["trussc"]["buildType"], value)
                if cli.is_file():
                    result = subprocess.run([str(cli), "build", "-p", str(self.project), "--dry-run"],
                                            env=self.env, capture_output=True, text=True, encoding="utf-8")
                    self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                    self.assertIn("Config: " + value + ",", result.stdout)

    def test_inspect_walks_up_from_nested_source(self):
        self.assertTrue(self.call("create")["success"])
        nested = self.project / "src" / "nested"
        nested.mkdir()
        selected = self.call("inspect", nested)
        self.assertEqual(selected["error"], "")
        self.assertEqual(selected["path"], str(self.project))

    def test_inspect_uses_generated_preset_root_before_gui_fallback(self):
        self.assertTrue(self.call("create")["success"])
        other = self.base / "other-framework"
        (other / "core/cmake").mkdir(parents=True)
        (other / "core/cmake/trussc_app.cmake").touch()
        before = self.snapshot()
        selected = self.call("inspect", fallback=other)
        self.assertEqual(selected["error"], "")
        self.assertEqual(selected["pin"], "")
        self.assertEqual(selected["local"], "")
        self.assertEqual(selected["root"], str(self.framework))
        self.assertEqual(self.snapshot(), before)

    def test_inspect_intree_root_before_unrelated_gui_fallback(self):
        for relative in ("examples/graphics/sample", "addons/tcxBundled/example"):
            self.project = self.framework / relative
            self.assertTrue(self.call("create")["success"])
            addon = self.framework / "addons/tcxBundled"
            addon.mkdir(parents=True, exist_ok=True)
            (addon / "addon.json").write_text('{}', encoding="utf-8")
            (self.project / "addons.make").write_text("tcxBundled\n", encoding="utf-8")
            data = json.loads((self.project / "CMakePresets.json").read_text(encoding="utf-8"))
            for preset in data["configurePresets"]:
                self.assertNotIn("TRUSSC_DIR", preset.get("cacheVariables", {}))
            other = self.base / "other-framework"
            (other / "core/cmake").mkdir(parents=True, exist_ok=True)
            (other / "core/cmake/trussc_app.cmake").touch()
            before = self.snapshot()
            selected = self.call("inspect", fallback=other)
            self.assertEqual(selected["root"], str(self.framework))
            self.assertEqual(selected["addons"], ["tcxBundled"])
            self.assertEqual(selected["missing"], [])
            self.assertEqual(selected["diagnostics"], [])
            self.assertEqual(self.snapshot(), before)
            # Explicit preset cores still win; an unresolved macro must not
            # silently select the enclosing tree instead of the Hub fallback.
            for core in (str(other / "core"),
                         {"type": "PATH", "value": "${sourceDir}/" + os.path.relpath(other / "core", self.project).replace("\\", "/")},
                         "$env{TRUSSCLI_FIXTURE_CORE}"):
                for preset in data["configurePresets"]:
                    preset.setdefault("cacheVariables", {})["TRUSSC_DIR"] = core
                (self.project / "CMakePresets.json").write_text(json.dumps(data), encoding="utf-8")
                before = self.snapshot()
                selected = self.call("inspect", fallback=other)
                self.assertEqual(selected["root"], str(other))
                self.assertEqual(self.snapshot(), before)

    def test_inspect_keeps_addon_specs_and_reports_uncached_sources(self):
        self.assertTrue(self.call("create")["success"])
        (self.project / "addons.make").write_text("# selected\nowner/tcxDemo@v1\n", encoding="utf-8")
        before = self.snapshot()
        selected = self.call("inspect")
        self.assertEqual(selected["addons"], ["owner/tcxDemo@v1"])
        self.assertTrue(selected["missing"] or selected["diagnostics"])
        self.assertEqual(self.snapshot(), before)

    def test_reject_nonproject_and_unrelated_cmake(self):
        self.project.mkdir()
        self.assertTrue(self.call("inspect")["error"])
        (self.project / "src").mkdir()
        (self.project / "CMakeLists.txt").write_text("project(unrelated)\n", encoding="utf-8")
        self.assertIn("Refusing", self.call("inspect")["error"])

    def test_missing_pin_and_broken_local_are_disclosed_without_fallback(self):
        self.assertTrue(self.call("create")["success"])
        (self.project / ".trussc-version").write_text("v99.99.99\n", encoding="utf-8")
        before = self.snapshot()
        selected = self.call("inspect")
        self.assertEqual(selected["pin"], "v99.99.99")
        self.assertTrue(selected["missing"])
        self.assertNotEqual(selected["root"], str(self.framework))
        self.assertEqual(self.snapshot(), before)
        presets = self.project / "CMakePresets.json"
        data = json.loads(presets.read_text(encoding="utf-8"))
        data["vendor"]["trussc"]["localPath"] = str(self.base / "absent")
        presets.write_text(json.dumps(data), encoding="utf-8")
        before = self.snapshot()
        selected = self.call("inspect")
        self.assertEqual(selected["root"], "")
        self.assertTrue(selected["diagnostics"])
        self.assertEqual(self.snapshot(), before)

    @unittest.skipUnless(os.name == "posix" and os.uname().sysname == "Linux", "Linux XDG resolver")
    def test_documents_xdg_and_framework_notice(self):
        config = self.base / ".config"
        config.mkdir()
        (config / "user-dirs.dirs").write_text('XDG_DOCUMENTS_DIR="$HOME/書類"\n', encoding="utf-8")
        self.assertEqual(self.call("documents")["path"], str(self.base / "書類"))
        (self.framework / "trusscli").touch()
        self.assertTrue(self.call("documents", self.framework)["checkout"])


class OpenCommand(unittest.TestCase):
    def test_invalid_paths_do_not_launch(self):
        cli = os.environ.get("TRUSSCLI")
        if not cli:
            self.skipTest("TRUSSCLI is not set")
        with tempfile.TemporaryDirectory(prefix="trusscli-open-") as temporary:
            missing = str(Path(temporary) / "missing")
            for args, expected in (([], "Usage: trusscli open <dir>"),
                                   ([missing], "does not exist"),
                                   ([temporary], "not inside a TrussC project")):
                result = subprocess.run([cli, "open", *args], capture_output=True, text=True, encoding="utf-8")
                self.assertEqual(result.returncode, 1)
                self.assertIn(expected, result.stdout + result.stderr)




class StructurePresentation(unittest.TestCase):
    def test_nodes_selector_and_themed_overview_tips(self):
        pane = (ROOT / "tools/trusscli/src/hub/StructurePane.cpp").read_text(encoding="utf-8")
        strings = (ROOT / "tools/trusscli/src/hub/Strings.h").read_text(encoding="utf-8")
        self.assertIn('{"structure.classes", "Nodes"}', strings)
        self.assertIn('{"structure.select_live_node", "Select live node"}', strings)
        self.assertNotIn('structure.both', strings + pane)
        self.assertIn('const char* links[] = {"structure.inheritance_links", "structure.contains_links"};', pane)
        self.assertIn('segmented(links, 2, state.classLinks)', pane)
        overview = pane.split('if (state.view == kStructureOverview) {', 1)[1].split('const bool classes', 1)[0]
        self.assertNotIn('SetTooltip', overview)
        self.assertIn('tooltip(row.threadDetails)', overview)
        self.assertIn('tooltip(part.node.empty() ? part.file : text("structure.select_live_node"))', overview)
        self.assertNotIn('state.classLinks !=', pane)
        self.assertIn('if (containsOnly && monitor->classGraphLive && focus >= 0)', pane)
        self.assertIn('if (containsOnly && monitor->classGraphLive) {', pane)


class WindowsRegressionStructure(unittest.TestCase):
    def test_build_type_reader_is_scoped_before_replacement(self):
        source = (ROOT / "tools/trusscli/src/BuildPreferences.h").read_text(encoding="utf-8")
        helper = source.split("inline void storeNativeBuildType(", 1)[1].split("// The --parallel", 1)[0]
        # Require a separate lexical scope: the reader dies before parsing or writing.
        self.assertIn('    {\n        ifstream file(path, ios::binary);', helper)
        self.assertIn('        contents = buffer.str();\n    }\n    auto updated = nlohmann::json::parse(contents);', helper)
        self.assertLess(helper.index('json::parse(contents)'), helper.index('writeGeneratedFile(path,'))



if __name__ == "__main__":
    unittest.main()
