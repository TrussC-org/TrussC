#!/usr/bin/env python3
"""Compile production Win32/Web key character helpers against native boundary mocks."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[3]


class KeyCharHelpers(unittest.TestCase):
    def test_conversions(self):
        header = (ROOT / 'core/include/tc/app/backend/tc_app.h').read_text(encoding='utf-8')
        def extract(start, end):
            begin = header.index(start)
            return header[begin:header.index(end, begin)]
        win = extract('static uint32_t _sapp_tc_win32_key_to_unicode(',
                      'static void _sapp_tc_win32_key_event(')
        web = extract('_SOKOL_PRIVATE uint32_t _sapp_tc_emsc_key_char(',
                      '_SOKOL_PRIVATE bool _sapp_tc_emsc_is_char_key(')
        source = r'''
#include <cstdint>
#include <cassert>
#include <cstring>
#include <cstdio>
#define _SOKOL_PRIVATE static
#define SOKOL_ASSERT assert
constexpr uint32_t SAPP_MODIFIER_SHIFT = 1, SAPP_MODIFIER_ALT = 4;
using UINT = unsigned; using BYTE = unsigned char; using WCHAR = uint16_t;
constexpr int VK_SHIFT = 16, VK_CAPITAL = 20;
bool windows10 = true, caps = false;
int count = 1, conversions = 0;
WCHAR result[4] = {'a', 0, 0, 0};
bool _sapp_tc_win32_is_win10_or_greater() { return windows10; }
int GetKeyState(int) { return caps; }
void* GetKeyboardLayout(int) { return nullptr; }
int ToUnicodeEx(UINT, UINT, const BYTE* state, WCHAR* chars, int size, unsigned flags, void*) {
    ++conversions; assert(size == 4 && flags == 4);
    for (int i = 0; i < 256; ++i) {
        assert(state[i] == (i == VK_SHIFT ? 0x80 : i == VK_CAPITAL && caps ? 1 : 0));
    }
    std::memcpy(chars, result, sizeof(result)); return count;
}
struct EmscriptenKeyboardEvent { bool altKey = false; char key[32] = {}; };
''' + win + web + r'''
int main() {
    auto convert = [] { return _sapp_tc_win32_key_to_unicode(65, 30, SAPP_MODIFIER_SHIFT); };
    assert(convert() == 'a'); caps = true; assert(convert() == 'a');
    count = -1; result[0] = '^'; assert(convert() == '^');
    count = 2; result[0] = 0xD83D; result[1] = 0xDE00; assert(convert() == 0x1F600);
    count = 1; assert(convert() == 0); result[0] = 0xDC00; assert(convert() == 0);
    result[0] = 0x7F; assert(convert() == 0); result[0] = 0x1F; assert(convert() == 0);
    count = 2; result[0] = 'a'; result[1] = 'b'; assert(convert() == 0);
    count = 0; assert(convert() == 0);
    const int before = conversions; windows10 = false; assert(convert() == 0);
    windows10 = true; assert(_sapp_tc_win32_key_to_unicode(65, 30, SAPP_MODIFIER_ALT) == 0);
    assert(conversions == before);
    EmscriptenKeyboardEvent event;
    auto test = [&](const char* text, uint32_t expected) {
        std::strcpy(event.key, text); assert(_sapp_tc_emsc_key_char(&event) == expected);
    };
    test("a", 'a'); test("A", 'A'); test("\xC3\xA9", 0xE9);
    test("\xE6\x97\xA5", 0x65E5); test("\xF0\x9F\x98\x80", 0x1F600);
    test("", 0); test("Enter", 0); test("Dead", 0); test("ab", 0);
    test("\x1F", 0); test("\x7F", 0); test("\xC3", 0); test("\xC3x", 0);
    event.altKey = true; test("a", 0);
    std::puts("Win32/Web production key character helpers: PASS");
}
'''
        with tempfile.TemporaryDirectory() as folder:
            cpp = Path(folder) / 'probe.cpp'
            binary = Path(folder) / 'probe'
            cpp.write_text(source, encoding='utf-8')
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++20', str(cpp), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)


if __name__ == '__main__':
    unittest.main()
