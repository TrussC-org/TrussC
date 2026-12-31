"""Compile production feature/density selection with deterministic platform stubs.

Run through tcbuild.sh; no GPU or Android SDK is required.
"""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[3]
vulkan = (root / 'core/include/tc/app/backend/tc_app_vulkan.h').read_text(encoding='utf-8')
start = vulkan.index('    if (supports.features.drawIndirectFirstInstance)')
feature = vulkan[start:vulkan.index('    _SAPP_TC_VK_STRUCT(VkDeviceCreateInfo', start)]
android = (root / 'core/include/tc/app/backend/tc_app.h').read_text(encoding='utf-8')
start = android.index('    if (_sapp_tc.android.activity) {', android.index('/* [TrussC] Use actual display density'))
density = android[start:android.index('    if (win_changed || fb_changed || force_update)', start)]
code = r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
constexpr unsigned VK_TRUE = 1;
struct Features { struct { unsigned drawIndirectFirstInstance = 0; } features; };
enum { ACONFIGURATION_DENSITY_DEFAULT = 0, ACONFIGURATION_DENSITY_MEDIUM = 160,
       ACONFIGURATION_DENSITY_ANY = 0xfffe, ACONFIGURATION_DENSITY_NONE = 0xffff };
struct AConfiguration {} config;
struct Activity { void* assetManager = &config; } activity;
struct { struct { Activity* activity = nullptr; } android; float dpi_scale = 0; } _sapp_tc;
int32_t densityValue = 0;
int created = 0, deleted = 0;
bool allocationFails = false;
AConfiguration* AConfiguration_new() { ++created; return allocationFails ? nullptr : &config; }
void AConfiguration_fromAssetManager(AConfiguration* c, void* manager) { assert(c && manager); }
int32_t AConfiguration_getDensity(AConfiguration*) { return densityValue; }
void AConfiguration_delete(AConfiguration*) { ++deleted; }
void update() {
    const int fb_w = 640, win_w = 320;
''' + density + r'''
}
int main() {
    for (unsigned available : {0u, VK_TRUE}) {
        Features supports, required;
        supports.features.drawIndirectFirstInstance = available;
''' + feature + r'''
        assert(required.features.drawIndirectFirstInstance == available);
    }
    _sapp_tc.android.activity = &activity;
    for (int value : {0, 0xfffe, 0xffff, 120, 160, 240, 320, 480, 640}) {
        densityValue = value;
        _sapp_tc.dpi_scale = 99; // A sentinel must reset a previous density.
        update();
        const float expected = (value == 0 || value >= 0xfffe) ? 1.0f : float(value) / 160.0f;
        assert(_sapp_tc.dpi_scale == expected);
        assert(created == deleted);
    }
    allocationFails = true;
    update();
    assert(_sapp_tc.dpi_scale == 1.0f && created == deleted + 1);
    _sapp_tc.android.activity = nullptr;
    update();
    assert(_sapp_tc.dpi_scale == 2.0f); // Preserve the no-activity fallback.
    std::puts("Optional Vulkan feature and Android density: PASS");
}
'''
with tempfile.TemporaryDirectory(prefix='tc-optional-features-') as directory:
    path = Path(directory)
    cpp = path / 'test.cpp'
    cpp.write_text(code, encoding='utf-8')
    binary = path / 'test'
    subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++20', '-Wall', '-Wextra', '-Werror',
                    str(cpp), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True)
