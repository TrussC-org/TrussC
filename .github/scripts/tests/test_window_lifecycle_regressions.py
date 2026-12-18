#!/usr/bin/env python3
"""Run production macOS rejection and Android frame-entry control flow with stubs.

No Apple/Android SDK or device claim. TC_WINDOW_REVIEW_SOURCE selects a private
source overlay for regressions/mutations; missing files fall back to this tree.
"""
from pathlib import Path
import os
import subprocess
import tempfile
from test_web_window_controls import body

ROOT = Path(__file__).resolve().parents[3]


def read(name):
    overlay = Path(os.environ.get('TC_WINDOW_REVIEW_SOURCE', ROOT)) / name
    return (overlay if overlay.exists() else ROOT / name).read_text(encoding='utf-8')


def main():
    native = read('core/include/tc/app/backend/tc_app.h')
    runtime = read('core/include/tc/app/tcWindowRuntime.cpp')
    global_source = read('core/include/tc/app/tcGlobal.cpp')
    window = read('core/include/tc/app/tcWindow.h')
    constructor = body(native, 'static _sapp_tc_window_t* _sapp_tc_mac_create_window_ex(')
    # Keep the entire published-but-not-ready interval, including rejection.
    rejection = constructor[constructor.index('_sapp_tc_creation_transaction creation('):
                            constructor.index('w->ready = true;')]
    android = native[native.index('/* ---- multi-window API: explicit platform gap on Android') :]
    android = android[:android.index('void sapp_tc_window_set_title(')]
    query = body(android, 'bool sapp_tc_window_occluded(')
    message_handler = body(native, '_SOKOL_PRIVATE int _sapp_tc_android_main_cb(')
    messages = message_handler[message_handler.index('case _SOKOL_ANDROID_MSG_RESUME:'):
                               message_handler.index('case _SOKOL_ANDROID_MSG_SET_NATIVE_WINDOW:')]
    code = r'''
#include <cstdio>
#include <cstdint>
#include <cstddef>
#include <vector>
#include <algorithm>
#include "tc_app_window_creation.h"
#define __ANDROID__ 1
int failures=0;
void check(const char* label, bool ok) {
    printf("window-lifecycle: %s: %s\n", label, ok?"PASS":"FAIL"); failures+=!ok;
}
namespace mac {
struct _sapp_tc_window_t {
    unsigned win_id=19; bool constructing=false,ready=false;
    struct { bool (*bind_cb)(unsigned,void*)=nullptr; void* user_data=nullptr; } desc;
};
struct { _sapp_tc_window_t* windows[2]{}; const char* create_error=nullptr; } _sapp_tc;
int unwound=0, bound=0;
void _sapp_tc_mac_unwind(_sapp_tc_window_t* w) {
    check("macOS registry removed before failure unwind", _sapp_tc.windows[0]!=w && _sapp_tc.windows[1]!=w);
    ++unwound; delete w;
}
''' + body(native, 'static _sapp_tc_window_t* _sapp_tc_mac_fail(') + r'''
bool reject(unsigned id, void*) {
    ++bound;
    check("macOS binder sees published native identity", _sapp_tc.windows[1] && _sapp_tc.windows[1]->win_id==id);
    return false;
}
_sapp_tc_window_t* publish(_sapp_tc_window_t* w, size_t slot) {
''' + rejection + r'''
    creation.commit();
    return w;
}
void run() {
    auto* w=new _sapp_tc_window_t; w->desc.bind_cb=reject;
    auto* result=publish(w,1);
    check("macOS rejection clears slot and unwinds exactly once", !result && !_sapp_tc.windows[1] && bound==1 && unwound==1);
    // Termination only visits published entries; do not dereference a failed slot.
    int termination_visits=0;
    for (auto* record : _sapp_tc.windows) if (record) ++termination_visits;
    check("macOS termination cannot revisit rejected record", termination_visits==0);
}
}
namespace mobile {
enum sapp_event_type { SAPP_EVENTTYPE_UNFOCUSED, SAPP_EVENTTYPE_SUSPENDED,
    SAPP_EVENTTYPE_ICONIFIED, SAPP_EVENTTYPE_RESUMED, SAPP_EVENTTYPE_RESTORED };
struct sapp_tc_window { unsigned id; };
struct sapp_tc_window_metadata {
    int fb_width=0, fb_height=0, width=0, height=0, sample_count=0, color_format=0, depth_format=0;
    float dpi_scale=1; bool pointer_locked=false, reliable_button_bits=false;
    double source_interval=0;
    bool hidden=false, trust_hidden_signals=false, iconified=false, occluded=false, drawable_available=false;
};
struct Window;
struct WindowContext {
    Window* hostWindow=nullptr; float dpiScale=1;
    bool isMain=true, suspended=false, lifecycleSuspended=false, visibilityPaused=false, mainUpdateCallTimeInitialized=true;
};
struct Window {
    struct { sapp_tc_window_metadata metadata; sapp_tc_window handle{1}; bool lastDeliveredHidden=false,visibilityReady=false,explicitHideSuspended=false; } binding_;
    WindowContext ctx;
    int dispatchDepth_=0;
    bool isOpen() const { return true; }
    bool isOccluded() const;
    WindowContext& context() { return ctx; }
};
''' + body(window, 'inline bool Window::isOccluded() const') + r'''
Window owner;
Window* resolveWindow() { return &owner; }
WindowContext* currentWindowCtx() { return &owner.ctx; }
constexpr bool supportsSecondaryWindows() { return false; }
Window* openWindows[1]={&owner};
// Only used by the discarded desktop branch of visibility observation.
auto& windows() { return openWindows; }
struct WindowRequestAccess {
    static WindowContext& context(Window& w) { return w.ctx; }
    static auto& binding(Window& w) { return w.binding_; }
    static void applyPendingApp(Window&) {}
};
bool refreshWindowMetadata(Window&) { return true; } // single-window binding has no operations
void syncWindowAppSize(Window&, bool) {}
int queries=0;
constexpr int EGL_NO_SURFACE=0;
struct { struct { bool has_resumed=false, has_focus=false; int surface=1; } android; } _sapp_tc;
''' + query + r'''
bool sapp_isvalid() { return true; }
int sapp_width() { return 100; } int sapp_height() { return 100; }
int sapp_sample_count() { return 1; } float sapp_dpi_scale() { return 1; }
int sapp_color_format() { return 1; } int sapp_depth_format() { return 2; }
double sapp_frame_duration() { return 1.0/120.0; }
void publishWindowMetadata(Window& w, const sapp_tc_window_metadata& m) {
    ++queries; w.binding_.metadata=m;
    w.ctx.suspended=m.trust_hidden_signals && (m.iconified || m.occluded);
}
''' + body(runtime, 'void refreshSelectedWindowMetadata()') + r'''
''' + body(runtime, 'bool refreshWindowEntryMetadata(') + '\n' + body(global_source, 'void observeWindowVisibility(').replace('openWindows()', 'windows()').replace('trussc::internal::WindowRequestAccess::', 'WindowRequestAccess::') + r'''
enum class VisibilityDelivery { Drop, RawOnly, RawThenTyped };
struct sapp_event {
    sapp_event_type type{}; uint64_t frame_count=0;
    int window_width=0,window_height=0,framebuffer_width=0,framebuffer_height=0;
};
uint64_t sapp_frame_count() { return 0; }
std::vector<int> visibilityTrace;
''' + body(runtime, 'VisibilityDelivery prepareWindowVisibilityDelivery(') + r'''
struct WindowEventContext { float dpiScale; bool pointerLocked, reliableButtonBits; };
void convertWindowEvent(const sapp_event* event, Window& window, const WindowEventContext& = {}) {
    const auto delivery=prepareWindowVisibilityDelivery(window,event->type);
    if(delivery==VisibilityDelivery::Drop)return;
    check("mobile raw listener sees authoritative getter and ctx",window.ctx.suspended==window.isOccluded());
    visibilityTrace.push_back(event->type);
    if(delivery==VisibilityDelivery::RawThenTyped)visibilityTrace.push_back(window.isOccluded()?20:40);
}
''' + body(runtime, 'void deliverPendingWindowVisibilityAtReadyEntry(') + r'''
void _sapp_tc_android_app_event(sapp_event_type type) {
    refreshSelectedWindowMetadata(); observeWindowVisibility(owner.ctx,type);
    sapp_event event{};event.type=type;convertWindowEvent(&event,owner);
    deliverPendingWindowVisibilityAtReadyEntry(owner);
}
#define _SAPP_INFO(x) ((void)0)
enum { _SOKOL_ANDROID_MSG_RESUME, _SOKOL_ANDROID_MSG_PAUSE,
       _SOKOL_ANDROID_MSG_FOCUS, _SOKOL_ANDROID_MSG_NO_FOCUS };
void message(int msg) {
    switch(msg) {
''' + messages + r'''
    }
}
void frame(bool hidden) {
    const int before=queries;
    refreshWindowEntryMetadata(owner);
    check("single-window frame refreshes native observation", queries==before+1);
    check("frame getter and suspension follow current native lifecycle/focus", owner.isOccluded()==hidden && owner.ctx.suspended==hidden);
    check("mobile lifecycle suspension remains distinct from visibility", owner.ctx.lifecycleSuspended == ! _sapp_tc.android.has_resumed);
    deliverPendingWindowVisibilityAtReadyEntry(owner);
}
void run() {
    message(_SOKOL_ANDROID_MSG_RESUME);
    check("lifecycle-first ready entry sends a matching hidden pair",visibilityTrace==std::vector<int>{SAPP_EVENTTYPE_RESUMED,SAPP_EVENTTYPE_SUSPENDED,20});
    message(_SOKOL_ANDROID_MSG_FOCUS); frame(false);
    message(_SOKOL_ANDROID_MSG_PAUSE); message(_SOKOL_ANDROID_MSG_NO_FOCUS); frame(true);
    message(_SOKOL_ANDROID_MSG_RESUME);
    check("resume before focus retains current hidden native snapshot", owner.isOccluded());
    frame(true);
    message(_SOKOL_ANDROID_MSG_FOCUS); // emits no event and changes no dimensions
    frame(false);
    message(_SOKOL_ANDROID_MSG_PAUSE); frame(true); // focus alone must not erase pause
    message(_SOKOL_ANDROID_MSG_RESUME); frame(false);
    visibilityTrace.clear();
    message(_SOKOL_ANDROID_MSG_PAUSE);message(_SOKOL_ANDROID_MSG_NO_FOCUS);frame(true);
    message(_SOKOL_ANDROID_MSG_RESUME);frame(true);
    check("resume before focus does not report visible twice",visibilityTrace==std::vector<int>{SAPP_EVENTTYPE_SUSPENDED,20,SAPP_EVENTTYPE_RESUMED});
    message(_SOKOL_ANDROID_MSG_FOCUS);frame(false);
    check("focus snapshot delivers raw then typed visible once",visibilityTrace==std::vector<int>{SAPP_EVENTTYPE_SUSPENDED,20,SAPP_EVENTTYPE_RESUMED,SAPP_EVENTTYPE_RESUMED,40});
    frame(false);check("repeated focus snapshot is silent",std::count(visibilityTrace.begin(),visibilityTrace.end(),40)==1);
    visibilityTrace.clear();_sapp_tc_android_app_event(SAPP_EVENTTYPE_SUSPENDED);
    check("lifecycle notice alone does not imply a visibility change",visibilityTrace==std::vector<int>{SAPP_EVENTTYPE_SUSPENDED}&&!owner.ctx.suspended);
}
}
int main() { mac::run(); mobile::run(); return failures?1:0; }
'''
    variants=[('baseline',code)]
    if os.environ.get('TC_VISIBILITY_LIFECYCLE_MUTATIONS'):
        edits=[
            ('single_late_observation', 'if constexpr (supportsSecondaryWindows()) { if (b.visibilityReady) return; }', 'if (b.visibilityReady) return;'),
            ('lifecycle_snapshot_overwrite', 'ctx.lifecycleSuspended = true;', 'ctx.suspended = true; ctx.lifecycleSuspended = true;'),
            ('lifecycle_raw_name_as_visibility', 'if ((type == SAPP_EVENTTYPE_SUSPENDED) != hidden)\n        return supportsSecondaryWindows() ? VisibilityDelivery::Drop : VisibilityDelivery::RawOnly;', '/* wrongly reuse lifecycle raw name */'),
            ('single_attempt_not_committed', 'binding.lastDeliveredHidden = hidden;', '/* omit attempt commit */'),
        ]
        for name,old,new in edits:
            assert code.count(old)==1,(name,code.count(old))
            variants.append((name,code.replace(old,new)))
    results=[]
    with tempfile.TemporaryDirectory(prefix='tc-window-lifecycle-') as folder:
        for name,text in variants:
            source,binary=Path(folder)/'probe.cpp',Path(folder)/'probe'
            source.write_text(text,encoding='utf-8')
            subprocess.run([os.environ.get('CXX','c++'),'-std=c++20','-I'+str(ROOT/'core/include/sokol'), '-I'+str(ROOT/'core/include/tc/app/backend'),'-Wall','-Wextra',str(source),'-o',str(binary)],check=True)
            r=subprocess.run([str(binary)],capture_output=True,text=True,encoding='utf-8',timeout=15)
            print(name,r.stdout,flush=True)
            failed=r.stdout.count(': FAIL')
            valid=(r.returncode==0 and not failed) if name=='baseline' else (r.returncode==1 and failed>0)
            results.append(dict(name=name,returncode=r.returncode,failed_assertions=failed,valid=valid))
    if output:=os.environ.get('TC_VISIBILITY_LIFECYCLE_RESULTS'):
        import json
        Path(output).write_text(json.dumps(results,indent=2),encoding='utf-8')
    if any(not r['valid'] for r in results):raise SystemExit(1)


if __name__ == '__main__':
    main()
