"""Child environment round-trip through the production capture path; no SDK or GPU.

Run through tcbuild.sh on Linux, or from an MSVC developer shell on Windows.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]
TESTS = Path(__file__).resolve().parent


class ProcessEnvironmentTests(unittest.TestCase):
    def test_child_prints_native_environment(self):
        with tempfile.TemporaryDirectory(prefix='process-environment-') as temporary:
            scratch = Path(temporary)
            source = ROOT / 'tools/trusscli/src'
            driver = scratch / ('environment.exe' if sys.platform == 'win32' else 'environment')
            # Compile the production quoting function without the unrelated
            # project-generation dependencies in the rest of BuildSetup.cpp.
            # Also compile it on Linux to validate this fixture's extraction.
            setup = (source / 'BuildSetup.cpp').read_text(encoding='utf-8')
            quoting = 'string quoteWindowsArgument' + setup.split('string quoteWindowsArgument', 1)[1]
            quoting = quoting.split('\nbool hasMainHeaderDependencies', 1)[0]
            quote_source = scratch / 'quoting.cpp'
            quote_source.write_text('#include <string>\nusing namespace std;\n' + quoting, encoding='utf-8')
            sources = [str(TESTS / 'process_environment_driver.cpp'), str(source / 'ProcessCapture.cpp'), str(quote_source)]
            if sys.platform == 'win32':
                command = ['cl', '/nologo', '/std:c++17', '/EHsc', '/utf-8', '/W4',
                           '/DNOMINMAX', '/DWIN32_LEAN_AND_MEAN', '/I' + str(source),
                           *sources, '/Fe:' + str(driver), '/link', 'user32.lib',
                           '/MANIFEST:EMBED', '/MANIFESTINPUT:' + str(ROOT / 'core/resources/windows/app.manifest')]
            else:
                command = [os.environ.get('CXX', 'c++'), '-std=c++17', '-pthread',
                           '-Wall', '-Wextra', '-Werror', '-I', str(source), *sources, '-o', str(driver)]
            subprocess.run(command, cwd=scratch, check=True, timeout=120)
            result = subprocess.run([str(driver)], capture_output=True, timeout=60)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertEqual(result.stdout.decode('utf-8'),
                             'C:\\Users\\山田\\日本語 cache\\.emscripten\n'
                             '継承 日本語\n環境の値\n\na=b;"c"\n')


if __name__ == '__main__':
    unittest.main()
