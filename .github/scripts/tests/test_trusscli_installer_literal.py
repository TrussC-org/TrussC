"""The embedded installer script must stay compilable with MSVC."""
import re
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[3] / 'tools/trusscli/src/EmscriptenInstaller.inc'
# MSVC rejects a single string literal above 16380 bytes (error C2026).
LIMIT = 16000


class InstallerLiteralTests(unittest.TestCase):
    def test_every_raw_literal_piece_fits_msvc(self):
        text = SOURCE.read_text(encoding='utf-8')
        pieces = re.findall(r'R"EMSDKCMAKE\((.*?)\)EMSDKCMAKE"', text, re.S)
        self.assertTrue(pieces)
        for index, piece in enumerate(pieces):
            # A CRLF checkout adds one byte per line.
            size = len(piece.encode('utf-8')) + piece.count('\n')
            self.assertLess(size, LIMIT, f'piece {index} is {size} bytes')


if __name__ == '__main__':
    unittest.main()
