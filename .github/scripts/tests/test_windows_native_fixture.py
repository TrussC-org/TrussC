"""Run Windows icon/power policy and native fixture contracts without a GPU."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest
from test_web_window_controls import body

ROOT = Path(__file__).resolve().parents[3]
SOURCE = Path(os.environ.get('TC_WIN32_FIXTURE_SOURCE', ROOT / 'core/tests/nativeWindow/win32.cpp'))
HEADER = Path(os.environ.get('TC_WIN32_FIXTURE_HEADER', ROOT / 'core/include/tc/app/backend/tc_app.h'))


class NativeFixtureTests(unittest.TestCase):

    def test_per_window_max_frame_latency(self):
        header = HEADER.read_text(encoding='utf-8')
        create = body(header, 'static bool _sapp_tc_d3d11_create_swapchain(')
        code = r"""
#include <cassert>
#include <cstring>
#include <initializer_list>
using UINT = unsigned;
using HRESULT = int;
#define __uuidof(type) 0
#define SUCCEEDED(value) ((value) >= 0)
#define FAILED(value) ((value) < 0)
#define _SAPP_TC_RELEASE(obj) do { if (obj) (obj)->Release(); } while (0)
constexpr int DXGI_USAGE_RENDER_TARGET_OUTPUT=1, DXGI_SWAP_EFFECT_FLIP_DISCARD=1,
    DXGI_SCALING_STRETCH=1, DXGI_ALPHA_MODE_IGNORE=1,
    DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT=1,
    DXGI_MWA_NO_ALT_ENTER=1, DXGI_MWA_NO_PRINT_SCREEN=2, SAPP_LOGITEM_OK=0;
