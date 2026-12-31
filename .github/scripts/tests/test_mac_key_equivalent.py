#!/usr/bin/env python3
"""Headless forwarding probe and Objective-C++ syntax check; run via tcbuild.sh.

AppKit dispatch and real keyboard input still require a macOS device check.
"""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

from test_web_window_controls import body

ROOT = Path(__file__).resolve().parents[3]
NATIVE = (ROOT / 'core/include/tc/app/backend/tc_app.h').read_text(encoding='utf-8')
METHOD = body(NATIVE, '- (BOOL)performKeyEquivalent:')
INCLUDE = ROOT / 'core/include/tc/app/backend'


class MacKeyEquivalent(unittest.TestCase):
    def test_forwarding(self):
        # Execute the production method, adapting only Objective-C syntax.
        method = METHOD.replace('- (BOOL)performKeyEquivalent:(NSEvent*)ev',
                                'bool performKeyEquivalent(NSEvent* ev)')
        method = method.replace('ev.keyCode', 'ev->keyCode').replace(
            'ev.modifierFlags', 'ev->modifierFlags').replace(
            '[self keyDown:ev]', 'keyDown(ev)')
        source = r'''
#include "tc_app.h"
#include <cassert>
#include <cstdio>
#define YES true
#define NO false
constexpr unsigned NSEventModifierFlagCommand = 1u << 20;
constexpr unsigned NSEventModifierFlagControl = 1u << 18;
struct NSEvent { unsigned short keyCode; unsigned modifierFlags; };
// Translation is outside the method under test: feed translated physical keys.
static sapp_keycode _sapp_tc_translate_key(unsigned short code) {
    return static_cast<sapp_keycode>(code);
}
struct View {
    int calls = 0;
    NSEvent* last = nullptr;
    void keyDown(NSEvent* ev) { ++calls; last = ev; }
''' + method + r'''
};
int main() {
    View primary, secondary;
    for (auto* view : {&primary, &secondary}) {
        for (int key = SAPP_KEYCODE_INVALID; key <= SAPP_KEYCODE_MENU; ++key) {
            // Shift, Control, Option, Command, Caps Lock and numeric-pad flags.
            for (unsigned combination = 0; combination < 64; ++combination) {
                unsigned flags = 0;
                const unsigned bits[] = {17, 18, 19, 20, 16, 21};
                for (unsigned bit = 0; bit < 6; ++bit) {
                    if (combination & (1u << bit)) flags |= 1u << bits[bit];
                }
                NSEvent ev{static_cast<unsigned short>(key), flags};
                const bool expected =
                    (key == SAPP_KEYCODE_PERIOD && (flags & NSEventModifierFlagCommand)) ||
                    (key == SAPP_KEYCODE_TAB && (flags & NSEventModifierFlagControl));
                const int previous = view->calls;
                assert(view->performKeyEquivalent(&ev) == expected);
                assert(view->calls == previous + (expected ? 1 : 0));
                if (expected) assert(view->last == &ev);
            }
        }
    }
    std::puts("mac key equivalents: forwarding matrix PASS (two views)");
}
'''
        source = '#include <initializer_list>\n' + source
        with tempfile.TemporaryDirectory() as folder:
            cpp = Path(folder) / 'probe.cpp'
            binary = Path(folder) / 'probe'
            cpp.write_text(source, encoding='utf-8')
            subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++20',
                            '-Wall', '-Wextra', '-Werror', '-I', str(INCLUDE),
                            str(cpp), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_objc_syntax(self):
        clang = shutil.which('clang++')
        self.assertIsNotNone(clang, 'clang++ is required for the syntax check')
        source = r'''
#include "tc_app.h"
typedef bool BOOL;
#define YES true
#define NO false
typedef unsigned long NSEventModifierFlags;
constexpr NSEventModifierFlags NSEventModifierFlagCommand = 1ul << 20;
constexpr NSEventModifierFlags NSEventModifierFlagControl = 1ul << 18;
static sapp_keycode _sapp_tc_translate_key(unsigned short code) {
    return static_cast<sapp_keycode>(code);
}
__attribute__((objc_root_class))
@interface NSEvent
@property(readonly) unsigned short keyCode;
@property(readonly) NSEventModifierFlags modifierFlags;
@end
__attribute__((objc_root_class))
@interface _sapp_tc_view
- (void)keyDown:(NSEvent*)ev;
@end
@implementation _sapp_tc_view
- (void)keyDown:(NSEvent*)ev { (void)ev; }
''' + METHOD + '\n@end\n'
        with tempfile.TemporaryDirectory() as folder:
            mm = Path(folder) / 'probe.mm'
            mm.write_text(source, encoding='utf-8')
            subprocess.run([clang, '-std=c++20', '-fsyntax-only', '-fobjc-arc',
                            '-fobjc-runtime=macosx-10.13', '-Wall', '-Wextra',
                            '-Werror', '-I', str(INCLUDE), str(mm)], check=True)


if __name__ == '__main__':
    unittest.main()
