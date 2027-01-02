"""Offline GitHub Pages publishing. Set TRUSSCLI to the branch's built binary."""

import base64
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

if os.name != "nt":
    import resource

ROOT = Path(__file__).resolve().parents[3]
CLI = Path(os.environ.get("TRUSSCLI", ROOT / "tools/trusscli/bin/trusscli")).absolute()
# A valid one-pixel PNG; screenshot fixtures need no renderer or viewer.
PNG = base64.b64decode("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+afo8AAAAASUVORK5CYII=")


@unittest.skipIf(os.name == "nt", "offline gh/cmake fixtures use POSIX scripts")
class ShareTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="trusscli-share-test-")
        self.addCleanup(self.temp.cleanup)
        self.base = Path(self.temp.name)
        self.project = self.base / "myApp"
        self.project.mkdir()
        (self.project / "src").mkdir()
        self.remote = self.base / "github.git"
        self.git("init", "--bare", str(self.remote), cwd=self.base)
        self.git("init", cwd=self.project)
        self.git("config", "user.name", "Test User")
        self.git("config", "user.email", "test@example.invalid")
        self.git("remote", "add", "origin", "git@github.com:author/myApp.git")
        self.web = self.base / "web"
        self.web.mkdir()
        (self.web / "myApp.html").write_text('<script src="myApp.js"></script>', encoding="utf-8")
        (self.web / "myApp.js").write_text('console.log("web");', encoding="utf-8")
        (self.web / "myApp.wasm").write_bytes(b"\0asm")
        (self.web / "myApp").write_text("native must stay private", encoding="utf-8")
        (self.web / "private.txt").write_text("not a web output", encoding="utf-8")
        (self.project / "screenshot.png").write_bytes(PNG)
        self.fakebin = self.base / "fakebin"
        self.fakebin.mkdir()
        self.log = self.base / "gh.jsonl"
        gh = self.fakebin / "gh"
        gh.write_text('''#!/usr/bin/env python3
import json, os, sys
args = sys.argv[1:]
with open(os.environ["SHARE_GH_LOG"], "a", encoding="utf-8") as file:
    file.write(json.dumps(args) + "\\n")
if args == ["auth", "status"]:
    sys.exit(int(os.environ.get("SHARE_AUTH_FAIL", "0")))
if args[:2] == ["repo", "view"]:
    print(json.dumps({"visibility": os.environ.get("SHARE_VISIBILITY", "PUBLIC"),
                      "description": "A \\"quoted\\" description"}))
elif args[:1] == ["api"]:
    calls = [json.loads(line) for line in open(os.environ["SHARE_GH_LOG"], encoding="utf-8")]
    posted = any("POST" in call for call in calls)
    if "POST" in args and os.environ.get("SHARE_POST_ERROR"):
        print(os.environ["SHARE_POST_ERROR"], file=sys.stderr)
        sys.exit(1)
    if "POST" not in args and os.environ.get("SHARE_PAGES_MISSING") and (
            not posted or not os.environ.get("SHARE_PAGES_AFTER_POST")):
        print("HTTP 404", file=sys.stderr)
        sys.exit(1)
    if "POST" in args and os.environ.get("SHARE_POST_EMPTY"):
        sys.exit(0)
    print(os.environ.get("SHARE_PAGES", '{"build_type":"legacy","source":{"branch":"gh-pages","path":"/"}}'))
''', encoding="utf-8")
        gh.chmod(0o755)
        self.env = dict(os.environ, PATH=str(self.fakebin) + os.pathsep + os.environ["PATH"], TMPDIR=str(self.base),
                        TRUSSC_DIR=str(ROOT), SHARE_GH_LOG=str(self.log), GIT_CEILING_DIRECTORIES=str(self.base),
                        TRUSSC_INTERNAL_SHARE_REMOTE=str(self.remote),
                        TRUSSC_INTERNAL_SHARE_WEB_DIR=str(self.web),
                        TRUSSC_INTERNAL_SHARE_NO_VIEWER="1")

    def git(self, *args, cwd=None):
        result = subprocess.run(["git", *args], cwd=cwd or self.project,
                                capture_output=True, text=True, encoding="utf-8")
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout.strip()

    def cli(self, answers="y\ny\nn\n", *args, expected=0, destination=True):
        # Every real run names its destination; destination=False exercises the refusal.
        named = ["--github-pages"] if destination else []
        result = subprocess.run([str(CLI), "share", *named, "-p", str(self.project), *args],
                                cwd=self.base, env=self.env, input=answers,
                                capture_output=True, text=True, timeout=40, encoding="utf-8")
        self.assertEqual(result.returncode, expected, result.stdout + result.stderr)
        return result.stdout + result.stderr

    def refs(self):
        return self.git("ls-remote", str(self.remote), "refs/heads/gh-pages")

    def files(self):
        return self.git("--git-dir=" + str(self.remote), "ls-tree", "-r", "--name-only", "gh-pages").splitlines()

    def show(self, name):
        return self.git("--git-dir=" + str(self.remote), "show", "gh-pages:" + name)

    def calls(self):
        return [json.loads(line) for line in self.log.read_text(encoding="utf-8").splitlines()] if self.log.exists() else []

    def seed(self, owned):
        seed = self.base / "seed"
        seed.mkdir()
        self.git("init", cwd=seed)
        self.git("config", "user.name", "Test", cwd=seed)
        self.git("config", "user.email", "test@example.invalid", cwd=seed)
        (seed / "old.txt").write_text("old content", encoding="utf-8")
        if owned:
            (seed / ".trussc-share").write_text("generator: trusscli share\n", encoding="utf-8")
        for i in range(2):
            (seed / "history.txt").write_text(str(i), encoding="utf-8")
            self.git("add", ".", cwd=seed)
            self.git("commit", "-m", "seed", cwd=seed)
        self.git("push", str(self.remote), "HEAD:refs/heads/gh-pages", cwd=seed)

    def assertSingleCommit(self):
        self.assertEqual(self.git("--git-dir=" + str(self.remote), "rev-list", "--count", "gh-pages"), "1")

    def select_project(self, relative):
        self.project = self.base / "myApp" / relative
        (self.project / "src").mkdir(parents=True, exist_ok=True)
        (self.project / "screenshot.png").write_bytes(PNG + relative.encode("utf-8"))
        name = self.project.name
        for ext in ("html", "js", "wasm"):
            (self.web / (name + "." + ext)).write_bytes((relative + ":" + ext).encode("utf-8"))

    def tree(self, directory):
        return self.git("--git-dir=" + str(self.remote), "rev-parse", "gh-pages:" + directory)

    def test_root_url_and_no_generated_index_for_subdirectory(self):
        self.assertIn("Pages: https://author.github.io/myApp/\n", self.cli())
        self.assertIn("index.html", self.files())

    def test_subdirectory_url_and_per_directory_listing(self):
        self.select_project("example-basic")
        output = self.cli("y\ny\ny\n")
        self.assertIn("at https://author.github.io/myApp/example-basic/ ?", output)
        self.assertIn("Pages: https://author.github.io/myApp/example-basic/\n", output)
        self.assertEqual(set(self.files()), {".nojekyll", "example-basic/.trussc-share",
                         "example-basic/index.html", "example-basic/example-basic.js",
                         "example-basic/example-basic.wasm", "example-basic/screenshot.png",
                         "example-basic/trussc-share.json"})
        marker = json.loads(self.show("example-basic/trussc-share.json"))
        self.assertEqual(marker["screenshot"], "screenshot.png")
        self.assertSingleCommit()
        self.assertIn("Pages: https://author.github.io/myApp/example-basic/", self.cli("", "--unshare"))
        self.assertNotIn("example-basic/trussc-share.json", self.files())
        self.assertIn("example-basic/index.html", self.files())

    def test_two_projects_republish_and_unshare_preserve_other_tree(self):
        self.select_project("first")
        self.cli("y\ny\ny\n")
        first = self.tree("first")
        self.select_project("second")
        self.cli("y\ny\ny\n")
        second = self.tree("second")
        self.assertEqual(self.tree("first"), first)
        self.select_project("first")
        (self.web / "first.js").write_bytes(b"updated app")
        # Replacing first with listing No withdraws only first's listing.
        self.cli()
        self.assertNotEqual(self.tree("first"), first)
        self.assertEqual(self.tree("second"), second)
        self.assertNotIn("first/trussc-share.json", self.files())
        self.assertEqual(self.calls()[-1][-2:], ["--add-topic", "trussc-share"])
        self.cli("y\ny\ny\n")
        first = self.tree("first")
        self.select_project("second")
        self.cli("", "--unshare")
        self.assertEqual(self.tree("first"), first)
        self.assertEqual(self.calls()[-1][-2:], ["--add-topic", "trussc-share"])
        self.select_project("first")
        self.cli("", "--unshare")
        self.assertEqual(self.calls()[-1][-2:], ["--remove-topic", "trussc-share"])
        self.assertSingleCommit()
        self.assertNotIn("index.html", self.files())

    def test_root_and_subdirectory_in_both_orders(self):
        root = self.project
        self.cli("y\ny\ny\n")
        root_files = {f: self.show(f) for f in self.files() if f != "screenshot.png"}
        root_screenshot = self.tree("screenshot.png")
        self.select_project("examples/foo")
        self.cli("y\ny\ny\n")
        child = self.tree("examples/foo")
        self.assertEqual({f: self.show(f) for f in root_files}, root_files)
        self.assertEqual(self.tree("screenshot.png"), root_screenshot)
        self.project = root
        self.cli()
        self.assertEqual(self.tree("examples/foo"), child)
        self.cli("", "--unshare")
        self.assertEqual(self.tree("examples/foo"), child)
        self.assertEqual(self.calls()[-1][-2:], ["--add-topic", "trussc-share"])
        # New branch: publish a child first, then a root into its container.
        self.git("--git-dir=" + str(self.remote), "update-ref", "-d", "refs/heads/gh-pages")
        self.select_project("examples/foo")
        self.cli("y\ny\ny\n")
        child = self.tree("examples/foo")
        self.project = root
        self.cli("y\ny\ny\n")
        self.assertEqual(self.tree("examples/foo"), child)
        self.assertIn("index.html", self.files())

    def test_depth_two_and_parent_project_preserve_child(self):
        self.select_project("examples/foo")
        output = self.cli("y\ny\ny\n")
        self.assertIn("Pages: https://author.github.io/myApp/examples/foo/", output)
        child = self.tree("examples/foo")
        self.select_project("examples")
        self.cli()
        self.cli()
        self.assertEqual(self.tree("examples/foo"), child)
        self.assertIn("examples/index.html", self.files())
        self.assertNotIn("index.html", self.files())
        self.assertNotIn("examples/.nojekyll", self.files())

    def test_foreign_directory_refused_even_on_owned_branch(self):
        self.seed(True)
        seed = self.base / "seed"
        (seed / "examples/foo").mkdir(parents=True)
        (seed / "examples/foo/index.html").write_text("hand-made site", encoding="utf-8")
        self.git("add", ".", cwd=seed)
        self.git("commit", "-m", "foreign directory", cwd=seed)
        self.git("push", str(self.remote), "HEAD:refs/heads/gh-pages", cwd=seed)
        self.select_project("examples/foo")
        before = self.refs()
        self.assertIn("target directory looks hand-made", self.cli(expected=1))
        self.assertIn("hand-made", self.cli("", "--unshare", expected=1))
        self.assertEqual(self.refs(), before)

    def test_foreign_file_and_symlink_ancestors_refused(self):
        self.seed(True)
        seed = self.base / "seed"
        (seed / "examples").symlink_to(self.base, target_is_directory=True)
        self.git("add", ".", cwd=seed)
        self.git("commit", "-m", "symlink ancestor", cwd=seed)
        self.git("push", str(self.remote), "HEAD:refs/heads/gh-pages", cwd=seed)
        before = self.refs()
        self.select_project("examples/foo")
        self.assertIn("target path is occupied by a file: examples", self.cli(expected=1))
        self.assertEqual(self.refs(), before)

    def test_output_collision_with_child_publication_refused(self):
        self.select_project("index.html/myApp")
        self.cli()
        before = self.refs()
        self.project = self.base / "myApp"
        self.assertIn("conflicts with another gh-pages directory: index.html", self.cli(expected=1))
        self.assertEqual(self.refs(), before)

    def test_unshare_missing_project_preserves_branch(self):
        self.cli("y\ny\ny\n")
        self.select_project("unpublished")
        before = self.refs()
        self.assertIn("no owned gh-pages directory", self.cli("", "--unshare", expected=1))
        self.assertEqual(self.refs(), before)

    def test_url_path_restrictions(self):
        for segment in ("has space", "percent%20", "hash#", "query?", "colon:", "日本語", "...", ".GiT"):
            with self.subTest(segment=segment):
                self.select_project(segment + "/myApp")
                self.assertIn("project path segments must use only ASCII", self.cli("", expected=1))
                self.assertFalse(self.calls())
                self.assertFalse(self.refs())
        self.select_project("Examples_v1.~/myApp")
        self.assertIn("Pages: https://author.github.io/myApp/Examples_v1.~/myApp/", self.cli())

    def ignore_probe(self, fail=False):
        probe = self.base / "ignore-calls.jsonl"
        wrapper = self.fakebin / "git"
        wrapper.write_text('''#!/usr/bin/env python3
import json, os, sys
args = sys.argv[1:]
if "check-ignore" in args:
    with open(os.environ["SHARE_IGNORE_LOG"], "a", encoding="utf-8") as out:
        out.write(json.dumps(args) + "\\n")
    if os.environ.get("SHARE_IGNORE_FAIL") == "1":
        print("fixture failure")
        sys.exit(128)
os.execv(os.environ["SHARE_REAL_GIT"], [os.environ["SHARE_REAL_GIT"], *args])
''', encoding="utf-8")
        wrapper.chmod(0o755)
        self.env.update(SHARE_REAL_GIT=shutil.which("git"), SHARE_IGNORE_LOG=str(probe),
                        SHARE_IGNORE_FAIL="1" if fail else "0", GIT_CONFIG_GLOBAL=os.devnull)
        return probe

    def bundle_files(self):
        data = self.project / "bin/data"
        data.mkdir(parents=True)
        for name in ("visible.txt", "repo.txt", "global.txt", "kept.txt", "tracked.txt", "line\nbreak.txt"):
            (data / name).write_text("fixture", encoding="utf-8")
        (self.web / "myApp.data").write_bytes(b"bundle")
        return data

    def test_bundled_none_ignored_has_no_notice(self):
        self.bundle_files()
        probe = self.ignore_probe()
        output = self.cli()
        self.assertIn("Bundled into myApp.data", output)
        self.assertNotIn("git-ignored", output)
        self.assertNotIn("ignore check failed", output)
        calls = [json.loads(line) for line in probe.read_text(encoding="utf-8").splitlines()]
        self.assertEqual(len(calls), 1)
        self.assertEqual(len(calls[0][calls[0].index("--") + 1:]), 6)
        self.assertIn("myApp.data", self.files())

    def test_bundled_git_ignored_tags_count_repo_and_global_rules(self):
        data = self.bundle_files()
        unusual = ["tab\t-special.txt", 'quote"-special.txt', "back\\-special.txt", "bell\a-special.txt",
                   "octal\x01-special.txt", "café-special.txt"]
        for name in unusual:
            (data / name).write_bytes(b"fixture")
        probe = self.ignore_probe()
        (self.project / ".gitignore").write_text("bin/data/repo.txt\nbin/data/tracked.txt\nbin/data/line*\nbin/data/*-special.txt\n!bin/data/kept.txt\n", encoding="utf-8")
        self.git("add", "-f", "bin/data/tracked.txt")
        (self.base / "ignore").write_text("global.txt\nkept.txt\n", encoding="utf-8")
        config = self.base / "ignore-config"
        config.write_text('[core]\nexcludesFile = "' + str(self.base / "ignore") + '"\n', encoding="utf-8")
        self.env["GIT_CONFIG_GLOBAL"] = str(config)
        output = self.cli()
        self.assertIn("repo.txt  7 bytes [git-ignored]", output)
        self.assertIn("global.txt  7 bytes [git-ignored]", output)
        self.assertIn("line\nbreak.txt  7 bytes [git-ignored]", output)
        self.assertNotIn("kept.txt  7 bytes [git-ignored]", output)
        self.assertNotIn("tracked.txt  7 bytes [git-ignored]", output)
        for name in unusual:
            self.assertIn(name + "  7 bytes [git-ignored]", output)
        self.assertIn("9 git-ignored files will be published in myApp.data.", output)
        self.assertLess(output.index("9 git-ignored"), output.index("Publish these files"))
        self.assertEqual(len(probe.read_text(encoding="utf-8").splitlines()), 1)
        self.assertIn("Pages: https://", output)

    def test_subdirectory_bundled_ignored_notice(self):
        self.select_project("examples/myApp")
        self.bundle_files()
        probe = self.ignore_probe()
        (self.base / "myApp/.gitignore").write_text("examples/myApp/bin/data/repo.txt\n", encoding="utf-8")
        output = self.cli()
        self.assertIn("repo.txt  7 bytes [git-ignored]", output)
        self.assertIn("1 git-ignored file will be published in myApp.data.", output)
        self.assertIn("Pages: https://author.github.io/myApp/examples/myApp/", output)
        self.assertEqual(len(probe.read_text(encoding="utf-8").splitlines()), 1)

    def test_bundled_ignore_git_failure_continues_without_tags(self):
        self.bundle_files()
        probe = self.ignore_probe(fail=True)
        output = self.cli()
        self.assertIn("repo.txt  7 bytes", output)
        self.assertNotIn("[git-ignored]", output)
        self.assertNotIn("git-ignored files will be published", output)
        self.assertIn("Git ignore check failed; bundled files are shown without tags; share continues.", output)
        self.assertIn("Pages: https://", output)
        self.assertEqual(len(probe.read_text(encoding="utf-8").splitlines()), 1)

    def test_no_remote(self):
        self.git("remote", "remove", "origin")
        self.assertIn("GitHub origin", self.cli(expected=1))
        self.assertFalse(self.refs())
        self.assertFalse(self.calls())

    def test_not_git(self):
        shutil.rmtree(self.project / ".git")
        self.assertIn("git repo", self.cli(expected=1))

    def test_git_metadata_directory_is_not_a_working_tree(self):
        self.project = self.project / ".git"
        self.assertIn("git repo working tree", self.cli("", expected=1))
        self.assertFalse(self.refs())
        self.assertFalse(self.calls())

    def test_screenshot_eof_cancels(self):
        self.assertIn("publication canceled", self.cli(""))
        self.assertFalse(self.refs())
        self.assertFalse(any(c[:2] == ["repo", "edit"] for c in self.calls()))

    def test_non_github_origin(self):
        self.git("remote", "set-url", "origin", "https://example.invalid/owner/repo")
        self.assertIn("github.com", self.cli(expected=1))
        self.assertFalse(self.calls())

    def test_auth(self):
        self.env["SHARE_AUTH_FAIL"] = "1"
        self.assertIn("not logged in", self.cli(expected=1))
        self.assertFalse(self.refs())

    def test_private(self):
        self.env["SHARE_VISIBILITY"] = "PRIVATE"
        self.assertIn("public repo required", self.cli(expected=1))
        self.assertFalse(self.refs())
        self.assertEqual(len(self.calls()), 2)

    def test_publish_no(self):
        output = self.cli("y\nn\n")
        self.assertIn("Total:", output)
        self.assertIn("screenshot.png", output)
        self.assertFalse(self.refs())
        self.assertFalse(any(c[:1] == ["api"] for c in self.calls()))

    def test_foreign_branch(self):
        self.seed(False)
        before = self.refs()
        self.assertIn("hand-made", self.cli(expected=1))
        self.assertEqual(self.refs(), before)
        self.assertIn("hand-made", self.cli("", "--unshare", expected=1))
        self.assertEqual(self.refs(), before)
        self.assertFalse(any(c[:2] == ["repo", "edit"] for c in self.calls()))

    def test_unrecognized_marker_is_not_owned(self):
        self.seed(True)
        seed = self.base / "seed"
        (seed / ".trussc-share").write_text("another generator\n", encoding="utf-8")
        self.git("add", ".", cwd=seed)
        self.git("commit", "-m", "foreign marker", cwd=seed)
        self.git("push", str(self.remote), "HEAD:refs/heads/gh-pages", cwd=seed)
        before = self.refs()
        self.assertIn("unrecognized", self.cli(expected=1))
        self.assertIn("unrecognized", self.cli("", "--unshare", expected=1))
        self.assertEqual(self.refs(), before)
        self.assertFalse(any(c[:2] == ["repo", "edit"] for c in self.calls()))

    def test_owned_replaced_and_listing_no(self):
        self.seed(True)
        self.cli()
        self.assertSingleCommit()
        self.assertNotIn("old.txt", self.files())
        self.assertNotIn("trussc-share.json", self.files())
        self.assertNotIn("myApp", self.files())
        self.assertNotIn("private.txt", self.files())
        self.assertIn("index.html", self.files())
        self.assertIn(".nojekyll", self.files())
        self.assertEqual(self.show(".trussc-share"), "generator: trusscli share")
        self.assertFalse(any("--add-topic" in c for c in self.calls()))
        contents = subprocess.check_output(["git", "--git-dir=" + str(self.remote), "show", "gh-pages:screenshot.png"])
        self.assertEqual(contents, PNG)

    def test_listing_fields_and_unshare(self):
        self.env["SHARE_PAGES_MISSING"] = "1"
        self.cli("y\ny\ny\n")
        self.assertSingleCommit()
        marker = json.loads(self.show("trussc-share.json"))
        self.assertEqual(marker["schema"], 1)
        self.assertEqual(marker["generator"], "trusscli share")
        self.assertEqual(marker["title"], "myApp")
        self.assertEqual(marker["description"], 'A "quoted" description')
        self.assertEqual(marker["author"], "author")
        self.assertTrue(marker["trussc_version"])
        self.assertEqual(marker["screenshot"], "screenshot.png")
        self.assertIn(["repo", "edit", "author/myApp", "--add-topic", "trussc-share"], self.calls())
        self.assertIn(["api", "-X", "POST", "repos/author/myApp/pages", "-f", "source[branch]=gh-pages", "-f", "source[path]=/"], self.calls())
        before = {name: self.show(name) for name in self.files() if name != "screenshot.png"}
        screenshot_before = subprocess.check_output(["git", "--git-dir=" + str(self.remote), "show", "gh-pages:screenshot.png"])
        self.cli("", "--unshare")
        self.assertEqual({name: self.show(name) for name in self.files() if name != "screenshot.png"},
                         {name: value for name, value in before.items() if name != "trussc-share.json"})
        self.assertEqual(subprocess.check_output(["git", "--git-dir=" + str(self.remote), "show", "gh-pages:screenshot.png"]), screenshot_before)
        self.assertSingleCommit()
        self.assertNotIn("trussc-share.json", self.files())
        self.assertIn(".trussc-share", self.files())
        self.assertIn("index.html", self.files())
        self.assertIn(["repo", "edit", "author/myApp", "--remove-topic", "trussc-share"], self.calls())

    def test_capture_retake_save(self):
        (self.project / "screenshot.png").unlink()
        fixture = self.base / "capture.png"
        fixture.write_bytes(PNG)
        self.env["TRUSSC_INTERNAL_SHARE_CAPTURE"] = str(fixture)
        self.cli("retake\ny\ny\ny\n")
        self.assertEqual((self.project / "screenshot.png").read_bytes(), PNG)
        self.assertIn("screenshot.png", self.files())

    def test_capture_publish_canceled_leaves_project_untouched(self):
        (self.project / "screenshot.png").unlink()
        fixture = self.base / "capture.png"
        fixture.write_bytes(PNG)
        self.env["TRUSSC_INTERNAL_SHARE_CAPTURE"] = str(fixture)
        before = {str(p.relative_to(self.project)): p.read_bytes()
                  for p in self.project.rglob("*") if p.is_file()}
        for _ in range(2):
            output = self.cli("y\nn\n")
            self.assertIn("/capture.png", output)
            self.assertIn("screenshot.png  ", output)
            self.assertEqual({str(p.relative_to(self.project)): p.read_bytes()
                              for p in self.project.rglob("*") if p.is_file()}, before)
        self.assertFalse(self.refs())

    def test_retake_preserves_user_screenshot_on_cancel(self):
        existing = self.project / "screenshot.png"
        existing.write_bytes(PNG + b"user supplied")
        fixture = self.base / "capture.png"
        fixture.write_bytes(PNG)
        self.env["TRUSSC_INTERNAL_SHARE_CAPTURE"] = str(fixture)
        self.cli("retake\ny\nn\n")
        self.assertEqual(existing.read_bytes(), PNG + b"user supplied")

    def test_pages_creation_race(self):
        self.env.update(SHARE_PAGES_MISSING="1", SHARE_POST_ERROR="gh: Pages already exists (HTTP 409)",
                        SHARE_PAGES_AFTER_POST="1")
        output = self.cli()
        self.assertIn("Pages: https://", output)
        self.assertIn("List this app", output)
        self.assertEqual([c for c in self.calls() if c[:1] == ["api"]], [
            ["api", "repos/author/myApp/pages"],
            ["api", "-X", "POST", "repos/author/myApp/pages", "-f", "source[branch]=gh-pages", "-f", "source[path]=/"],
            ["api", "repos/author/myApp/pages"]])

    def test_pages_creation_failure_reports_stderr(self):
        self.env.update(SHARE_PAGES_MISSING="1", SHARE_POST_ERROR="gh: Resource not accessible (HTTP 403)")
        output = self.cli(expected=1)
        self.assertIn("published gh-pages but could not enable Pages: gh: Resource not accessible (HTTP 403)", output)
        self.assertNotIn("List this app", output)
        self.assertNotIn("Pages: https://", output)
        self.assertTrue(self.refs())
        self.assertFalse(any(c[:2] == ["repo", "edit"] for c in self.calls()))

    def test_pages_creation_race_with_foreign_source(self):
        self.env.update(SHARE_PAGES_MISSING="1", SHARE_POST_ERROR="gh: Conflict (HTTP 409)",
                        SHARE_PAGES_AFTER_POST="1", SHARE_PAGES='{"source":{"branch":"main","path":"/docs"}}')
        output = self.cli(expected=1)
        self.assertIn("Pages is configured to serve main:/docs", output)
        self.assertIn("gh api -X PUT", output)
        self.assertNotIn("List this app", output)

    def test_pages_creation_empty_response(self):
        self.env.update(SHARE_PAGES_MISSING="1", SHARE_POST_EMPTY="1")
        self.assertIn("Pages: https://", self.cli())

    def fake_viewer(self):
        self.env.pop("TRUSSC_INTERNAL_SHARE_NO_VIEWER")
        viewer = self.fakebin / ("open" if sys.platform == "darwin" else "xdg-open")
        pid = self.base / "viewer.pid"
        viewer.write_text("#!/usr/bin/env python3\nimport os, sys, time\nfrom pathlib import Path\n"
                          + "Path(" + repr(str(pid)) + ").write_text(str(os.getpid()), encoding='utf-8')\n"
                          + "print('VIEWER STDOUT', flush=True)\nprint('VIEWER STDERR', file=sys.stderr, flush=True)\ntime.sleep(120)\n",
                          encoding="utf-8")
        viewer.chmod(0o755)
        return pid

    def test_piped_input_does_not_open_viewer(self):
        pid = self.fake_viewer()
        output = self.cli("y\nn\n")
        self.assertIn("Screenshot: " + str(self.project / "screenshot.png"), output)
        self.assertFalse(pid.exists())
        self.assertNotIn("VIEWER", output)

    def test_viewer_detached_from_output_pipe(self):
        import pty
        import signal
        import time
        pid = self.fake_viewer()
        master, terminal = pty.openpty()
        process = subprocess.Popen([str(CLI), "share", "--github-pages", "-p", str(self.project)],
                                   cwd=self.base, env=self.env, stdin=terminal, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        os.close(terminal)
        try:
            deadline = time.monotonic() + 10
            while not pid.exists() and time.monotonic() < deadline:
                time.sleep(0.02)
            self.assertTrue(pid.exists())
            viewer_pid = int(pid.read_text(encoding="utf-8"))
            # All three handles must be null, including stdin despite terminal answers.
            if sys.platform.startswith("linux"):
                for fd in range(3):
                    self.assertEqual(os.readlink("/proc/" + str(viewer_pid) + "/fd/" + str(fd)), "/dev/null")
            os.write(master, b"y\nn\n")
            stdout, stderr = process.communicate(timeout=5)
            self.assertEqual(process.returncode, 0, stdout + stderr)
            self.assertNotIn(b"VIEWER", stdout + stderr)
            os.kill(viewer_pid, 0)  # EOF arrived while the viewer still sleeps.
        finally:
            os.close(master)
            if process.poll() is None:
                process.kill()
                process.communicate()
            if pid.exists():
                try:
                    os.kill(int(pid.read_text(encoding="utf-8")), signal.SIGKILL)
                except ProcessLookupError:
                    pass

    def test_capture_failure_skip(self):
        (self.project / "screenshot.png").unlink()
        self.env["TRUSSC_INTERNAL_SHARE_CAPTURE"] = str(self.base / "missing")
        self.assertIn("Screenshot failed", self.cli("skip\ny\ny\n", expected=1))
        self.assertFalse(self.refs())

    def test_jpeg_and_skip(self):
        (self.project / "screenshot.png").rename(self.project / "screenshot.jpg")
        self.cli("y\ny\ny\n")
        self.assertEqual(json.loads(self.show("trussc-share.json"))["screenshot"], "screenshot.jpg")
        before = self.refs()
        self.assertIn("publication canceled", self.cli("skip\ny\ny\n"))
        self.assertEqual(self.refs(), before)
        self.assertIn("screenshot.jpg", self.files())

    def test_threaded_build_rejected(self):
        for source in ("new SharedArrayBuffer(1024)",
                       "new WebAssembly.Memory({'initial': 1, 'maximum': 2, 'shared': true})",
                       "new WebAssembly.Memory({initial:1,maximum:2,shared:!0})"):
            with self.subTest(source=source):
                (self.web / "myApp.js").write_text(source, encoding="utf-8")
                self.assertIn("COOP/COEP", self.cli("", expected=1))
                self.assertFalse(self.refs())

    def test_optional_thread_support_probe_allowed(self):
        (self.web / "myApp.js").write_text(
            "// PThreads reuse the runtime\nconst supported = typeof SharedArrayBuffer !== 'undefined'; const prefs = {shared: true};",
            encoding="utf-8")
        self.cli("y\nn\n")
        self.assertFalse(self.refs())

    def test_missing_web_target(self):
        del self.env["TRUSSC_INTERNAL_SHARE_WEB_DIR"]
        self.assertIn("trusscli update --web", self.cli("", expected=1))
        self.assertFalse(self.refs())

    def test_existing_web_build_path(self):
        del self.env["TRUSSC_INTERNAL_SHARE_WEB_DIR"]
        shutil.copytree(self.web, self.project / "bin")
        (self.project / "CMakeLists.txt").write_text("# Build fixture\n", encoding="utf-8")
        (self.project / "CMakePresets.json").write_text(json.dumps({
            "version": 3,
            "configurePresets": [{"name": "web", "generator": "Unix Makefiles",
                                   "binaryDir": "${sourceDir}/build-web"}],
            "buildPresets": [{"name": "web", "configurePreset": "web"}],
        }), encoding="utf-8")
        toolchain = self.base / "user-toolchain.cmake"
        toolchain.touch()
        presets_path = self.project / "CMakePresets.json"
        presets = json.loads(presets_path.read_text(encoding="utf-8"))
        presets["configurePresets"][0]["toolchainFile"] = str(toolchain)
        presets_path.write_text(json.dumps(presets), encoding="utf-8")
        cmake_log = self.base / "cmake.jsonl"
        self.env["SHARE_CMAKE_LOG"] = str(cmake_log)
        cmake = self.fakebin / "cmake"
        cmake.write_text('''#!/usr/bin/env python3
import json, os, sys
with open(os.environ["SHARE_CMAKE_LOG"], "a", encoding="utf-8") as file:
    file.write(json.dumps(sys.argv[1:]) + "\\n")
if sys.argv[1:] == ["--version"]:
    print("cmake version 3.28.3")
''', encoding="utf-8")
        cmake.chmod(0o755)
        output = self.cli("y\nn\n")
        self.assertNotIn("Download now?", output)
        self.assertTrue((self.project / "build-web/build.log").is_file())
        commands = [json.loads(line) for line in cmake_log.read_text(encoding="utf-8").splitlines()]
        self.assertTrue(any(c[:2] == ["--preset", "web"] for c in commands), commands)
        self.assertTrue(any("--build" in c and c[c.index("--build"):c.index("--build") + 3] ==
                            ["--build", "--preset", "web"] for c in commands), commands)
        self.assertFalse(self.refs())

    def test_no_additional_flags(self):
        self.assertIn("unknown", self.cli("", "--yes", expected=1))

    def push_race(self, mode):
        self.seed(False)
        foreign = self.refs().split()[0]
        self.git("--git-dir=" + str(self.remote), "update-ref", "-d", "refs/heads/gh-pages")
        if mode in ("owned", "unshare"):
            self.cli()
        inspected = self.refs().split()[0] if self.refs() else ""
        push_log = self.base / "push.jsonl"
        wrapper = self.fakebin / "git"
        wrapper.write_text('''#!/usr/bin/env python3
import json, os, subprocess, sys
from pathlib import Path
args = sys.argv[1:]
real = os.environ["SHARE_REAL_GIT"]
if "push" in args:
    log = Path(os.environ["SHARE_PUSH_LOG"])
    count = len(log.read_text(encoding="utf-8").splitlines()) if log.exists() else 0
    remote = os.environ["TRUSSC_INTERNAL_SHARE_REMOTE"]
    before = subprocess.check_output([real, "ls-remote", remote, "refs/heads/gh-pages"], text=True, encoding="utf-8").split()
    with log.open("a", encoding="utf-8") as file:
        file.write(json.dumps({"args": args, "before": before[0] if before else ""}) + "\\n")
    if count + 1 == int(os.environ["SHARE_RACE_PUSH"]):
        subprocess.run([real, "--git-dir=" + remote, "update-ref", "refs/heads/gh-pages", os.environ["SHARE_FOREIGN"]], check=True)
os.execv(real, [real, *args])
''', encoding="utf-8")
        wrapper.chmod(0o755)
        self.env.update(SHARE_REAL_GIT=shutil.which("git"), SHARE_PUSH_LOG=str(push_log),
                        SHARE_FOREIGN=foreign, SHARE_RACE_PUSH="2" if mode == "listing" else "1")
        output = self.cli("", "--unshare", expected=1) if mode == "unshare" else self.cli("y\ny\ny\n", expected=1)
        self.assertIn("gh-pages changed on GitHub during share; run `trusscli share --github-pages` again", output)
        self.assertEqual(self.refs().split()[0], foreign)
        pushes = [json.loads(line) for line in push_log.read_text(encoding="utf-8").splitlines()]
        self.assertEqual(len(pushes), 2 if mode == "listing" else 1)
        for i, push in enumerate(pushes):
            expected = inspected if i == 0 else push["before"]
            self.assertEqual(push["args"][2:], ["push", "--force-with-lease=refs/heads/gh-pages:" + expected,
                                                  str(self.remote), "HEAD:refs/heads/gh-pages"])
        self.assertFalse(any(c[:2] == ["repo", "edit"] for c in self.calls()[-2:]))

    def test_creation_lease(self):
        self.push_race("creation")

    def test_owned_publish_lease(self):
        self.push_race("owned")

    def test_listing_lease(self):
        self.push_race("listing")

    def test_unshare_lease(self):
        self.push_race("unshare")

    def test_global_ignore_does_not_change_publish_set(self):
        ignored = self.base / "ignore"
        ignored.write_text("*.wasm\n*.png\n.trussc-share\ntrussc-share.json\n", encoding="utf-8")
        config = self.base / "global.gitconfig"
        config.write_text('[core]\nexcludesFile = "' + str(ignored) + '"\n', encoding="utf-8")
        self.env["GIT_CONFIG_GLOBAL"] = str(config)
        output = self.cli("y\ny\ny\n")
        preview = output.split("Publish these files")[0]
        self.assertIn("myApp.wasm  4 bytes", preview)
        self.assertIn("screenshot.png  " + str(len(PNG)) + " bytes", preview)
        self.assertEqual(set(self.files()), {"index.html", "myApp.js", "myApp.wasm",
                                            ".nojekyll", ".trussc-share", "screenshot.png", "trussc-share.json"})

    def test_incompatible_pages_source(self):
        for source, label in (({"build_type": "legacy", "source": {"branch": "main", "path": "/docs"}}, "main:/docs"),
                              ({"build_type": "workflow"}, "workflow")):
            with self.subTest(source=source):
                self.env["SHARE_PAGES"] = json.dumps(source)
                output = self.cli("y\ny\ny\n", expected=1)
                self.assertIn("Pages is configured to serve " + label, output)
                self.assertIn("gh api -X PUT repos/author/myApp/pages", output)
                self.assertNotIn("List this app", output)
                self.assertNotIn("Pages: https://", output)
                self.assertNotIn("trussc-share.json", self.files())
                self.assertFalse(any("POST" in c or "PUT" in c or "--add-topic" in c for c in self.calls()))

    def test_only_exact_web_products(self):
        for name in ("myApp.private.js", "myApp.old.data", "myApp.js.map", "myApp.data"):
            (self.web / name).write_text("fixture", encoding="utf-8")
        output = self.cli()
        self.assertIn("myApp.data", self.files())
        for name in ("myApp.private.js", "myApp.old.data", "myApp.js.map"):
            self.assertNotIn(name, self.files())
            self.assertNotIn(name, output)

    def test_bundled_assets_preview(self):
        data = self.project / "bin/data"
        (data / "nested").mkdir(parents=True)
        (data / "nested/info.json").write_text("private config", encoding="utf-8")
        outside = self.base / "outside.txt"
        outside.write_text("outside asset", encoding="utf-8")
        (data / "linked.txt").symlink_to(outside)
        (data / "linked-dir").symlink_to(data / "nested", target_is_directory=True)
        (self.web / "myApp.data").write_bytes(b"bundle")
        output = self.cli("y\nn\n")
        preview = output.split("Publish these files")[0]
        self.assertIn("Bundled into myApp.data", preview)
        self.assertIn("nested/info.json  14 bytes", preview)
        self.assertIn("linked.txt  13 bytes -> " + str(outside), preview)
        self.assertIn("linked-dir -> ", preview)
        self.assertIn("(directory; not preloaded)", preview)
        self.assertFalse(self.refs())

    def test_long_whitespace_js(self):
        (self.web / "myApp.js").write_text("new WebAssembly.Memory({" + " " * 200000 + "shared:true})", encoding="utf-8")
        # Keep the pre-fix crash reproduction from producing a core file.
        result = subprocess.run([str(CLI), "share", "--github-pages", "-p", str(self.project)], env=self.env,
                                input="", capture_output=True, text=True, encoding="utf-8", timeout=15,
                                preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_CORE, (0, 0)))
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assertIn("COOP/COEP", result.stderr)
        self.assertFalse(self.refs())

    def test_invalid_native_port_skips_and_cleans_up(self):
        (self.project / "screenshot.png").unlink()
        app = self.base / "native"
        pid = self.base / "native.pid"
        app.write_text('''#!/usr/bin/env python3
import os, time
from pathlib import Path
Path(os.environ["SHARE_PID"]).write_text(str(os.getpid()), encoding="utf-8")
for port in ("999999999999999999999", "65536", "0"):
    print("HTTP server listening on http://127.0.0.1:" + port + "/mcp", flush=True)
time.sleep(120)
''', encoding="utf-8")
        app.chmod(0o755)
        self.env.update(TRUSSC_INTERNAL_SHARE_NATIVE_BIN=str(app), SHARE_PID=str(pid))
        try:
            result = subprocess.run([str(CLI), "share", "--github-pages", "-p", str(self.project)], env=self.env,
                                    input="skip\nn\n", capture_output=True, text=True, encoding="utf-8", timeout=35,
                                    preexec_fn=lambda: resource.setrlimit(resource.RLIMIT_CORE, (0, 0)))
            self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
            self.assertIn("MCP startup timed out", result.stdout)
            self.assertIn("A screenshot is required", result.stdout)
            self.assertFalse(list(self.base.glob("trusscli-share-*")))
            with self.assertRaises(ProcessLookupError):
                os.kill(int(pid.read_text(encoding="utf-8")), 0)
        finally:
            if pid.exists():
                try:
                    os.killpg(int(pid.read_text(encoding="utf-8")), 9)
                except ProcessLookupError:
                    pass

    def test_capture_build_is_isolated(self):
        (self.project / "screenshot.png").unlink()
        native = "macos" if sys.platform == "darwin" else "linux"
        native_build = self.project / ("build-" + native)
        native_build.mkdir()
        (native_build / "CMakeCache.txt").write_bytes(b"CMAKE_BUILD_TYPE:STRING=Release\nTRUSSC_MCP_DEV:BOOL=OFF\n")
        binary = self.project / "bin/myApp"
        binary.parent.mkdir()
        binary.write_bytes(b"user release binary")
        data = self.project / "bin/data"
        data.mkdir()
        (data / "asset").write_bytes(b"runtime asset")
        (self.project / "CMakeLists.txt").write_text("# fixture\n", encoding="utf-8")
        (self.project / "CMakePresets.json").write_text(json.dumps({"version": 3, "configurePresets": [
            {"name": native, "generator": "Unix Makefiles", "binaryDir": "${sourceDir}/build-" + native}]}), encoding="utf-8")
        cmake = self.fakebin / "cmake"
        cmake.write_text('''#!/usr/bin/env python3
import json, os, sys
from pathlib import Path
args = sys.argv[1:]
with open(os.environ["SHARE_CMAKE_LOG"], "a", encoding="utf-8") as file:
    file.write(json.dumps(args) + "\\n")
if args == ["--version"]:
    print("cmake version 3.28.3")
elif "--build" in args:
    build = Path(args[args.index("--build") + 1])
    if not build.is_absolute():
        build = Path(os.environ["SHARE_NATIVE_BUILD"])
    output = build / "capture-bin"
    output.mkdir(parents=True, exist_ok=True)
    binary = output / "Capture App"
    if sys.platform == "darwin":
        binary = output / "Capture App.app/Contents/MacOS/Capture App"
    binary.parent.mkdir(parents=True, exist_ok=True)
    binary.write_text("#!/usr/bin/env python3\\nimport sys\\nfrom pathlib import Path\\nbin = Path(__file__).parents[3] if sys.platform == 'darwin' else Path(__file__).parent\\nassert (bin / 'data/asset').read_bytes() == b'runtime asset'\\nPath('capture-data-checked').touch()\\nsys.exit(0)\\n", encoding="utf-8")
    binary.chmod(0o755)
else:
    build = Path(args[args.index("-B") + 1]) if "-B" in args else Path(os.environ["SHARE_NATIVE_BUILD"])
    build.mkdir(parents=True, exist_ok=True)
    (build / "CMakeCache.txt").write_text("TRUSSC_MCP_DEV:BOOL=ON\\nTC_APP_OUTPUT_NAME:INTERNAL=Capture App\\n", encoding="utf-8")
    # Validate that capture actually overrides trussc_app's target properties.
    hooks = [a.split("=", 1)[1] for a in args if a.startswith("-DCMAKE_PROJECT_") and "INCLUDE=" in a]
    if hooks:
        hook = Path(hooks[0]).read_text(encoding="utf-8")
        assert "DEFER" in hook and "RUNTIME_OUTPUT_DIRECTORY" in hook and "capture-bin" in hook
''', encoding="utf-8")
        cmake.chmod(0o755)
        cmake_log = self.base / "cmake.jsonl"
        self.env.update(SHARE_CMAKE_LOG=str(cmake_log), SHARE_PROJECT=str(self.project), SHARE_NATIVE_BUILD=str(native_build))
        def snapshot():
            return {str(p.relative_to(self.project)): p.read_bytes()
                    for root in (native_build, binary.parent) for p in root.rglob("*") if p.is_file()}
        before = snapshot()
        output = self.cli("skip\nn\n", expected=1)
        self.assertEqual(snapshot(), before)
        self.assertIn("Screenshot failed", output)
        self.assertTrue((self.project / "capture-data-checked").exists())
        commands = [json.loads(line) for line in cmake_log.read_text(encoding="utf-8").splitlines()]
        configure = next(c for c in commands if "-B" in c)
        scratch = Path(configure[configure.index("-B") + 1])
        self.assertFalse(scratch.exists())
        self.assertTrue(any(c[:2] == ["--build", str(scratch)] for c in commands))
        self.assertIn("-DTRUSSC_MCP_DEV=ON", configure)


    def test_listing_defaults_to_no(self):
        output = self.cli("y\ny\n\n")
        self.assertIn("List this app on trussc.org/share? [y/N]", output)
        self.assertNotIn("trussc-share.json", self.files())
        self.assertFalse(any("--add-topic" in c for c in self.calls()))
        self.assertSingleCommit()

    def test_other_remote_branches_are_unchanged(self):
        self.seed(True)
        commit = self.refs().split()[0]
        for branch in ("main", "work", "release"):
            self.git("--git-dir=" + str(self.remote), "update-ref", "refs/heads/" + branch, commit)
        expected = self.git("ls-remote", "--heads", str(self.remote)).splitlines()
        expected = [line for line in expected if not line.endswith("refs/heads/gh-pages")]
        self.cli("y\ny\ny\n")
        self.cli("", "--unshare")
        actual = self.git("ls-remote", "--heads", str(self.remote)).splitlines()
        self.assertEqual([line for line in actual if not line.endswith("refs/heads/gh-pages")], expected)
        self.assertSingleCommit()

    def assert_no_destination_refusal(self, output):
        self.assertIn("needs a destination", output)
        self.assertIn("--github-pages", output)
        self.assertIn("Example:\n  trusscli share --github-pages", output)

    def test_no_destination_does_nothing(self):
        # Fakes that record any call: git, gh, cmake and the Web build directory all stay untouched.
        calls = self.base / "calls.log"
        for name in ("git", "cmake"):
            fake = self.fakebin / name
            fake.write_text('#!/bin/sh\necho "%s $*" >> "%s"\nexit 1\n' % (name, calls), encoding="utf-8")
            fake.chmod(0o755)
        before = sorted(str(p.relative_to(self.project)) for p in self.project.rglob("*") if ".git" not in p.parts)
        for args in ((), ("--unshare",)):
            # Empty stdin: a prompt of any kind would read EOF and could not succeed.
            output = self.cli("", *args, expected=1, destination=False)
            self.assert_no_destination_refusal(output)
            self.assertNotIn("Publish", output)
        # Without -p the project is not even looked up.
        result = subprocess.run([str(CLI), "share"], cwd=self.base, env=self.env, input="",
                                capture_output=True, text=True, encoding="utf-8", timeout=20)
        self.assertEqual(result.returncode, 1, result.stdout + result.stderr)
        self.assert_no_destination_refusal(result.stdout + result.stderr)
        # Only trusscli's startup version check (read-only, aimed at the TrussC root, run for every
        # command) may call git; nothing touches the project, its remote or cmake.
        logged = calls.read_text(encoding="utf-8").splitlines() if calls.exists() else []
        self.assertEqual({line for line in logged if "rev-parse HEAD:tools/trusscli" not in line}, set(), logged)
        self.assertFalse(any(str(self.project) in line for line in logged), logged)
        self.assertFalse(self.log.exists())
        self.assertFalse(self.refs())
        self.assertEqual(sorted(str(p.relative_to(self.project)) for p in self.project.rglob("*")
                                if ".git" not in p.parts), before)

    def test_destination_reaches_existing_flow(self):
        self.assertIn("Pages:", self.cli("y\ny\ny\n"))
        self.assertTrue(self.refs())
        self.assertIn("Listing removed", self.cli("", "--unshare"))

    def test_help_and_completions(self):
        for shell in ("bash", "zsh"):
            result = subprocess.run([str(CLI), "completion", shell], env=self.env,
                                    capture_output=True, text=True, encoding="utf-8", check=True)
            self.assertIn("share", result.stdout)
            self.assertIn("--unshare", result.stdout)
            self.assertIn("--github-pages", result.stdout)
            self.assertIn("pack", result.stdout)
            self.assertIn("dist", result.stdout)
        result = subprocess.run([str(CLI), "share", "--help"], env=self.env,
                                capture_output=True, text=True, encoding="utf-8", check=True)
        lines = [line for line in result.stdout.splitlines() if line.startswith("  ")]
        # Descriptions follow the options at the same column as build/pack help.
        import re
        self.assertEqual({re.search(r"\s{2,}(\S.*)$", line.lstrip()).start(1) + len(line) - len(line.lstrip())
                          for line in lines}, {30})
        self.assertIn("Requires a screenshot", result.stdout)
        self.assertIn("--github-pages", result.stdout)

    def test_missing_sdk_requires_separate_consent(self):
        del self.env["TRUSSC_INTERNAL_SHARE_WEB_DIR"]
        for key in ("EMSDK", "EM_CONFIG", "EMSDK_PYTHON", "EM_NODE_JS", "EM_LLVM_ROOT", "EM_BINARYEN_ROOT"):
            self.env.pop(key, None)
        self.env["PATH"] = str(self.fakebin) + os.pathsep + "/usr/bin:/bin"
        self.env["TRUSSC_CACHE_DIR"] = str(self.base / "empty-cache")
        (self.project / "CMakeLists.txt").write_text("# fixture\n", encoding="utf-8")
        (self.project / "CMakePresets.json").write_text(json.dumps({"version": 3,
            "configurePresets": [{"name": "web", "generator": "Unix Makefiles",
                                   "binaryDir": "${sourceDir}/build-web"}],
            "buildPresets": [{"name": "web", "configurePreset": "web"}]}), encoding="utf-8")
        output = self.cli("y\ny\ny\n", expected=1)
        self.assertIn("download was not approved", output)
        self.assertNotIn("Publish these files", output)
        self.assertFalse(self.refs())
        self.assertFalse((self.base / "empty-cache").exists())

    def test_sdk_terminal_decline_asks_once(self):
        import errno
        import pty
        import select
        import signal
        import time
        self.test_missing_sdk_requires_separate_consent()
        pid, terminal = pty.fork()
        if pid == 0:
            os.execve(str(CLI), [str(CLI), "share", "--github-pages", "-p", str(self.project)], self.env)
        output = b""
        status = None
        sent = False
        try:
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                if select.select([terminal], [], [], 0.05)[0]:
                    try:
                        output += os.read(terminal, 4096)
                    except OSError as error:
                        if error.errno != errno.EIO:
                            raise
                if b"Download now? [Y/n]" in output and not sent:
                    os.write(terminal, b"n\n")
                    sent = True
                ended, code = os.waitpid(pid, os.WNOHANG)
                if ended:
                    status = code
                    break
            self.assertIsNotNone(status, output)
            self.assertEqual(os.waitstatus_to_exitcode(status), 1, output)
            self.assertEqual(output.count(b"Download now? [Y/n]"), 1, output)
            self.assertNotIn(b"Publish these files", output)
            self.assertFalse(self.refs())
            self.assertFalse((self.base / "empty-cache").exists())
        finally:
            os.close(terminal)
            if status is None:
                os.kill(pid, signal.SIGKILL)
                os.waitpid(pid, 0)

    def test_native_loopback_capture(self):
        (self.project / "screenshot.png").unlink()
        native = self.base / "native"
        native.write_text('''#!/usr/bin/env python3
import base64, json, os, threading
from http.server import HTTPServer, BaseHTTPRequestHandler
assert os.environ["TRUSSC_MCP"] == "1"
assert os.environ["TRUSSC_MCP_HOST"] == "127.0.0.1"
assert os.environ["TRUSSC_MCP_PORT"] == "0"
assert os.environ["TRUSSC_MCP_TOKEN"] == ""
class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args): pass
    def do_POST(self):
        request = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        tool = request["params"]["name"]
        content = [{"type":"image", "mimeType":"image/png", "data":os.environ["SHARE_PNG"]}] if tool == "tc_get_screenshot" else []
        body = json.dumps({"jsonrpc":"2.0", "id":1, "result":{"content":content}}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)
        if tool == "tc_quit": threading.Thread(target=server.shutdown).start()
server = HTTPServer(("127.0.0.1", 0), Handler)
print("HTTP server listening on http://127.0.0.1:" + str(server.server_port) + "/mcp", flush=True)
server.serve_forever()
server.server_close()
''', encoding="utf-8")
        native.chmod(0o755)
        self.env.update(TRUSSC_INTERNAL_SHARE_NATIVE_BIN=str(native), SHARE_PNG=base64.b64encode(PNG).decode("ascii"),
                        TRUSSC_MCP_HOST="inherited.invalid", TRUSSC_MCP_PORT="12345", TRUSSC_MCP_TOKEN="inherited")
        self.cli()
        self.assertEqual((self.project / "screenshot.png").read_bytes(), PNG)
        self.assertIn("screenshot.png", self.files())


if __name__ == "__main__":
    unittest.main()