struct DXGI_SWAP_CHAIN_DESC1 {
    UINT Width,Height,Format;
    struct { int Count; } SampleDesc;
    int BufferUsage,BufferCount,SwapEffect,Scaling,AlphaMode,Flags;
};
struct IUnknown {};
struct IDXGISwapChain2 {
    UINT latency=0;
    int applications=0;
    HRESULT SetMaximumFrameLatency(UINT value) { latency=value; ++applications; return 0; }
    void* GetFrameLatencyWaitableObject() { return this; }
    void Release() {}
};
struct IDXGISwapChain1 : IDXGISwapChain2 {
    int bufferCount=0;
    HRESULT QueryInterface(int, void** out) { *out=static_cast<IDXGISwapChain2*>(this); return 0; }
};
bool waitableSupported=true;
struct IDXGIFactory2 {
    HRESULT CreateSwapChainForHwnd(IUnknown*,void* hwnd,DXGI_SWAP_CHAIN_DESC1* desc,void*,void*,IDXGISwapChain1** out) {
        auto* chain=static_cast<IDXGISwapChain1*>(hwnd);
        if (!waitableSupported && desc->Flags) { chain->bufferCount=desc->BufferCount; return -1; }
        if (!waitableSupported) assert(chain->bufferCount==desc->BufferCount);
        chain->bufferCount=desc->BufferCount;
        *out=chain; return 0;
    }
    void MakeWindowAssociation(void*,int) {}
    void Release() {}
} factory;
struct IDXGIAdapter {
    HRESULT GetParent(int,void** out) { *out=&factory; return 0; }
    void Release() {}
} adapter;
struct IDXGIDevice1 {
    HRESULT GetAdapter(IDXGIAdapter** out) { *out=&adapter; return 0; }
    void Release() {}
} device;
struct Device : IUnknown {
    HRESULT QueryInterface(int,void** out) { *out=&device; return 0; }
} appDevice;
struct { struct { Device* device=&appDevice; struct { int logger=0; } desc; } app; } _sapp_tc;
struct _sapp_tc_window_t {
    int fb_width=80,fb_height=40,color_fmt=1;
    struct { int max_frame_latency=0; } desc;
    void* hwnd;
    IDXGISwapChain1* swap_chain=nullptr;
    UINT swapchain_flags=0;
    void* frame_wait=nullptr;
};
bool _sapp_tc_d3d11_check(HRESULT hr,const char*) { return SUCCEEDED(hr); }
bool _sapp_tc_d3d11_create_render_targets(_sapp_tc_window_t*) { return true; }
int warnings=0;
void _sapp_tc_log(int*,unsigned level,int,unsigned,const char*,const char*,int) {
    assert(level==2); ++warnings;
}
""" + create + r"""
int main() {
    // Distinct swapchains prove that secondary settings cannot alter the main.
    IDXGISwapChain1 launch, secondary;
    _sapp_tc_window_t mainWindow; mainWindow.hwnd=&launch;
    assert(_sapp_tc_d3d11_create_swapchain(&mainWindow));
    assert(launch.bufferCount==3);
    assert(launch.latency==2 && warnings==0 && mainWindow.frame_wait==&launch);
    for (int value : {0,1,2,3,16,-1,17,17}) {
        _sapp_tc_window_t peer; peer.hwnd=&secondary; peer.desc.max_frame_latency=value;
        const int before=warnings;
        assert(_sapp_tc_d3d11_create_swapchain(&peer));
        const bool invalid=value<0 || value>16;
        assert(secondary.latency==UINT(invalid || value==0 ? 2 : value));
        assert(warnings==before+int(invalid));
        assert(peer.frame_wait==&secondary && launch.latency==2);
    }
    assert(launch.applications==1 && secondary.applications==8);
    // Check actual creation descriptors, including the non-waitable retry.
    for (bool supported : {true,false}) {
        waitableSupported=supported;
        for (int value : {1,2,3,16,0,-1,17}) {
            IDXGISwapChain1 chain;
            _sapp_tc_window_t window; window.hwnd=&chain; window.desc.max_frame_latency=value;
            const int before=warnings;
            assert(_sapp_tc_d3d11_create_swapchain(&window));
            const int expected=value==1 ? 2 : value==16 ? 16 : value==3 ? 4 : 3;
            assert(chain.bufferCount==expected);
            assert(warnings==before+int(value<0 || value>16));
            assert(chain.applications==int(supported));
            assert(window.swapchain_flags==(supported ? DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT : 0));
        }
    }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / 'latency.cpp').write_text(code, encoding='utf-8')
            subprocess.run(['c++', '-std=c++20', str(path / 'latency.cpp'), '-o', str(path / 'latency')], check=True)
            subprocess.run([str(path / 'latency')], check=True)

    def test_resize_keeps_created_buffer_count(self):
        header = HEADER.read_text(encoding='utf-8')
        resize = body(header, 'static bool _sapp_tc_d3d11_resize(')
        code = r"""
#include <cassert>
#include <cstddef>
#include <initializer_list>
using UINT = unsigned;
using HRESULT = int;
struct Chain {
    UINT count;
    HRESULT ResizeBuffers(UINT requested, UINT width, UINT height, int format, UINT flags) {
        assert(requested==0); // Preserve the count chosen at creation.
        assert(width==160 && height==90 && format==1 && flags==7);
        if (requested) count=requested;
        return 0;
    }
};
struct Context {
    void OMSetRenderTargets(int,void*,void*) {}
    void Flush() {}
} context;
struct { struct { bool device_lost_notified=false; Context* device_context=&context; } app; } _sapp_tc;
struct _sapp_tc_window_t {
    Chain* swap_chain;
    int fb_width=160,fb_height=90,color_fmt=1;
    UINT swapchain_flags=7;
};
void _sapp_tc_d3d11_destroy_render_targets(_sapp_tc_window_t*) {}
bool _sapp_tc_d3d11_check_device_loss(HRESULT) { return false; }
bool _sapp_tc_d3d11_create_render_targets(_sapp_tc_window_t*) { return true; }
""" + resize + r"""
int main() {
    for (UINT count : {2u,4u,16u}) {
        Chain chain{count};
        _sapp_tc_window_t window{&chain};
        assert(_sapp_tc_d3d11_resize(&window));
        assert(chain.count==count);
    }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / 'resize.cpp').write_text(code, encoding='utf-8')
            subprocess.run(['c++', '-std=c++20', str(path / 'resize.cpp'), '-o', str(path / 'resize')], check=True)
            subprocess.run([str(path / 'resize')], check=True)

    def test_window_class_uses_sized_executable_icons(self):
        header = (ROOT / 'core/include/tc/app/backend/tc_app.h').read_text(encoding='utf-8')
        registration = body(header, 'static bool _sapp_tc_win32_ensure_wndclass(')
        cleanup_start = header.index('    // [TrussC] Release owned icon images')
        cleanup = header[cleanup_start:header.index('    for (int i = 0;', cleanup_start)]
        code = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cwchar>
using HICON = void*;
using DWORD = unsigned long;
constexpr int CS_HREDRAW=1, CS_VREDRAW=2, CS_OWNDC=4, IDC_ARROW=1, IDI_WINLOGO=2;
constexpr int IMAGE_ICON=1, SM_CXICON=0, SM_CYICON=1, SM_CXSMICON=2, SM_CYSMICON=3;
constexpr int ERROR_CLASS_ALREADY_EXISTS=1410, SAPP_LOGITEM_OK=0;
#define HRESULT_FROM_WIN32(value) (value)
struct WNDCLASSEXW {
    unsigned cbSize, style;
    void* lpfnWndProc;
    void* hInstance;
    void* hCursor;
    HICON hIcon, hIconSm;
    const wchar_t* lpszClassName;
};
struct {
    bool wndclass_registered;
    HICON class_icon, class_icon_small;
    struct { struct { int logger; } desc; } app;
} _sapp_tc{};
void* _sapp_tc_wndproc = nullptr;
void* GetModuleHandleW(void*) { return (void*)1; }
void* LoadCursor(void*, int) { return (void*)2; }
int GetSystemMetrics(int metric) { return metric < 2 ? 32 : 16; }
bool resourcePresent = true;
int loads = 0, registrations = 0;
HICON LoadImageW(void* instance, const wchar_t* name, int kind, int width, int height, unsigned flags) {
    assert(instance == (void*)1 && std::wcscmp(name, L"IDI_ICON1") == 0);
    assert(kind == IMAGE_ICON && flags == 0); // Separate owned images, no shared size cache.
    assert(width == (loads == 0 ? 32 : 16) && height == width);
    ++loads;
    return resourcePresent ? (width == 32 ? (void*)3 : (void*)4) : nullptr;
}
HICON LoadIcon(void* instance, int id) { assert(!instance && id == IDI_WINLOGO); return (void*)5; }
bool RegisterClassExW(WNDCLASSEXW* cls) {
    ++registrations;
    assert(cls->cbSize == sizeof(*cls));
    assert(std::wcscmp(cls->lpszClassName, L"SOKOLAPP_TC") == 0);
    assert(cls->hIcon == (resourcePresent ? (void*)3 : (void*)5));
    assert(cls->hIconSm == (resourcePresent ? (void*)4 : (void*)5));
    return true;
}
DWORD GetLastError() { return 0; }
void _sapp_tc_log(...) {}
int releases = 0;
void DestroyIcon(HICON icon) { assert(icon == (void*)3 || icon == (void*)4); ++releases; }
''' + registration + '\nvoid cleanupIcons() {\n' + cleanup + '}\n' + r'''
int main() {
    for (int scenario = 0; scenario < 2; ++scenario) {
        resourcePresent = scenario == 0;
        _sapp_tc = {}; loads = registrations = 0;
        assert(_sapp_tc_win32_ensure_wndclass());
        assert(_sapp_tc_win32_ensure_wndclass()); // Main and secondary share the class.
        assert(loads == 2 && registrations == 1);
        assert(_sapp_tc.class_icon == (resourcePresent ? (void*)3 : nullptr));
        assert(_sapp_tc.class_icon_small == (resourcePresent ? (void*)4 : nullptr));
        releases = 0;
        cleanupIcons(); cleanupIcons();
        assert(releases == (resourcePresent ? 2 : 0));
    }
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / 'icons.cpp').write_text(code, encoding='utf-8')
            subprocess.run(['c++', '-std=c++20', str(path / 'icons.cpp'), '-o', str(path / 'icons')], check=True)
            subprocess.run([str(path / 'icons')], check=True)

    def test_keep_screen_on_power_commands(self):
        header = (ROOT / 'core/include/tc/app/backend/tc_app.h').read_text(encoding='utf-8')
        platform = (ROOT / 'core/platform/win/tcPlatform_win.cpp').read_text(encoding='utf-8')
        state_start = header.index('static bool _sapp_tc_win32_keep_screen_on')
        state = header[state_start:header.index('\n', state_start)]
        setter = body(header, 'extern "C" void sapp_tc_win32_set_keep_screen_on(')
        apply_request = body(platform, 'void applyKeepScreenOn(')
        procedure_start = header.index('static LRESULT _sapp_tc_wndproc_impl(')
        branch_start = header.index('        case WM_SYSCOMMAND:', procedure_start)
        branch_end = header.index('        case WM_ERASEBKGND:', branch_start)
        code = r'''
#include <cassert>
#include <initializer_list>
constexpr unsigned WM_SYSCOMMAND = 0x112, SC_SCREENSAVE = 0xF140;
constexpr unsigned SC_MONITORPOWER = 0xF170, SC_KEYMENU = 0xF100;
constexpr unsigned ES_DISPLAY_REQUIRED = 1, ES_SYSTEM_REQUIRED = 2, ES_CONTINUOUS = 4;
bool fullscreen = false;
bool _sapp_tc_win32_any_fullscreen() { return fullscreen; }
unsigned executionState = ES_CONTINUOUS;
void SetThreadExecutionState(unsigned value) { executionState = value; }
int defaultCalls = 0;
int DefWindowProcW(int, unsigned, unsigned, int) { ++defaultCalls; return 123; }
''' + state + '\n' + setter + '\n' + apply_request + r'''
int powerCommand(int hwnd, unsigned msg, unsigned wParam, int lParam) {
    switch (msg) {
''' + header[branch_start:branch_end] + r'''
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
void expectPowerCommands(int expected) {
    for (int hwnd : {1, 2}) {
        for (unsigned command : {SC_SCREENSAVE, SC_MONITORPOWER}) {
            assert(powerCommand(hwnd, WM_SYSCOMMAND, command, 0) == expected);
            assert(powerCommand(hwnd, WM_SYSCOMMAND, command | 1, 0) == expected);
        }
    }
}
int main() {
    expectPowerCommands(123);
    assert(defaultCalls == 8);
    applyKeepScreenOn(true, false);
    assert(executionState == (ES_CONTINUOUS | ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED));
    expectPowerCommands(0);
    assert(defaultCalls == 8);
    applyKeepScreenOn(true, false);
    expectPowerCommands(0);
    applyKeepScreenOn(false, false);
    assert(executionState == ES_CONTINUOUS);
    expectPowerCommands(123);
    assert(defaultCalls == 16);
    fullscreen = true;
    expectPowerCommands(0);
    applyKeepScreenOn(true, false);
    applyKeepScreenOn(false, false);
    expectPowerCommands(0); // Disabling the request preserves fullscreen suppression.
    assert(defaultCalls == 16);
    fullscreen = false;
    expectPowerCommands(123);
    assert(defaultCalls == 24);
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / 'power.cpp').write_text(code, encoding='utf-8')
            subprocess.run(['c++', '-std=c++20', str(path / 'power.cpp'), '-o', str(path / 'power')], check=True)
            subprocess.run([str(path / 'power')], check=True)

    def test_initial_dimensions_use_granted_client_area(self):
        source = SOURCE.read_text(encoding='utf-8')
        predicate = body(source, 'bool initialDimensionsMatchClient(')
        # Exercise the actual paired startup check as well as the constructor predicate.
        pair_start = source.index('    bool firstClamped = false, otherClamped = false;')
        pair_end = source.index('    check("initial drawing', pair_start)
        pair_check = source[pair_start:pair_end]
        code = r'''
#include <cassert>
using DWORD = unsigned long;
constexpr int GWL_STYLE = -16, GWL_EXSTYLE = -20;
constexpr int FALSE = 0, MONITOR_DEFAULTTONEAREST = 2;
struct RECT { long left, top, right, bottom; };
struct MONITORINFO { unsigned cbSize; RECT rcMonitor, rcWork; unsigned dwFlags; };
RECT clients[3]{}, work{100, 50, 2020, 1210}; // 1920x1160 work area, offset origin.
RECT& granted = clients[1];
bool clientAvailable = true, pixelSizes = false;
unsigned dpi = 96;
bool GetClientRect(int hwnd, RECT* client) { *client = clients[hwnd]; return clientAvailable; }
unsigned getDpi(int) { return dpi; }
long GetWindowLongPtrW(int, int index) { return index == GWL_STYLE ? 0x1234 : 0x5678; }
int MonitorFromWindow(int hwnd, int flags) { assert(flags == MONITOR_DEFAULTTONEAREST); return hwnd; }
bool GetMonitorInfoW(int, MONITORINFO* monitor) {
    assert(monitor->cbSize == sizeof(MONITORINFO));
    monitor->rcWork = work;
    monitor->rcMonitor = {0, 0, 3840, 2160}; // Must use the work area, not the full monitor.
    return true;
}
bool adjustRect(RECT* outer, DWORD style, int menu, DWORD ex, unsigned windowDpi) {
    assert(style == 0x1234 && ex == 0x5678 && menu == FALSE && windowDpi == dpi);
    const float scale = float(dpi) / 96.f;
    outer->left -= int(8 * scale); outer->right += int(8 * scale);
    outer->top -= int(31 * scale); outer->bottom += int(8 * scale);
    return true;
}
bool AdjustWindowRectEx(RECT* outer, DWORD style, int menu, DWORD ex) {
    return adjustRect(outer, style, menu, ex, dpi);
}
struct {
    unsigned (*GetDpiForWindow)(int) = getDpi;
    bool (*AdjustWindowRectExForDpi)(RECT*, DWORD, int, DWORD, unsigned) = adjustRect;
} _sapp_tc;
struct _sapp_tc_window_t {
    int hwnd = 1, frame_count = 0, fb_width = 0, fb_height = 0;
    int win_width = 0, win_height = 0;
    float dpi_scale = 0;
    struct { bool no_high_dpi = false; } desc;
};
''' + predicate + r'''
_sapp_tc_window_t metadata(bool highDpi = true, int hwnd = 1) {
    const float scale = float(dpi) / 96.f;
    _sapp_tc_window_t w;
    w.hwnd = hwnd;
    w.desc.no_high_dpi = !highDpi;
    w.win_width = int(float(clients[hwnd].right) / scale + .5f);
    w.win_height = int(float(clients[hwnd].bottom) / scale + .5f);
    w.fb_width = highDpi ? int(clients[hwnd].right) : w.win_width;
    w.fb_height = highDpi ? int(clients[hwnd].bottom) : w.win_height;
    w.dpi_scale = highDpi ? scale : 1.f;
    return w;
}
bool pairResult;
void check(const char*, bool ok) { pairResult = ok; }
bool startupPairPasses(_sapp_tc_window_t* first, _sapp_tc_window_t* other) {
    const float expected = first->desc.no_high_dpi ? 1.f : float(dpi) / 96.f;
''' + pair_check + r'''
    return pairResult;
}
int main() {
    for (unsigned monitorDpi : {96u, 120u, 144u, 192u}) {
        dpi = monitorDpi;
        const float scale = float(dpi) / 96.f;
        for (bool highDpi : {false, true}) {
            for (bool pixels : {false, true}) {
                pixelSizes = pixels;
                const float clientScale = pixels && highDpi ? 1.f : scale;
                for (bool clamped : {false, true}) {
                    if (clamped && clientScale != 2.f) continue;
                    granted = {0, 0, clamped ? 1924 : int(1001 * clientScale + .5f),
                        clamped ? 1159 : int(667 * clientScale + .5f)};
                    auto w = metadata(highDpi);
                    bool wasClamped = !clamped;
                    assert(initialDimensionsMatchClient(&w, &wasClamped));
                    assert(wasClamped == clamped);
                    if (!clamped) {
                        const float renderScale = highDpi ? scale : 1.f;
                        assert(w.fb_width == (pixels ? 1001 : int(1001 * renderScale + .5f)));
                        assert(w.fb_height == (pixels ? 667 : int(667 * renderScale + .5f)));
                    }
                    auto bad = w; ++bad.fb_width; assert(!initialDimensionsMatchClient(&bad));
                    bad = w; ++bad.fb_height; assert(!initialDimensionsMatchClient(&bad));
                    bad = w; ++bad.win_width; assert(!initialDimensionsMatchClient(&bad));
                    bad = w; ++bad.win_height; assert(!initialDimensionsMatchClient(&bad));
                    bad = w; bad.dpi_scale += .25f; assert(!initialDimensionsMatchClient(&bad));
                    bad = w; bad.frame_count = 1; assert(!initialDimensionsMatchClient(&bad));
                    bad = w; bad.fb_width = 0; assert(!initialDimensionsMatchClient(&bad));
                    clientAvailable = false; assert(!initialDimensionsMatchClient(&w));
                    clientAvailable = true;
                    if (clamped && highDpi) {
                        bad = w; bad.fb_width = 2002; bad.fb_height = 1334;
                        assert(!initialDimensionsMatchClient(&bad));
                    }
                    granted.right = 0; assert(!initialDimensionsMatchClient(&w));
                }
                // Metadata alone must not admit an incorrect ordinary size at any DPI.
                const auto savedWork = work;
                work = {0, 0, 3840, 2160};
                granted = {0, 0, int(1001 * clientScale + .5f), int(667 * clientScale + .5f)};
                --granted.right; auto bad = metadata(highDpi); assert(!initialDimensionsMatchClient(&bad));
                granted.right += 2; bad = metadata(highDpi); assert(!initialDimensionsMatchClient(&bad));
                work = savedWork;
            }
        }
    }
    dpi = 144; pixelSizes = true;
    granted = {0, 0, 1502, 1001}; // Ignored --pixels, with self-consistent metadata.
    auto w = metadata();
    assert(!initialDimensionsMatchClient(&w));
    granted = clients[2] = {0, 0, 1001, 667};
    w = metadata(); auto other = metadata(true, 2);
    assert(startupPairPasses(&w, &other));
    --clients[2].bottom; other = metadata(true, 2);
    assert(!startupPairPasses(&w, &other));
    pixelSizes = false;
    granted = {0, 0, 1501, 1001}; // Wrong ordinary logical-size request at 150%.
    w = metadata(); assert(!initialDimensionsMatchClient(&w));

    dpi = 192;
    granted = {0, 0, 1924, 1159}; w = metadata();
    bool clamped = false;
    assert(initialDimensionsMatchClient(&w, &clamped) && clamped);
    clients[2] = {0, 0, 2002, 1334}; other = metadata(true, 2);
    assert(startupPairPasses(&w, &other)); // Only the main grant is clamped.
    clients[2] = {0, 0, 1900, 1150}; other = metadata(true, 2);
    assert(startupPairPasses(&w, &other)); // Different legitimate clamped grants.
    granted = {0, 0, 2003, 1159}; w = metadata();
    assert(!initialDimensionsMatchClient(&w)); // Oversized request never permits growth.
    granted = {0, 0, 1924, 1335}; w = metadata();
    assert(!initialDimensionsMatchClient(&w));
    granted = {0, 0, 0, 1159}; w = metadata(); assert(!initialDimensionsMatchClient(&w));
    granted = {0, 0, 1924, 0}; w = metadata(); assert(!initialDimensionsMatchClient(&w));

    // Fit includes the frame, uses > (not >=), and is independent for each axis.
    work = {0, 0, 2034, 1412}; // Exactly the requested outer dimensions at 200%.
    granted = {0, 0, 2001, 1334}; w = metadata(); assert(!initialDimensionsMatchClient(&w));
    work.right = 2033; assert(initialDimensionsMatchClient(&w)); // Width alone may shrink.
    granted.bottom = 1333; w = metadata(); assert(!initialDimensionsMatchClient(&w));
    work = {0, 0, 2034, 1411};
    granted = {0, 0, 2002, 1333}; // Height alone may shrink.
    w = metadata(); assert(initialDimensionsMatchClient(&w));
    granted.right = 2001; w = metadata(); assert(!initialDimensionsMatchClient(&w));
    _sapp_tc.AdjustWindowRectExForDpi = nullptr;
    granted.right = 2002; w = metadata(); assert(initialDimensionsMatchClient(&w));
}
'''
        code = '#include <initializer_list>\n' + code
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / 'dimensions.cpp').write_text(code, encoding='utf-8')
            subprocess.run(['c++', '-std=c++20', str(path / 'dimensions.cpp'), '-o', str(path / 'dimensions')], check=True)
            subprocess.run([str(path / 'dimensions')], check=True)

    def test_close_policy_and_session_launch(self):
        source = SOURCE.read_text(encoding='utf-8')
        # Compile the fixture's actual descriptor setup and early launch routing.
        launch = source[source.index('    sapp_desc d{};', source.index('int main(')):
                        source.index('    // Inspect the real launch constructor')]
        callbacks = body(source, 'void close(sapp_tc_window win, void*)')
        if 'bool allowClose(sapp_tc_window win, void*)' in source:
            callbacks = body(source, 'bool allowClose(sapp_tc_window win, void*)') + callbacks
        code = r'''
#include <cstdio>
#include <cstdint>
struct sapp_tc_window { unsigned id; };
struct Window { unsigned win_id; };
Window first{1}, peer{2};
struct {
    Window* windows[2]{&first, &peer};
    struct { bool quit_ordered=false; } app;
} _sapp_tc;
int failures=0, closed=0, quitRequests=0, launches=0, cleanupCalls=0, liveHwnds=0;
bool vetoQuit=false, sessionEnd=false, noHighDpi=false, pixelSizes=false;
bool launchCovered=false, initQuit=false, runLaunch=false;
int launchPolicy=0, legacyFrames=0, cleanupFrames=0;
unsigned lastLaunchId=0;
struct { int presents=0; } *launchProbe=nullptr;
struct sapp_desc {
    int width=0,height=0,_tc_pixel_width=0,_tc_pixel_height=0,_tc_draw_while_hidden=0;
    bool high_dpi=false;
    const char* window_title=nullptr;
    void (*init_cb)()=nullptr, (*frame_cb)()=nullptr, (*cleanup_cb)()=nullptr;
    void (*event_cb)(int)=nullptr;
    bool (*_tc_close_request_cb)(sapp_tc_window,void*)=nullptr;
    void (*_tc_close_cb)(sapp_tc_window,void*)=nullptr;
};
void initialized() {} void frame() {} void legacyEvent(int) {} void cleanup() {}
Window* _sapp_tc_lookup(sapp_tc_window win) {
    for (auto* entry : _sapp_tc.windows) if (entry && entry->win_id==win.id) return entry;
    return nullptr;
}
bool sapp_tc_window_valid(sapp_tc_window win) { return _sapp_tc_lookup(win); }
bool _sapp_tc_win32_request_exit(Window*) { ++quitRequests; return !vetoQuit; }
void sapp_tc_destroy_window(sapp_tc_window win) {
    for (auto*& entry : _sapp_tc.windows) if (entry && entry->win_id==win.id) entry=nullptr;
}
void sapp_quit() { _sapp_tc.app.quit_ordered=true; }
void sapp_run(sapp_desc*) { ++launches; ++cleanupCalls; }
void check(const char* label, bool ok) {
    std::printf("%s: %s\n",label,ok?"PASS":"FAIL"); failures+=!ok;
}
''' + callbacks + '\nint launch() {\n' + launch + r'''
    // Fallthrough is the manual multi-window suite, which requires peers.
    return 2;
}
int main() {
    launch(); // Default mode continues to the manual suite.
    sapp_desc d{};
''' + '\n'.join(line for line in launch.splitlines() if 'd._tc_close_' in line) + r'''
    auto request = [&](unsigned id) {
        if (!d._tc_close_request_cb || d._tc_close_request_cb({id},nullptr))
            if (d._tc_close_cb) d._tc_close_cb({id},nullptr);
    };
    close({2},nullptr);
    check("sibling close disposes without process quit", !sapp_tc_window_valid({2}) && !_sapp_tc.app.quit_ordered && quitRequests==0);
    vetoQuit=true; request(1);
    check("last close veto retains launch window", sapp_tc_window_valid({1}) && !_sapp_tc.app.quit_ordered && quitRequests==1);
    vetoQuit=false; request(1);
    check("accepted last close disposes and quits", !sapp_tc_window_valid({1}) && _sapp_tc.app.quit_ordered && quitRequests==2);
    sessionEnd=true;
    const int result=launch();
    check("session mode returns before peer-dependent suite", result==0 && launches==1 && cleanupCalls==1);
    return failures?1:0;
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / 'probe.cpp').write_text(code, encoding='utf-8')
            subprocess.run(['c++', '-std=c++20', str(path / 'probe.cpp'), '-o', str(path / 'probe')], check=True)
            result = subprocess.run([str(path / 'probe')], capture_output=True, text=True, encoding='utf-8')
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == '__main__':
    unittest.main()
