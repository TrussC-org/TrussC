"""Logical console selection and clipboard parity; run through tcbuild.sh."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


@unittest.skipUnless(shutil.which('c++'), 'needs a C++ compiler')
class ConsoleSelectionTests(unittest.TestCase):
    def test_selection_model(self):
        with tempfile.TemporaryDirectory(prefix='console-selection-') as scratch:
            source = Path(scratch) / 'test.cpp'
            source.write_text(r'''
#include "ConsoleSelection.h"
#include <cassert>
#include <limits>
using namespace hubConsole;
int main() {
    Selection s;
    const std::string text = "[12:34:56.789] first\n\n[WARNING] 日本語\nlast";
    s.update("", text);
    assert(s.lines.size() == 4);
    assert(!s.exists() && s.lineCount() == 0);
    assert(!Selection::hitTest(0, 10, 0, false));
    assert(!Selection::hitTest(0, 0, 4, false));
    assert(!Selection::hitTest(-1, 10, 4, false));
    assert(!Selection::hitTest(40, 10, 4, false));
    assert(!Selection::hitTest(std::numeric_limits<float>::infinity(), 10, 4, true));
    assert(Selection::hitTest(0, 10, 4, false) == 0);
    assert(Selection::hitTest(19.9f, 10, 4, false) == 1);
    assert(Selection::hitTest(20, 10, 4, false) == 2);
    assert(Selection::hitTest(-100, 10, 4, true) == 0);
    assert(Selection::hitTest(100, 10, 4, true) == 3);
    s.select(2);
    assert(s.lineCount() == 1);
    assert(copyText(text, s.range()) == "[WARNING] 日本語\n");
    s.select(1, true); // reversed drag / Shift+click, including the blank line
    assert(s.lineCount() == 2);
    assert(s.contains(1) && s.contains(2) && !s.contains(0) && !s.contains(3));
    assert(copyText(text, s.range()) == "\n[WARNING] 日本語\n");
    s.select(3, true);
    assert(copyText(text, s.range()) == lastLines(text, 2));
    s.selectAll();
    assert(s.lineCount() == 4);
    assert(copyText(text, s.range()) == copyText(text, {0, text.size()}));
    assert(copyText(text, s.range()) == lastLines(text, 100));
    s.clear();
    assert(!s.exists() && !s.dragging && copyText(text, s.range()).empty());
    s.select(99);
    assert(!s.exists() && s.lineCount() == 0);
    s.select(1, true); // extend without an anchor starts a new selection
    assert(copyText(text, s.range()) == "\n");
    s.select(2);
    s.update(text, text + " appended\nnext\n");
    assert(copyText(text, s.range()) == "[WARNING] 日本語\n");
    s.update(text + " appended\nnext\n", "trimmed\n");
    assert(!s.exists() && s.lineCount() == 0);
    s.selectAll();
    s.update("trimmed\n", "changed\n"); // equal-length replacement
    assert(!s.exists() && s.lineCount() == 0);
    s.update("changed\n", "");
    s.selectAll();
    assert(!s.exists() && s.lineCount() == 0);
    for (const std::string sample : {"", "\n", "a\n\n", "a\r\nb", "a\nb\n", "a\nb"}) {
        Selection selection;
        selection.update("", sample);
        selection.selectAll();
        assert(copyText(sample, selection.range()) == sample);
        assert(lastLines(sample, 0).empty());
        assert(lastLines(sample, 100) == sample);
        if (!selection.lines.empty()) {
            selection.select(selection.lines.size() - 1);
            assert(copyText(sample, selection.range()) == lastLines(sample, 1));
        }
    }
    // Wrapped rows map to a logical line, never an altered clipboard string.
    const size_t logicalForRow[] = {0, 0, 0, 1, 2, 2, 3};
    s.update("", text);
    s.select(logicalForRow[*Selection::hitTest(11, 10, 7, false)]);
    s.select(logicalForRow[*Selection::hitTest(51, 10, 7, false)], true);
    assert(copyText(text, s.range()) == text.substr(0, text.rfind("last")));
    const std::string large(1024 * 1024, 'x');
    s.update(text, large);
    s.selectAll();
    assert(s.range().end == large.size());
}
''', encoding='utf-8')
            binary = Path(scratch) / 'test'
            subprocess.run(['c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'tools/trusscli/src/hub'), str(source),
                            '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
