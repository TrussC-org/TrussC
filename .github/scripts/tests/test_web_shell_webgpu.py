"""Exercise the real Web shell and adapter notification without a browser/GPU."""
import pathlib
import shutil
import subprocess
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[3]


class WebShellWebGPUTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("node"), "node is unavailable")
    def test_webgpu_startup_and_webgl2_isolation(self):
        fixture = pathlib.Path(__file__).with_name("fixtures") / "web_shell_webgpu.cjs"
        result = subprocess.run(
            [shutil.which("node"), "--unhandled-rejections=strict", str(fixture)],
            cwd=ROOT, text=True, encoding="utf-8", capture_output=True, timeout=30,
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("PASS: WebGPU shell messages", result.stdout)


if __name__ == "__main__":
    unittest.main()
