"""Shared addon API: offline inspection and local-repository mutation round trips."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

import test_trusscli_addon_versions as addons
import test_trusscli_versions as versions

ROOT = Path(__file__).resolve().parents[3]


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
        cls.driver = scratch / "driver"
        sources = ["ProjectAddons", "ProjectOps", "ProjectGenerator", "ProjectState",
                   "IdeHelper", "VsDetector", "AddonVersions", "TrussCVersion", "ProcessCapture"]
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        "-include", str(scratch / "TrussC.h"), "-I", str(scratch),
                        "-I", str(ROOT / "tools/src"), "-I", str(ROOT / "core/include"),
                        str(ROOT / ".github/scripts/tests/projectops_addons_driver.cpp"),
                        *[str(ROOT / "tools/src" / (name + ".cpp")) for name in sources],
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
                                    *map(str, args)], env=self.env, capture_output=True, text=True, check=True)
        self.assertEqual(completed.stderr, "")
        report = json.loads(completed.stdout)
        if isinstance(report, dict) and "success" in report:
            self.assertEqual(report["success"], success, report)
        return report

    def vendor(self):
        return json.loads((self.project / "CMakePresets.json").read_text())["vendor"]["trussc"]

    def rows(self):
        return {entry["name"]: entry for entry in self.operate("list")}

    def test_effective_list_offline_without_writes(self):
        dep = self.source / "addons/tcxDependency"
        dep.mkdir()
        (dep / "addon.json").write_text('{"description":"dependency"}')
        (self.source / "addons/tcxBundled/addon.json").write_text(
            '{"description":"bundled", "dependencies":["tcxDependency"], "platforms":["imaginary"]}')
        self.operate("add", "alice/tcxFixture@v1")
        with (self.project / "addons.make").open("a") as stream:
            stream.write("tcxBundled\nalice/tcxAbsent@unfetched\n")
        registry = self.registry_path()
        data = json.loads(registry.read_text())
        data["addons"].append({"name": "tcxAbsent", "owner": "alice", "description": "cached description"})
        registry.write_text(json.dumps(data))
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
        (self.project / "addons.make").write_text("tcxPrivate\n")
        self.env["GIT_ALLOW_PROTOCOL"] = ""
        report = self.operate("registry")
        self.assertEqual(report["cloned"], ["tcxPrivate"])
        self.assertNotIn("tcxPrivate", report["official"])
        self.assertEqual((self.rows()["tcxPrivate"]["kind"], self.rows()["tcxPrivate"]["state"]), (3, 0))

    def test_ref_local_remove_round_trips(self):
        self.operate("add", "alice/tcxFixture")
        self.assertFalse(self.rows()["tcxFixture"]["pinned"])
        self.operate("ref", "tcxFixture", self.addon_initial[:9])
        self.assertIn("alice/tcxFixture@" + self.addon_initial, (self.project / "addons.make").read_text())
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
        self.assertIn("alice/tcxFixture\n", (self.project / "addons.make").read_text())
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
                (self.project / "addons.make").write_text(selection + "\n")
                self.assertEqual(self.rows()["tcxFixture"]["state"], 1)

        (self.project / "addons.make").write_text("alice/tcxFixture@abcdef123\n")
        self.assertEqual(self.rows()["tcxFixture"]["displayRef"], "abcdef1")

    def test_installed_metadata_supplies_owner_offline(self):
        installed = self.source / "addons/tcxFixture"
        (installed / ".git").mkdir(parents=True)
        (installed / "addon.json").write_text(json.dumps({"url": "https://github.com/alice/tcxFixture.git"}))
        self.registry_path().unlink()
        (self.project / "addons.make").write_text("tcxFixture@uncached\n")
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
                        'import json; print(json.dumps({"addons": []}))\n')
        curl.chmod(0o755)
        self.env["CURL_CALLED"] = str(marker)
        self.env["PATH"] = str(fake_bin) + os.pathsep + self.env["PATH"]
        self.operate("registry")
        self.assertFalse(marker.exists())
        self.operate("refresh-registry")
        self.assertTrue(marker.exists())
        self.assertEqual(json.loads(self.registry_path().read_text()), {"addons": []})
        self.assertEqual(self.operate("registry")["count"], 0)

    def test_dependency_download_policy_and_external_required_by(self):
        remote = self.base / "remotes/alice/tcxChild.git"
        self.git("clone", "--bare", self.addon, remote)
        self.metadata["dependencies"] = ["tcxChild@v1"]
        (self.addon / "addon.json").write_text(json.dumps(self.metadata))
        self.commit_addon()
        self.git("-C", self.base / "remotes/alice/tcxFixture.git", "fetch", str(self.addon), "+refs/heads/*:refs/heads/*")
        registry = json.loads(self.registry_path().read_text())
        registry["addons"].append({"name": "tcxChild", "owner": "alice", "url": remote.as_uri()})
        self.registry_path().write_text(json.dumps(registry))
        self.operate("add-no-deps", "alice/tcxFixture", success=False)
        self.assertFalse((self.cache / "repos/alice/tcxChild.git").exists())
        self.assertNotIn("tcxFixture", (self.project / "addons.make").read_text())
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
                        'print(pathlib.Path(os.environ["FAKE_REGISTRY"]).read_text(), end="")\n')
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
        (self.addon / "src/value.h").write_text('#define ADDON_VALUE 3\n')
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
