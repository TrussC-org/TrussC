"""Shared addon API: offline inspection and local-repository mutation round trips."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import time
import tempfile
import unittest

import test_trusscli_addon_versions as addons
import test_trusscli_versions as versions

ROOT = Path(__file__).resolve().parents[3]


@unittest.skipIf(shutil.which(os.environ.get("CXX", "c++")) is None, "builds its driver with a GCC/Clang-style c++")
class AddonOperationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory(prefix="projectops-addons-driver-")
        cls.addClassCleanup(cls.build.cleanup)
        scratch = Path(cls.build.name)
        (scratch / "TrussC.h").write_text(
            '#pragma once\n#include <nlohmann/json.hpp>\n'
            '#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13\n'
            '#pragma GCC diagnostic ignored "-Wdangling-reference"\n#endif\n'
            'namespace tc { using Json = nlohmann::json; }\n', encoding="utf-8")
        gui = (ROOT / "tools/trusscli/src/hub/main.cpp").read_text(encoding="utf-8")
        picker_start = gui.index("            auto supported =")
        picker_end = gui.index("            auto visible =", picker_start)
        (scratch / "picker.h").write_text(
            'inline bool pickerSupported(const projectOps::AddonEntry& entry) {\n' +
            gui[picker_start:picker_end] + 'return supported(entry);\n}\n', encoding="utf-8")
        cls.driver = scratch / "driver"
        sources = ["ProjectAddons", "ProjectOps", "ProjectGenerator", "ProjectState",
                   "IdeHelper", "VsDetector", "AddonVersions", "TrussCVersion", "ProcessCapture"]
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        "-include", str(scratch / "TrussC.h"), "-I", str(scratch),
                        "-I", str(ROOT / "tools/trusscli/src"), "-I", str(ROOT / "core/include"),
                        str(ROOT / ".github/scripts/tests/projectops_addons_driver.cpp"),
                        *[str(ROOT / "tools/trusscli/src" / (name + ".cpp")) for name in sources],
                        "-o", str(cls.driver)], check=True)

    def setUp(self):
        versions.VersionTests.setUp(self)
        addons.setup_addon_fixture(self)
    git = versions.VersionTests.git
    advance = versions.VersionTests.advance
    registry_path = versions.VersionTests.registry_path
    cli = versions.VersionTests.cli
    commit_addon = addons.AddonVersionTests.commit_addon

    def operate(self, mode, *args, success=True):
        completed = subprocess.run([str(self.driver), str(self.source), str(self.project), mode,
                                    *map(str, args)], env=self.env, capture_output=True, text=True, check=True, encoding="utf-8")
        self.assertEqual(completed.stderr, "")
        report = json.loads(completed.stdout)
        if isinstance(report, dict) and "success" in report:
            self.assertEqual(report["success"], success, report)
        return report

    def vendor(self):
        return json.loads((self.project / "CMakePresets.json").read_text(encoding="utf-8"))["vendor"]["trussc"]

    def rows(self):
        return {entry["name"]: entry for entry in self.operate("list")}

    def test_platform_names_and_hub_picker_share_support_rule(self):
        (self.project / "addons.make").write_text("tcxBundled\n", encoding="utf-8")
        metadata = self.source / "addons/tcxBundled/addon.json"
        cases = [(None, True), ([], True), (["win"], False), (["osx"], False),
                 (["imaginary"], False), (["Linux"], False)]
        cases += [([name], name == versions.NATIVE)
                  for name in ("macos", "windows", "linux", "web", "ios", "android")]
        cases += [(["win", versions.NATIVE], True)]
        for platforms, expected in cases:
            with self.subTest(platforms=platforms):
                data = {} if platforms is None else {"platforms": platforms}
                metadata.write_text(json.dumps(data), encoding="utf-8")
                row = self.rows()["tcxBundled"]
                self.assertEqual(row["supported"], expected)
                self.assertEqual(row["pickerSupported"], expected)
        # A Pi's display name must never become a platform metadata token.
        gui = (ROOT / "tools/trusscli/src/hub/main.cpp").read_text(encoding="utf-8")
        picker = gui[gui.index("            auto supported ="):gui.index("            auto visible =")]
        self.assertNotIn("graphicsPlatform", picker)
        self.assertIn("addonSupportsCurrentPlatform", picker)

    def test_cached_platform_metadata_uses_shared_rule_and_warns(self):
        (self.project / "addons.make").write_text("alice/tcxAbsent@unfetched\n", encoding="utf-8")
        self.env["GIT_ALLOW_PROTOCOL"] = ""
        for data, expected, warning_count in (({}, True, 0), ({"platforms": []}, True, 0),
                ({"platforms": [versions.NATIVE]}, True, 0), ({"platforms": ["win"]}, False, 1)):
            with self.subTest(data=data):
                entry = dict(data, name="tcxAbsent", owner="alice")
                self.registry_path().write_text(json.dumps({"addons": [entry]}), encoding="utf-8")
                result = self.operate("list-diagnostics")
                row = result["rows"][0]
                self.assertEqual(row["supported"], expected)
                self.assertEqual(row["pickerSupported"], expected)
                self.assertEqual(len(result["warnings"]), warning_count)
                if warning_count:
                    self.assertIn("tcxAbsent", result["warnings"][0])
                    self.assertIn("'win'", result["warnings"][0])

    def test_local_override_warning_uses_addon_name(self):
        local = self.base / "arbitrary-checkout-directory"
        local.mkdir()
        (local / "addon.json").write_text('{"platforms": ["win"]}', encoding="utf-8")
        (self.project / "addons.make").write_text("tcxBundled\n", encoding="utf-8")
        presets = self.project / "CMakePresets.json"
        data = json.loads(presets.read_text(encoding="utf-8"))
        data["vendor"]["trussc"]["addonLocalPaths"] = {"tcxBundled": str(local)}
        presets.write_text(json.dumps(data), encoding="utf-8")
        result = self.operate("list-diagnostics")
        self.assertEqual(len(result["warnings"]), 1)
        self.assertIn("tcxBundled", result["warnings"][0])
        self.assertNotIn("arbitrary-checkout-directory", result["warnings"][0])

    def test_unknown_platform_warning_once_per_addon_per_command(self):
        (self.project / "addons.make").write_text("tcxBundled\n", encoding="utf-8")
        metadata = self.source / "addons/tcxBundled/addon.json"
        metadata.write_text(json.dumps({"platforms": ["win", "osx"]}), encoding="utf-8")
        for _ in range(2):
            result = self.operate("list-diagnostics")
            self.assertFalse(result["rows"][0]["supported"])
            self.assertEqual(len(result["warnings"]), 1, result)
            warning = result["warnings"][0]
            for part in ("tcxBundled", "'win'", "'osx'",
                         "accepted names: macos, windows, linux, web, ios, android"):
                self.assertIn(part, warning)
        for data in ({}, {"platforms": []}, {"platforms": [versions.NATIVE]}):
            metadata.write_text(json.dumps(data), encoding="utf-8")
            result = self.operate("list-diagnostics")
            self.assertTrue(result["rows"][0]["supported"])
            self.assertEqual(result["warnings"], [])

    def test_can_pull_addon_checks_git_marker_and_missing_folder(self):
        clone = self.source / "addons/tcxClone"
        (clone / ".git").mkdir(parents=True)
        self.assertEqual(self.operate("can-pull", "tcxClone"), {"enabled": True, "reason": ""})
        for name in ("tcxBundled", "tcxMissing"):
            self.assertEqual(self.operate("can-pull", name),
                             {"enabled": False, "reason": "Not a git clone"})
        self.env["PATH"] = str(self.project / "no-executables")
        self.assertEqual(self.operate("can-pull", "tcxClone"),
                         {"enabled": False, "reason": "Git not found"})

    def test_unknown_owner_advice_depends_on_operation(self):
        (self.project / "addons.make").write_text("tcxUnknownOwner\n", encoding="utf-8")
        update = self.operate("unknown-update", success=False)
        self.assertEqual(update["error"],
                         "unknown owner for addon tcxUnknownOwner; qualify it as owner/name in addons.make")
        build = self.operate("unknown-build", success=False)
        self.assertEqual(build["error"],
                         "unknown owner for addon tcxUnknownOwner; qualify owner/name or run `trusscli update`")

    def test_clean_all_removes_build_folders_and_generated_scripts(self):
        folders = ("build", "build-macos", "build-linux", "build-windows", "build-web",
                   "build-android", "xcode-ios")
        scripts = ("build-web.sh", "build-web.command", "build-web.bat")
        for folder in folders:
            directory = self.project / folder
            directory.mkdir(exist_ok=True)
            (directory / "sentinel").write_text("generated", encoding="utf-8")
        for script in scripts:
            (self.project / script).write_text("generated", encoding="utf-8")
        keep = self.project / "build-custom.sh"
        keep.write_text("user script", encoding="utf-8")
        before = (self.project / "CMakePresets.json").read_bytes()
        result = self.operate("clean")
        self.assertIn("Cleaned", result["message"])
        self.assertEqual(self.operate("clean")["message"], "Nothing to clean.")
        for name in (*folders, *scripts):
            self.assertFalse((self.project / name).exists(), name)
        self.assertTrue(keep.exists())
        self.assertEqual((self.project / "CMakePresets.json").read_bytes(), before)

    def test_pull_local_repository_and_cli_output(self):
        clone = self.source / "addons/tcxPull"
        self.git("clone", str(self.base / "remotes/alice/tcxFixture.git"), str(clone))
        self.env["GIT_ALLOW_PROTOCOL"] = "file"
        result = self.operate("pull", "tcxPull")
        self.assertIn("Already up to date.", "".join(result["logs"]))
        completed = subprocess.run([str(versions.CLI), "addon", "pull", "tcxPull",
                                    "--tc-root", str(self.source)], env=self.env,
                                   capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(completed.returncode, 0, completed.stderr)
        self.assertEqual(completed.stdout, "Pulling tcxPull ...\nAlready up to date.\n")
        self.assertEqual(completed.stderr, "")

    def test_pull_fast_forwards_from_local_bare_repository(self):
        remote = self.base / "remotes/alice/tcxFixture.git"
        clone = self.source / "addons/tcxPull"
        self.git("clone", str(remote), str(clone))
        (self.addon / "src/value.h").write_text("#define ADDON_VALUE 3\n", encoding="utf-8")
        self.commit_addon()
        self.git("-C", self.addon, "push", str(remote), "main")
        self.env["GIT_ALLOW_PROTOCOL"] = "file"
        self.operate("pull", "tcxPull")
        self.assertEqual((clone / "src/value.h").read_text(encoding="utf-8"), "#define ADDON_VALUE 3\n")

    def test_pull_failure_includes_git_diagnostic(self):
        broken = self.source / "addons/tcxBroken"
        broken.mkdir(parents=True)
        (broken / ".git").write_text("gitdir: missing-worktree\n", encoding="utf-8")
        result = self.operate("pull", "tcxBroken", success=False)
        # Older git says "not a git repository"; newer git names the bad gitfile instead.
        diagnostics = ("not a git repository", "gitfile does not point to a valid repository")
        self.assertTrue(any(text in result["error"] for text in diagnostics), result["error"])
        logs = "".join(result["logs"])
        self.assertTrue(any(text in logs for text in diagnostics), logs)
        self.assertEqual(self.operate("pull", "tcxMissing", success=False)["error"],
                         "  (not found) tcxMissing")
        self.assertIn("not a git repo, skipping", "".join(self.operate("pull", "tcxBundled")["logs"]))

    def test_effective_list_offline_without_writes(self):
        dep = self.source / "addons/tcxDependency"
        dep.mkdir()
        (dep / "addon.json").write_text('{"description":"dependency"}', encoding="utf-8")
        (self.source / "addons/tcxBundled/addon.json").write_text(
            '{"description":"bundled", "dependencies":["tcxDependency"], "platforms":["imaginary"]}', encoding="utf-8")
        self.operate("add", "alice/tcxFixture@v1")
        with (self.project / "addons.make").open("a", encoding="utf-8") as stream:
            stream.write("tcxBundled\nalice/tcxAbsent@unfetched\n")
        registry = self.registry_path()
        data = json.loads(registry.read_text(encoding="utf-8"))
        data["addons"].append({"name": "tcxAbsent", "owner": "alice", "description": "cached description"})
        registry.write_text(json.dumps(data), encoding="utf-8")
        # Git forbids every network protocol. Inspection must only read local data.
        self.env["GIT_ALLOW_PROTOCOL"] = ""
        def snapshot():
            return {str(p): (p.read_bytes(), p.stat().st_mtime_ns)
                    for root in (self.project, self.cache, registry.parent)
                    for p in root.rglob("*") if p.is_file()}
        before = snapshot()
        rows = self.rows()
        self.assertEqual(before, snapshot())
        bundled = rows["tcxBundled"]
        self.assertEqual((bundled["kind"], bundled["state"], bundled["explicit"]), (0, 0, True))
        self.assertFalse(bundled["supported"])
        self.assertEqual(bundled["platforms"], ["imaginary"])
        self.assertFalse(rows["tcxDependency"]["explicit"])
        self.assertEqual(rows["tcxDependency"]["requiredBy"], ["tcxBundled"])
        self.assertEqual(rows["tcxAbsent"]["state"], 1)
        self.assertEqual(rows["tcxAbsent"]["description"], "cached description")
        external = rows["tcxFixture"]
        self.assertEqual((external["owner"], external["ref"], external["displayRef"]), ("alice", "v1", "v1"))
        self.assertEqual(external["commit"], self.addon_initial)

    def test_cloned_addon_is_listed_offline(self):
        clone = self.source / "addons/tcxPrivate"
        (clone / ".git").mkdir(parents=True)
        (self.project / "addons.make").write_text("tcxPrivate\n", encoding="utf-8")
        self.env["GIT_ALLOW_PROTOCOL"] = ""
        report = self.operate("registry")
        self.assertEqual(report["cloned"], ["tcxPrivate"])
        self.assertNotIn("tcxPrivate", report["official"])
        self.assertEqual((self.rows()["tcxPrivate"]["kind"], self.rows()["tcxPrivate"]["state"]), (3, 0))

    @unittest.skipIf(sys.platform == "win32", "native configure needs Visual Studio on Windows")
    def test_add_retains_configure_output_once(self):
        presets = self.project / "CMakePresets.json"
        data = json.loads(presets.read_text(encoding="utf-8"))
        data["vendor"]["trussc"]["ide"] = "vscode"
        presets.write_text(json.dumps(data), encoding="utf-8")
        report = self.operate("add-configure", "tcxBundled")
        self.assertTrue(report["configure"])
        for output in report["configure"]:
            self.assertTrue(output)
            self.assertEqual(report["logs"].count(output), 1)
        self.assertTrue(report["logs"][0].startswith("Added 1 addon(s): tcxBundled"))
        # Ordinary update logs pass through both captures and appear only once.
        self.assertEqual(report["logs"].count("Project updated: " + str(self.project)), 1)

    def test_malformed_installed_metadata_keeps_names(self):
        names = []
        for cloned in (False, True):
            for suffix, text in (("Garbage", "broken json"), ("Array", "[]")):
                name = "tcx" + ("Clone" if cloned else "Official") + suffix
                names.append(name)
                path = self.source / "addons" / name
                path.mkdir()
                if cloned:
                    (path / ".git").mkdir()
                (path / "addon.json").write_text(text, encoding="utf-8")
        (self.project / "addons.make").write_text("\n".join(names) + "\n", encoding="utf-8")
        report = self.operate("registry")
        for name in names:
            self.assertIn(name, report["cloned" if "Clone" in name else "official"])
        rows = self.rows()
        for name in names:
            self.assertEqual(rows[name]["description"], "")
            self.assertEqual(rows[name]["platforms"], [])
            self.assertEqual(rows[name]["state"], 0)

    def test_invalid_listing_fields_are_ignored_per_addon(self):
        self.operate("add", "tcxBundled")
        metadata = self.source / "addons/tcxBundled/addon.json"
        presets = self.project / "CMakePresets.json"
        for locals_value in ({"tcxBundled": 42}, ["bad"], "bad"):
            data = json.loads(presets.read_text(encoding="utf-8"))
            data["vendor"]["trussc"]["addonLocalPaths"] = locals_value
            presets.write_text(json.dumps(data), encoding="utf-8")
            for platforms in (42, ["macos", 42]):
                metadata.write_text(json.dumps({"description": 42, "platforms": platforms}), encoding="utf-8")
                row = self.rows()["tcxBundled"]
                self.assertEqual(row["kind"], 0)
                self.assertEqual(row["description"], "")
                self.assertEqual(row["platforms"], ["macos"] if isinstance(platforms, list) else [])

    def test_process_timeout_is_enforced(self):
        started = time.monotonic()
        report = self.operate("process-timeout", success=False)
        self.assertTrue(report["timedOut"])
        self.assertLess(time.monotonic() - started, 4)

    @unittest.skipUnless(os.name == "posix", "fake git uses a POSIX script")
    def test_tag_timeout_and_noninteractive_environment(self):
        fake_bin = self.base / "fake-bin"
        fake_bin.mkdir()
        git = fake_bin / "git"
        git.write_text(f'#!{sys.executable}\nimport os, time\n'
                       'assert os.environ["GIT_TERMINAL_PROMPT"] == "0"\n'
                       'assert os.environ["GCM_INTERACTIVE"] == "never"\n'
                       'assert os.environ["GIT_ASKPASS"] == ""\n'
                       'assert os.environ["SSH_ASKPASS"] == ""\n'
                       'assert os.environ["GIT_SSH_COMMAND"] == "ssh -o BatchMode=yes -o ConnectTimeout=10"\n'
                       'time.sleep(10)\n', encoding="utf-8")
        git.chmod(0o755)
        self.env.pop("GIT_SSH_COMMAND", None)
        self.env["PATH"] = str(fake_bin) + os.pathsep + self.env["PATH"]
        self.env["TRUSSCLI_TEST_LSREMOTE_TIMEOUT"] = "1"
        started = time.monotonic()
        report = self.operate("tags", "alice", "tcxFixture", success=False)
        self.assertIn("timed out", report["error"])
        self.assertEqual(report["tags"], [])
        self.assertLess(time.monotonic() - started, 4)

    @unittest.skipUnless(os.name == "posix", "fake git uses a POSIX script")
    def test_tags_parse_stdout_only_and_preserve_ssh_override(self):
        fake_bin = self.base / "fake-bin"
        fake_bin.mkdir()
        git = fake_bin / "git"
        git.write_text(f'#!{sys.executable}\nimport os, sys\n'
                       'assert os.environ["GIT_SSH_COMMAND"] == "custom ssh"\n'
                       'print("warning", file=sys.stderr, flush=True)\n'
                       'print("abc refs/tags/v2")\n', encoding="utf-8")
        git.chmod(0o755)
        self.env["PATH"] = str(fake_bin) + os.pathsep + self.env["PATH"]
        self.env["GIT_SSH_COMMAND"] = "custom ssh"
        completed = subprocess.run([str(self.driver), str(self.source), str(self.project),
                                    "tags", "alice", "tcxFixture"], env=self.env,
                                   capture_output=True, text=True, check=True, encoding="utf-8")
        self.assertEqual(completed.stderr, "warning\n")
        report = json.loads(completed.stdout)
        self.assertTrue(report["success"])
        self.assertEqual(report["tags"], ["v2"])

    def test_ref_local_remove_round_trips(self):
        self.operate("add", "alice/tcxFixture")
        self.assertFalse(self.rows()["tcxFixture"]["pinned"])
        self.operate("ref", "tcxFixture", self.addon_initial[:9])
        self.assertIn("alice/tcxFixture@" + self.addon_initial, (self.project / "addons.make").read_text(encoding="utf-8"))
        row = self.rows()["tcxFixture"]
        self.assertEqual(row["displayRef"], self.addon_initial[:7])
        self.assertEqual(row["commit"], self.addon_initial)
        self.operate("ref", "tcxFixture", "v1")
        self.assertEqual(self.rows()["tcxFixture"]["ref"], "v1")
        self.operate("local", "tcxFixture", self.addon)
        row = self.rows()["tcxFixture"]
        self.assertEqual((row["kind"], row["state"], row["ref"]), (2, 0, "v1"))
        self.assertEqual(row["localPath"], self.addon.as_posix())
        self.assertEqual(self.vendor()["addonLocalPaths"]["tcxFixture"], self.addon.as_posix())
        self.operate("local", "tcxFixture", "")
        self.assertNotIn("tcxFixture", self.vendor()["addonLocalPaths"])
        self.assertEqual(self.rows()["tcxFixture"]["kind"], 1)
        self.operate("ref", "tcxFixture", "")
        self.assertIn("alice/tcxFixture\n", (self.project / "addons.make").read_text(encoding="utf-8"))
        self.assertTrue(self.vendor()["addonPaths"]["tcxFixture"].endswith("/HEAD"))
        self.operate("remove", "tcxFixture")
        self.assertEqual(self.rows(), {})
        self.assertNotIn("tcxFixture", self.vendor()["addonPaths"])
        self.assertEqual(self.vendor()["addonOrder"], "")

    def test_missing_local_and_uncached_forms(self):
        self.operate("local", "tcxLocal", self.addon)
        shutil.rmtree(self.addon)
        self.assertEqual(self.rows()["tcxLocal"]["state"], 2)
        for selection in ("tcxFixture", "tcxFixture@not-cached", "alice/tcxFixture", "alice/tcxFixture@not-cached"):
            with self.subTest(selection=selection):
                (self.project / "addons.make").write_text(selection + "\n", encoding="utf-8")
                self.assertEqual(self.rows()["tcxFixture"]["state"], 1)

        (self.project / "addons.make").write_text("alice/tcxFixture@abcdef123\n", encoding="utf-8")
        self.assertEqual(self.rows()["tcxFixture"]["displayRef"], "abcdef1")

    def test_installed_metadata_supplies_owner_offline(self):
        installed = self.source / "addons/tcxFixture"
        (installed / ".git").mkdir(parents=True)
        (installed / "addon.json").write_text(json.dumps({"url": "https://github.com/alice/tcxFixture.git"}), encoding="utf-8")
        self.registry_path().unlink()
        (self.project / "addons.make").write_text("tcxFixture@uncached\n", encoding="utf-8")
        row = self.rows()["tcxFixture"]
        self.assertEqual((row["owner"], row["state"]), ("alice", 1))

    def test_official_ref_rejection_registry_and_tags(self):
        self.operate("add", "tcxBundled")
        before = (self.project / "addons.make").read_bytes()
        report = self.operate("ref", "tcxBundled", "v1", success=False)
        self.assertEqual(report["error"], "bundled addon tcxBundled cannot use @ref; its version follows TrussC")
        self.assertEqual(before, (self.project / "addons.make").read_bytes())
        report = self.operate("registry")
        self.assertEqual(report["official"], ["tcxBundled"])
        self.assertNotEqual(report["mtime"], 0)
        self.assertEqual(self.operate("tags", "alice", "tcxFixture")["tags"], ["v1"])

    @unittest.skipUnless(os.name == "posix", "fake curl uses a POSIX script")
    def test_explicit_registry_refresh_accepts_empty_registry(self):
        import sys
        fake_bin = self.base / "fake-bin"
        fake_bin.mkdir()
        marker = self.base / "curl-called"
        curl = fake_bin / "curl"
        curl.write_text(f'#!{sys.executable}\nimport os, pathlib\n'
                        'pathlib.Path(os.environ["CURL_CALLED"]).touch()\n'
                        'import json; print(json.dumps({"addons": []}))\n', encoding="utf-8")
        curl.chmod(0o755)
        self.env["CURL_CALLED"] = str(marker)
        self.env["PATH"] = str(fake_bin) + os.pathsep + self.env["PATH"]
        self.operate("registry")
        self.assertFalse(marker.exists())
        self.operate("refresh-registry")
        self.assertTrue(marker.exists())
        self.assertEqual(json.loads(self.registry_path().read_text(encoding="utf-8")), {"addons": []})
        self.assertEqual(self.operate("registry")["count"], 0)

    @unittest.skipUnless(os.name == "posix", "fake curl uses a POSIX script")
    def test_invalid_registry_download_preserves_cache(self):
        fake_bin = self.base / "fake-bin"
        fake_bin.mkdir()
        curl = fake_bin / "curl"
        curl.write_text(f'#!{sys.executable}\nimport sys\n'
                        'assert sys.argv[1:6] == ["-sfL", "--connect-timeout", "10", "--max-time", "60"]\n'
                        'print(__import__("os").environ["FAKE_REGISTRY_TEXT"])\n', encoding="utf-8")
        curl.chmod(0o755)
        self.env["PATH"] = str(fake_bin) + os.pathsep + self.env["PATH"]
        cache = self.registry_path()
        before = (cache.read_bytes(), cache.stat().st_mtime_ns)
        for text in ("<html>", "[]", '{"addons": {}}'):
            self.env["FAKE_REGISTRY_TEXT"] = text
            report = self.operate("refresh-registry", success=False)
            self.assertIn("could not fetch addon registry", "\n".join(report["logs"]))
            self.assertEqual((cache.read_bytes(), cache.stat().st_mtime_ns), before)
            cli = subprocess.run([str(versions.CLI), "addon", "list", "--remote", "-p", str(self.project)],
                                 env=self.env, capture_output=True, text=True, timeout=10, encoding="utf-8")
            self.assertIn("could not fetch addon registry", cli.stdout + cli.stderr)
            self.assertEqual((cache.read_bytes(), cache.stat().st_mtime_ns), before)

    def test_dependency_download_policy_and_external_required_by(self):
        remote = self.base / "remotes/alice/tcxChild.git"
        self.git("clone", "--bare", self.addon, remote)
        self.metadata["dependencies"] = ["tcxChild@v1"]
        (self.addon / "addon.json").write_text(json.dumps(self.metadata), encoding="utf-8")
        self.commit_addon()
        self.git("-C", self.base / "remotes/alice/tcxFixture.git", "fetch", str(self.addon), "+refs/heads/*:refs/heads/*")
        registry = json.loads(self.registry_path().read_text(encoding="utf-8"))
        registry["addons"].append({"name": "tcxChild", "owner": "alice", "url": remote.as_uri()})
        self.registry_path().write_text(json.dumps(registry), encoding="utf-8")
        self.operate("add-no-deps", "alice/tcxFixture", success=False)
        self.assertFalse((self.cache / "repos/alice/tcxChild.git").exists())
        self.assertNotIn("tcxFixture", (self.project / "addons.make").read_text(encoding="utf-8"))
        self.operate("add", "alice/tcxFixture")
        child = self.rows()["tcxChild"]
        self.assertEqual((child["kind"], child["state"], child["explicit"]), (1, 0, False))
        self.assertEqual(child["ref"], "v1")
        self.assertEqual(child["requiredBy"], ["tcxFixture"])
        # Inspection reports disappeared bundled directories from saved resolution.
        self.operate("add", "tcxBundled")
        shutil.rmtree(self.source / "addons/tcxBundled")
        self.assertEqual(self.rows()["tcxBundled"]["state"], 2)

    @unittest.skipUnless(os.environ.get("TRUSSCLI_BASELINE"), "optional byte comparison with a pre-change CLI")
    def test_cli_bytes_match_baseline(self):
        import sys
        fake_bin = self.base / "fake-bin"
        fake_bin.mkdir()
        curl = fake_bin / "curl"
        curl.write_text(f'#!{sys.executable}\nimport os, pathlib\n'
                        'print(pathlib.Path(os.environ["FAKE_REGISTRY"]).read_text(), end="")\n', encoding="utf-8")
        curl.chmod(0o755)
        self.env["PATH"] = str(fake_bin) + os.pathsep + self.env["PATH"]
        self.env["FAKE_REGISTRY"] = str(self.registry_path())
        baseline = os.environ["TRUSSCLI_BASELINE"]
        current = str(versions.CLI)
        self.cli("update")
        snapshot = self.base / "project-snapshot"
        shutil.copytree(self.project, snapshot)
        cases = [
            ["addon", "add", "--help"], ["addon", "remove", "--help"],
            ["addon", "add-local", "--help"], ["addon", "add"],
            ["addon", "add", "--unknown"], ["addon", "remove", "--path"],
            ["addon", "list"], ["addon", "list", "--names"],
            ["addon", "list", "--remote"],
            ["addon", "list", "--names", "--remote", "--cached"],
            ["addon", "search", "Fixture"], ["addon", "search", "not-found"],
            ["addon", "add", "tcxBundled"], ["addon", "remove", "tcxUnknown"],
            ["addon", "add-local", "tcxFixture", str(self.addon)],
        ]
        for args in cases:
            with self.subTest(args=args):
                results = []
                for binary in (baseline, current):
                    shutil.rmtree(self.project)
                    shutil.copytree(snapshot, self.project)
                    result = subprocess.run([binary, *args, "-p", str(self.project)],
                                            env=self.env, capture_output=True, check=False)
                    results.append((result.returncode, result.stdout, result.stderr))
                if args == ["addon", "add", "tcxBundled"]:
                    # Intended change: add reports what it added, like remove.
                    added = b"Added 1 addon(s): tcxBundled\n"
                    self.assertTrue(results[1][1].startswith(added))
                    results[1] = (results[1][0], results[1][1][len(added):], results[1][2])
                self.assertEqual(results[0], results[1])

    def test_refresh_only_selected_unpinned_external(self):
        self.operate("add", "alice/tcxFixture")
        old = self.rows()["tcxFixture"]["commit"]
        (self.addon / "src/value.h").write_text('#define ADDON_VALUE 3\n', encoding="utf-8")
        self.commit_addon()
        latest = self.git("-C", self.addon, "rev-parse", "HEAD").strip()
        self.git("-C", self.base / "remotes/alice/tcxFixture.git", "fetch", str(self.addon), "+refs/heads/*:refs/heads/*")
        self.operate("refresh", "tcxOther")
        self.assertEqual(self.rows()["tcxFixture"]["commit"], old)
        self.operate("refresh", "tcxFixture")
        self.assertEqual(self.rows()["tcxFixture"]["commit"], latest)
        self.operate("ref", "tcxFixture", "v1")
        self.operate("refresh")
        self.assertEqual(self.rows()["tcxFixture"]["commit"], self.addon_initial)


if __name__ == "__main__":
    unittest.main()
