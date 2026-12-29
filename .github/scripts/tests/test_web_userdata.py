"""Exercise the production Web user-data script with upstream IDBFS records."""
import json
import pathlib
import shutil
import subprocess
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]
FIXTURES = pathlib.Path(__file__).with_name("fixtures")


class WebUserDataTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("node"), "node is unavailable")
    def test_storage(self):
        source = (ROOT / "core/platform/web/userdata.js.in").read_text(encoding="utf-8")
        script = "const template = " + json.dumps(source) + ";\n"
        script += (FIXTURES / "web_userdata.cjs").read_text(encoding="utf-8")
        result = subprocess.run(
            [shutil.which("node"), "--unhandled-rejections=strict", "--test-reporter=tap"],
            input=script, cwd=FIXTURES, text=True, encoding="utf-8",
            capture_output=True, timeout=30,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("# pass 15", result.stdout)
        self.assertIn("# fail 0", result.stdout)


if __name__ == "__main__":
    unittest.main()
