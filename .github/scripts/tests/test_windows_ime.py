"""Inject production IME wndproc branches against a recording IMM boundary.

No display/Windows runtime needed. Run through tcbuild.sh (the fixture compiles C++).
The full Windows implementation is separately checked by check_windows_sokol_syntax.py.
"""
from pathlib import Path
import subprocess
import tempfile
import unittest
from test_web_window_controls import body

ROOT = Path(__file__).resolve().parents[3]


class WindowsImeTests(unittest.TestCase):
    def test_imgui_window_coordinates(self):
        source = (ROOT / 'addons/tcxImGui/src/tcxImGuiImpl.h').read_text(encoding='utf-8')
        adapter = body(source, 'inline void setCoreImeData(')
        code = r'''
#include <cassert>
#include <unordered_map>
struct ImGuiContext {};
struct ImVec2 { float x=0,y=0; };
struct ImGuiViewport { ImVec2 Pos; };
struct ImGuiPlatformImeData { bool WantVisible, WantTextInput; ImVec2 InputPos; float InputLineHeight; };
namespace trussc {
enum class ImePresentation { System, Inline };
struct Rect { float x,y,width,height; Rect(float a,float b,float c,float d):x(a),y(b),width(c),height(d){} };
struct Window {
    bool open=true,enabled=true; int calls=0;
    ImePresentation presentation=ImePresentation::Inline;
    Rect caret{0,0,0,0};
    bool isOpen() const {return open;}
    void setImePresentation(ImePresentation value) {presentation=value;}
    void setImeEnabled(bool value) {enabled=value;}
    void setImeCaretRect(Rect value) {caret=value;++calls;}
};
namespace internal {
struct WindowContext { Window* hostWindow; float dpiScale; };
bool pixels=false;
bool pixelPerfectMode() {return pixels;}
}
}
namespace tc = trussc;
namespace tcx::imgui::detail {
struct ContextState {const void* owner=nullptr;};
std::unordered_map<ImGuiContext*,ContextState> owners;
auto& contexts() {return owners;}
''' + adapter + r'''
}
int main() {
    using namespace tcx::imgui::detail;
    ImGuiContext a,b,missing;
    tc::Window first,peer;
    tc::internal::WindowContext firstOwner{&first,1.5f},peerOwner{&peer,2.f};
    owners[&a].owner=&firstOwner;owners[&b].owner=&peerOwner;
    ImGuiViewport viewport{{100,200}};
    ImGuiPlatformImeData data{true,true,{120,230},18};
    setCoreImeData(&a,&viewport,&data);
    assert(first.presentation==tc::ImePresentation::System && first.enabled);
    assert(first.caret.x==20 && first.caret.y==30 && first.caret.height==18 && peer.calls==0);
    tc::internal::pixels=true;
    setCoreImeData(&b,&viewport,&data);
    assert(peer.caret.x==40 && peer.caret.y==60 && peer.caret.height==36 && first.calls==1);
    data.WantVisible=false;setCoreImeData(&a,&viewport,&data);
    assert(first.enabled && first.calls==1);
    data.WantTextInput=false;setCoreImeData(&a,&viewport,&data);
    assert(!first.enabled && first.calls==1 && peer.enabled);
    setCoreImeData(&missing,&viewport,&data);
    first.open=false;data.WantVisible=true;setCoreImeData(&a,&viewport,&data);
    assert(!first.enabled && first.calls==1);
}
'''
        with tempfile.TemporaryDirectory(prefix='ime-imgui-fixture-') as temp:
            path = Path(temp)
            (path / 'adapter.cpp').write_text(code, encoding='utf-8')
            subprocess.run(['c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                            str(path / 'adapter.cpp'), '-o', str(path / 'adapter')], check=True)
            subprocess.run([str(path / 'adapter')], check=True)

    def test_messages_and_associations(self):
        header = (ROOT / 'core/include/tc/app/backend/tc_app.h').read_text(encoding='utf-8')
        helper = (ROOT / 'core/include/tc/app/backend/tc_app_win32_ime.h').read_text(encoding='utf-8')
        self.assertNotIn('ImmSetOpenStatus', header + helper)
        procedure = body(header, 'static LRESULT _sapp_tc_wndproc_impl(')
        ime = procedure[procedure.index('        case WM_IME_STARTCOMPOSITION:'):procedure.index('        case WM_SETCURSOR:')]
        char = procedure[procedure.index('        case WM_CHAR:'):procedure.index('        case WM_KEYDOWN:')]
        fields = header[header.index('    bool ime_disabled,'):header.index('    bool from_modal;')]
        code = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <functional>
#include <vector>
#include <string>
#include <cstdlib>
#include <new>
bool watchAllocations=false;
int largeAllocations=0;
void* operator new(size_t bytes) {
    if(watchAllocations && bytes>1024) {++largeAllocations;throw std::bad_alloc();}
    if(void* memory=std::malloc(bytes ? bytes : 1)) return memory;
    throw std::bad_alloc();
}
void operator delete(void* memory) noexcept {std::free(memory);}
void operator delete(void* memory, size_t) noexcept {std::free(memory);}
using HWND = int;
using HIMC = void*;
using LONG = int32_t;
using DWORD = uint32_t;
using UINT = unsigned;
using LPARAM = intptr_t;
using WPARAM = uintptr_t;
using WCHAR = uint16_t;
constexpr bool TRUE=true;
constexpr UINT WM_IME_STARTCOMPOSITION=1, WM_IME_COMPOSITION=2, WM_IME_ENDCOMPOSITION=3,
    WM_IME_SETCONTEXT=4, WM_CHAR=5, WM_SETFOCUS=6, WM_KILLFOCUS=7, WM_IME_CHAR=8;
constexpr int SAPP_EVENTTYPE_TC_IME_COMPOSITION=1, SAPP_EVENTTYPE_CHAR=2,
    SAPP_EVENTTYPE_FOCUSED=3, SAPP_EVENTTYPE_UNFOCUSED=4;
constexpr DWORD GCS_COMPSTR=8, GCS_COMPATTR=16, GCS_COMPCLAUSE=32, GCS_CURSORPOS=128,
    GCS_RESULTSTR=2048, NI_COMPOSITIONSTR=21, CPS_CANCEL=4,
    ISC_SHOWUICOMPOSITIONWINDOW=0x80000000u, CFS_FORCE_POSITION=32, CFS_EXCLUDE=128;
struct POINT { LONG x,y; };
struct RECT { LONG left,top,right,bottom; };
struct COMPOSITIONFORM { DWORD dwStyle=0; POINT ptCurrentPos{}; RECT rcArea{}; };
struct CANDIDATEFORM { DWORD dwIndex=0,dwStyle=0; POINT ptCurrentPos{}; RECT rcArea{}; };
struct sapp_tc_window { uint32_t id; };
struct sapp_event { int type; uint32_t char_code,modifiers; bool key_repeat; const void* _tc_ime_composition; };
struct _sapp_tc_window_t {
    uint32_t win_id;
    HWND hwnd;
    WCHAR surrogate=0;
    float window_scale=1, dpi_scale=1;
''' + fields + r'''
};
_sapp_tc_window_t* windows[3]{};
_sapp_tc_window_t* _sapp_tc_lookup(sapp_tc_window h) {
    for (auto* w : windows) if (w && w->win_id == h.id) return w;
    return nullptr;
}
HIMC contexts[3]{nullptr, reinterpret_cast<HIMC>(101), reinterpret_cast<HIMC>(202)};
int focused=1, acquisitions=0, releases=0, cancels=0, associations=0;
std::string nativeOrder;
std::function<void()> cancelHook;
std::vector<uint16_t> text{0x65E5,0xD83D,0xDE00,0x672C};
std::vector<uint16_t> result{0x65E5,0xD83D,0xDE00,0x672C};
int resultReads=0;
std::vector<uint8_t> attributes{0,1,1,2};
std::vector<uint32_t> clauses{0,1,3,4};
LONG cursor=3;
bool oddLength=false, shortRead=false, negativeLength=false;
LONG attributeLength=-2, clauseLength=-2;
int metadataReads=0;
COMPOSITIONFORM compositions[3]{};
CANDIDATEFORM candidates[3]{};
HWND GetFocus() { return focused; }
HIMC ImmGetContext(HWND h) { ++acquisitions; return contexts[h]; }
void ImmReleaseContext(HWND, HIMC) { ++releases; }
void ImmAssociateContextEx(HWND h, HIMC context, DWORD flags) {
    assert(flags==0); contexts[h]=context; ++associations;nativeOrder.push_back(context ? 'A' : 'D');
}
void ImmNotifyIME(HIMC, DWORD action, DWORD value, DWORD) {
    assert(action==NI_COMPOSITIONSTR && value==CPS_CANCEL); ++cancels;nativeOrder.push_back('C');
    if(cancelHook)cancelHook();
}
LONG ImmGetCompositionStringW(HIMC, DWORD kind, void* data, DWORD capacity) {
    if (kind==GCS_RESULTSTR) ++resultReads;
    if (kind==GCS_CURSORPOS) return cursor;
    const void* source=nullptr; size_t size=0;
    if (kind==GCS_COMPSTR) {source=text.data();size=text.size()*2;}
    if (kind==GCS_RESULTSTR) {source=result.data();size=result.size()*2;}
    if (kind==GCS_COMPATTR) {source=attributes.data();size=attributes.size();}
    if (kind==GCS_COMPCLAUSE) {source=clauses.data();size=clauses.size()*4;}
    if (negativeLength) return -1;
    if (!data && kind==GCS_COMPATTR && attributeLength!=-2) return attributeLength;
    if (!data && kind==GCS_COMPCLAUSE && clauseLength!=-2) return clauseLength;
    if (!data) return LONG(size + (oddLength && (kind==GCS_COMPSTR || kind==GCS_RESULTSTR) ? 1 : 0));
    if (kind==GCS_COMPATTR || kind==GCS_COMPCLAUSE) ++metadataReads;
    assert(capacity>=size); std::memcpy(data,source,size);
    return LONG(size - (shortRead ? 1 : 0));
}
int indexOf(HIMC c) {return c==reinterpret_cast<HIMC>(101) ? 1 : 2;}
void ImmSetCompositionWindow(HIMC c, const COMPOSITIONFORM* form) {compositions[indexOf(c)]=*form;}
void ImmSetCandidateWindow(HIMC c, const CANDIDATEFORM* form) {candidates[indexOf(c)]=*form;}
float nativeScale=1;
void _sapp_tc_win32_update_scale(_sapp_tc_window_t* w) {w->window_scale=nativeScale;}
unsigned _sapp_tc_win32_mods() {return 0;}
std::function<void(_sapp_tc_window_t*,sapp_event*)> receiver;
void _sapp_tc_send(_sapp_tc_window_t* w, sapp_event* e) {receiver(w,e);}
int DefWindowProcW(HWND, UINT, WPARAM, LPARAM);
''' + body(header, 'static void _sapp_tc_win32_char_event(') + r'''
#include "tc/app/backend/tc_app_win32_ime.h"
void _sapp_tc_win32_app_event(_sapp_tc_window_t* w, int type) {sapp_event e{};e.type=type;_sapp_tc_send(w,&e);}
LPARAM defaultFlags=0;
struct ContextUpdate {HWND hwnd; WPARAM active; LPARAM flags;};
std::vector<ContextUpdate> contextUpdates;
int dispatch(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
bool defaultResult=false;
std::vector<UINT> defaultMessages;
int DefWindowProcW(HWND hwnd, UINT msg, WPARAM active, LPARAM flags) {
    defaultMessages.push_back(msg);
    // Record the OS commit chain as well as the production WM_CHAR branch.
    if(defaultResult && msg==WM_IME_COMPOSITION && (flags&GCS_RESULTSTR))
        for(auto unit : result) dispatch(hwnd,WM_IME_CHAR,unit,0);
    if(msg==WM_IME_CHAR) dispatch(hwnd,WM_CHAR,active,0);
    defaultFlags=flags;
    if(msg==WM_IME_SETCONTEXT) contextUpdates.push_back({hwnd,active,flags});
    return 77;
}
int dispatch(HWND hwnd, UINT msg, WPARAM wParam=0, LPARAM lParam=0) {
    auto* w=windows[hwnd];assert(w);
    switch(msg) {
''' + ime + char + r'''
    }
    return DefWindowProcW(hwnd,msg,wParam,lParam);
}
int main() {
    auto* first=new _sapp_tc_window_t{};first->win_id=11;first->hwnd=1;windows[1]=first;
    auto* peer=new _sapp_tc_window_t{};peer->win_id=22;peer->hwnd=2;windows[2]=peer;
    int marked=0, cleared=0, committed=0, peerMarked=0;
    std::u32string chars;
    std::vector<int> order;
    bool closeOnSnapshot=false;
    receiver=[&](_sapp_tc_window_t* w,sapp_event* e) {
        if(e->type==SAPP_EVENTTYPE_TC_IME_COMPOSITION) {
            const auto& s=*static_cast<const _sapp_tc_ime_snapshot*>(e->_tc_ime_composition);
            if(s.text.empty()) {++cleared;order.push_back(1);}
            else {
                ++marked;if(w==peer)++peerMarked;
                assert(s.text==U"日😀本" && s.caret==2 && s.selection_start==1 && s.selection_end==2);
                assert(s.segments.size()==3 && s.segments[1].start==1 && s.segments[1].end==2);
            }
            if(closeOnSnapshot) { windows[w->hwnd]=nullptr;delete w; }
        } else if(e->type==SAPP_EVENTTYPE_CHAR) {++committed;chars.push_back(e->char_code);order.push_back(2);}
    };
    // Defaults and two independent carets at 100/125/150%; logical and pixel units.
    assert(!first->ime_disabled && !first->ime_inline);
    for(float dpi : {1.f,1.25f,1.5f}) {
        nativeScale=dpi;first->dpi_scale=dpi;
        _sapp_tc_win32_ime_configure(first,true,false,true,20,30,1,18,false);
        assert(compositions[1].ptCurrentPos.x==LONG(std::round(20*dpi)));
        assert(candidates[1].rcArea.bottom==LONG(std::round(48*dpi)));
        _sapp_tc_win32_ime_configure(first,true,false,true,20*dpi,30*dpi,dpi,18*dpi,true);
        assert(compositions[1].ptCurrentPos.y==LONG(std::round(30*dpi)));
    }
    // The reported bottom-right caret at 125% stays in client pixels in both
    // forms, with a separate exclusion rectangle rather than a screen origin.
    nativeScale=1.25f;first->dpi_scale=1.25f;
    _sapp_tc_win32_ime_configure(first,true,true,true,868,388,1,18,false);
    assert(compositions[1].dwStyle==CFS_FORCE_POSITION);
    assert(compositions[1].ptCurrentPos.x==1085 && compositions[1].ptCurrentPos.y==485);
    assert(candidates[1].dwIndex==0 && candidates[1].dwStyle==CFS_EXCLUDE);
    assert(candidates[1].ptCurrentPos.x==1085 && candidates[1].ptCurrentPos.y==508);
    assert(candidates[1].rcArea.left==1085 && candidates[1].rcArea.top==485);
    assert(candidates[1].rcArea.right==1086 && candidates[1].rcArea.bottom==508);
    nativeScale=1.5f;first->dpi_scale=1.5f;
    _sapp_tc_win32_ime_configure(first,true,false,true,20,30,1,18,false);
    _sapp_tc_win32_ime_configure(peer,true,true,true,100,200,1,20,false);
    assert(candidates[2].rcArea.left==0); // background setters are retained only
    focused=2;dispatch(2,WM_SETFOCUS);focused=1;
    assert(candidates[2].rcArea.left==150 && candidates[1].rcArea.left==30);
    dispatch(1,WM_IME_SETCONTEXT,1,ISC_SHOWUICOMPOSITIONWINDOW|1);
    assert(defaultFlags==LPARAM(ISC_SHOWUICOMPOSITIONWINDOW|1));
    dispatch(2,WM_IME_SETCONTEXT,1,ISC_SHOWUICOMPOSITIONWINDOW|1);
    assert(defaultFlags==1);
    dispatch(1,WM_IME_STARTCOMPOSITION);
    dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);
    assert(marked==1);
    // Change presentation after activation, retaining composition and candidates.
    const auto updates=contextUpdates.size();
    const int cancelsBeforePresentation=cancels;
    _sapp_tc_win32_ime_configure(first,true,true,true,20,30,1,18,false);
    assert(contextUpdates.size()==updates+1 && contextUpdates.back().hwnd==1);
    assert(contextUpdates.back().active==1 && contextUpdates.back().flags==1);
    assert(first->ime_active && cleared==0 && committed==0 && cancels==cancelsBeforePresentation);
    _sapp_tc_win32_ime_configure(first,true,false,true,20,30,1,18,false);
    assert(contextUpdates.size()==updates+2 && contextUpdates.back().active==1);
    assert(contextUpdates.back().flags==LPARAM(ISC_SHOWUICOMPOSITIONWINDOW|1));
    assert(first->ime_active && cleared==0 && committed==0 && cancels==cancelsBeforePresentation);
    // An inactive window retains its setting until the next activation.
    dispatch(1,WM_IME_SETCONTEXT,0,ISC_SHOWUICOMPOSITIONWINDOW|1);
    const auto inactiveUpdates=contextUpdates.size();
    _sapp_tc_win32_ime_configure(first,true,true,true,20,30,1,18,false);
    assert(contextUpdates.size()==inactiveUpdates);
    dispatch(1,WM_IME_SETCONTEXT,1,ISC_SHOWUICOMPOSITIONWINDOW|1);
    assert(contextUpdates.back().flags==1);
    _sapp_tc_win32_ime_configure(first,true,false,true,20,30,1,18,false);
    // Impossible metadata counts must fail before any large allocation or read.
    const int readsBefore=metadataReads;
    std::vector<uint8_t> invalidAttributes;
    std::vector<uint32_t> invalidClauses;
    attributeLength=0x7fffffff;clauseLength=0x7ffffffc;
    watchAllocations=true;
    try {
        assert(!_sapp_tc_imm_read(contexts[1],GCS_COMPATTR,invalidAttributes,text.size()));
        assert(!_sapp_tc_imm_read(contexts[1],GCS_COMPCLAUSE,invalidClauses,text.size()));
    } catch(const std::bad_alloc&) {assert(false && "metadata allocated before validation");}
    watchAllocations=false;
    assert(largeAllocations==0 && metadataReads==readsBefore);
    assert(invalidAttributes.empty() && invalidClauses.empty());
    attributeLength=clauseLength=-2;
    // Validate failed/changed native buffer sizes without emitting partial data.
    oddLength=true;dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);oddLength=false;
    shortRead=true;dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);shortRead=false;
    negativeLength=true;dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);negativeLength=false;
    assert(marked==1);
    // Commit clears before the sole WM_CHAR path, including a surrogate pair,
    // then the immediate ordinary letter must survive.
    dispatch(1,WM_IME_COMPOSITION,0,GCS_RESULTSTR);
    assert(cleared==1 && committed==0);
    dispatch(1,WM_CHAR,0xD83D);dispatch(1,WM_CHAR,0xDE00);dispatch(1,WM_CHAR,'a');
    dispatch(1,WM_IME_ENDCOMPOSITION);
    assert(chars==U"😀a" && committed==2 && cleared==1 && order[0]==1 && order[1]==2);
    dispatch(1,WM_IME_STARTCOMPOSITION);dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);
    nativeOrder.clear();cancelHook=[&]{dispatch(1,WM_IME_ENDCOMPOSITION);};
    _sapp_tc_win32_ime_configure(first,false,false,true,20,30,1,18,false);
    cancelHook={};assert(nativeOrder=="CD");
    assert(contexts[1]==nullptr && contexts[2]==reinterpret_cast<HIMC>(202) && cleared==2);
    const int toggles=associations;
    _sapp_tc_win32_ime_configure(first,false,false,true,20,30,1,18,false);
    dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);
    assert(associations==toggles && marked==2);
    _sapp_tc_win32_ime_configure(first,true,false,true,20,30,1,18,false);
    assert(contexts[1]==reinterpret_cast<HIMC>(101) && associations==toggles+1);
    dispatch(1,WM_CHAR,'b');assert(chars==U"😀ab");
    dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);
    const int focusAcquisitions=acquisitions, focusCancels=cancels, focusAssociations=associations;
    // SETCONTEXT(false) may arrive while GetFocus still names the old HWND.
    dispatch(1,WM_IME_SETCONTEXT,0,ISC_SHOWUICOMPOSITIONWINDOW|1);
    focused=2;dispatch(1,WM_KILLFOCUS);
    assert(acquisitions==focusAcquisitions && cancels==focusCancels && associations==focusAssociations);
    assert(cleared==3 && committed==3 && !first->ime_active);
    dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);assert(marked==3);
    dispatch(2,WM_SETFOCUS);dispatch(2,WM_IME_STARTCOMPOSITION);dispatch(2,WM_IME_COMPOSITION,0,GCS_COMPSTR);
    assert(peerMarked==1 && peer->ime_active && !first->ime_active);
    // Default contexts can be shared by windows on one thread. Disabling or
    // closing an unfocused inactive window must not cancel the focused peer.
    contexts[1]=contexts[2];const int beforeCancel=cancels;
    _sapp_tc_win32_ime_configure(first,false,false,true,20,30,1,18,false);
    _sapp_tc_win32_ime_cancel(first);
    assert(cancels==beforeCancel && peer->ime_active);
    _sapp_tc_win32_ime_configure(first,true,false,true,20,30,1,18,false);
    assert(candidates[2].rcArea.left==150); // background caret cannot move peer UI
    contexts[1]=reinterpret_cast<HIMC>(101);
    dispatch(2,WM_IME_ENDCOMPOSITION);assert(cleared==4);
    // Close in a composition callback: production code must never reuse w.
    closeOnSnapshot=true;dispatch(2,WM_IME_COMPOSITION,0,GCS_COMPSTR);
    assert(windows[2]==nullptr);
    closeOnSnapshot=false;
    // Closing while composing cancels without synthesizing committed text.
    focused=1;dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);
    _sapp_tc_win32_ime_cancel(first);assert(!first->ime_active && committed==3 && cleared==5);
    assert(cancels==2 && acquisitions==releases);
    // A listener disabling IME on nonempty preedit receives a nested clear.
    auto normalReceiver=receiver;
    std::vector<size_t> nestedSnapshots;
    receiver=[&](_sapp_tc_window_t* w,sapp_event* e) {
        normalReceiver(w,e);
        if(e->type==SAPP_EVENTTYPE_TC_IME_COMPOSITION) {
            const auto& s=*static_cast<const _sapp_tc_ime_snapshot*>(e->_tc_ime_composition);
            nestedSnapshots.push_back(s.text.size());
            if(!s.text.empty()) _sapp_tc_win32_ime_configure(w,false,false,true,20,30,1,18,false);
        }
    };
    dispatch(1,WM_IME_COMPOSITION,0,GCS_COMPSTR);
    assert((nestedSnapshots==std::vector<size_t>{3,0}));
    assert(first->ime_disabled && !first->ime_active && contexts[1]==nullptr && committed==3);
    assert(acquisitions==releases);
    // Full Inline/System commits and focus transitions in both directions.
    // No IMM operation is allowed during focus loss: model a provider that
    // would reactivate the old HWND if our code called cancellation there.
    peer=new _sapp_tc_window_t{};peer->win_id=22;peer->hwnd=2;windows[2]=peer;
    std::u32string markedText[3];
    receiver=[&](_sapp_tc_window_t* w,sapp_event* e) {
        if(e->type==SAPP_EVENTTYPE_TC_IME_COMPOSITION)
            markedText[w->hwnd]=static_cast<const _sapp_tc_ime_snapshot*>(e->_tc_ime_composition)->text;
        if(e->type==SAPP_EVENTTYPE_CHAR) {
            assert(markedText[w->hwnd].empty());
            ++committed;chars.push_back(e->char_code);
        }
    };
    for(bool inlineMode : {false,true}) {
        for(bool resultAfterFocusLoss : {false,true}) {
            for(int old : {1,2}) {
                focused=old;
                auto* losing=windows[old];
                _sapp_tc_win32_ime_configure(losing,true,inlineMode,true,868,388,1,18,false);
                dispatch(old,WM_IME_SETCONTEXT,1,ISC_SHOWUICOMPOSITIONWINDOW|1);
                defaultMessages.clear();
                const auto startResult=dispatch(old,WM_IME_STARTCOMPOSITION);
                const auto compositionResult=dispatch(old,WM_IME_COMPOSITION,0,GCS_COMPSTR);
                assert(startResult==(inlineMode ? 0 : 77) && compositionResult==(inlineMode ? 0 : 77));
                assert(std::count(defaultMessages.begin(),defaultMessages.end(),WM_IME_STARTCOMPOSITION)==(inlineMode ? 0 : 1));
                assert(std::count(defaultMessages.begin(),defaultMessages.end(),WM_IME_COMPOSITION)==(inlineMode ? 0 : 1));
                assert(markedText[old]==U"日😀本");
                auto commitResult=[&] {
                    const int before=committed, reads=resultReads;
                    chars.clear();defaultMessages.clear();defaultResult=true;
                    dispatch(old,WM_IME_COMPOSITION,0,GCS_RESULTSTR);
                    assert(chars==U"日😀本" && committed==before+3);
                    assert(resultReads==reads+(inlineMode ? 2 : 0));
                    assert(std::count(defaultMessages.begin(),defaultMessages.end(),WM_IME_COMPOSITION)==(inlineMode ? 0 : 1));
                    if(inlineMode) {
                        // Extra IME_CHARs cannot generate duplicate WM_CHARs.
                        for(auto unit : result) assert(dispatch(old,WM_IME_CHAR,unit)==0);
                        assert(committed==before+3 && defaultMessages.empty());
                    }
                    dispatch(old,WM_IME_ENDCOMPOSITION);
                    dispatch(old,WM_CHAR,'a');assert(chars==U"日😀本a");
                    defaultResult=false;
                };
                if(!resultAfterFocusLoss) commitResult();
                const int gets=acquisitions, drops=cancels, binds=associations;
                cancelHook=[&]{focused=old;};
                dispatch(old,WM_IME_SETCONTEXT,0,ISC_SHOWUICOMPOSITIONWINDOW|1);
                focused=3-old;dispatch(old,WM_KILLFOCUS);
                assert(focused==3-old && acquisitions==gets && cancels==drops && associations==binds);
                assert(!losing->ime_active && markedText[old].empty());
                cancelHook={};
                // Results can arrive before or after keyboard focus moves.
                if(resultAfterFocusLoss) commitResult();
                dispatch(3-old,WM_SETFOCUS);
                assert(focused==3-old);
            }
        }
    }
    // A failed Inline read emits no partial/zero-filled result.
    focused=1;_sapp_tc_win32_ime_configure(first,true,true,false,0,0,0,0,false);
    const int beforeBadResult=committed;
    for(int failure=0;failure<3;++failure) {
        oddLength=failure==0;shortRead=failure==1;negativeLength=failure==2;
        dispatch(1,WM_IME_COMPOSITION,0,GCS_RESULTSTR);
    }
    oddLength=shortRead=negativeLength=false;
    assert(committed==beforeBadResult && acquisitions==releases);
    windows[2]=nullptr;delete peer;
    windows[1]=nullptr;delete first;
}
'''
        with tempfile.TemporaryDirectory(prefix='ime-fixture-') as temp:
            path = Path(temp)
            (path / 'ime.cpp').write_text(code, encoding='utf-8')
            subprocess.run(['c++', '-std=c++20', '-Wall', '-Wextra', '-Werror',
                            '-I', str(ROOT / 'core/include'), str(path / 'ime.cpp'),
                            '-o', str(path / 'ime')], check=True)
            subprocess.run([str(path / 'ime')], check=True)


if __name__ == '__main__':
    unittest.main()
