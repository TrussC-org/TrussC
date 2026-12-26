"""Exercise the production Web shell audio unlock hook under Node."""
import json
import pathlib
import shutil
import subprocess
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]


class WebAudioUnlockTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("node"), "node is unavailable")
    def test_audio_unlock(self):
        source = (ROOT / "core/platform/web/shell.html").read_text(encoding="utf-8")
        fixture = pathlib.Path(__file__).with_name("fixtures") / "web_audio_unlock.cjs"
        script = "const productionShell = " + json.dumps(source) + ";\n"
        script += fixture.read_text(encoding="utf-8")
        result = subprocess.run([shutil.which("node"), "--unhandled-rejections=strict"],
                                input=script, text=True, encoding="utf-8", capture_output=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS: Web audio key/pointer unlock, absent devices, retry, and listener cleanup", result.stdout)


if __name__ == "__main__":
    unittest.main()
