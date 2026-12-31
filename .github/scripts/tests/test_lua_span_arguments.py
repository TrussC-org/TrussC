"""Keep non-owning C++ spans out of generated Lua member and global bindings."""
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[3]


class LuaSpanArgumentsTests(unittest.TestCase):
    def test_member_argument_filter(self):
        self.check_argument_filter('luagen-types/luagen-types.js', '// types-only param list')

    def test_global_argument_filter(self):
        self.check_argument_filter('luagen/luagen.js', '// Qualify a bare')

    def check_argument_filter(self, script, end):
        source = (ROOT / 'addons/tcxLua/tools' / script).read_text(encoding='utf-8')
        helper = source[source.index('const PRIM ='):source.index(end)]
        subprocess.run(['node', '-e', helper + r'''
const assert = require('assert');
for (const type of ['std::span<const unsigned char>', 'std::span<unsigned char>',
                    'std::span<float>', 'std::span<const uint8_t>']) {
    assert.equal(argBindable({ type }), false, type);
}
assert.equal(argBindable({ type: 'const std::string &', isRef: true, isConst: true }), true);
assert.equal(argBindable({ type: 'void *', isPointer: true }), false);
'''], check=True)


if __name__ == '__main__':
    unittest.main()
