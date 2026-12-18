#include <TrussC.h>
#include "tc/app/backend/tc_app_ime.h"
#include "../../common/tcCoreTest.h"
#include "../../common/tcWindowTest.h"
#include "../../common/tcInjectedWindowTest.h"
#include <cstdio>
#define IME_CHECK(condition) do { if (!(condition)) { ++failures; std::fprintf(stderr, "FAIL: %s\n", #condition); } } while (false)
#include <limits>
#include "manual.h"

using namespace tc;
namespace {
int failures = 0;
void decode() {
    const std::vector<uint16_t> units{0x65E5, 0xD83D, 0xDE00, 0x672C};
    auto snapshot = _sapp_tc_ime_decode(units, 3, {0, 1, 1, 2}, {0, 1, 3, 4});
    IME_CHECK(snapshot.text == U"日😀本" && snapshot.caret == 2);
    IME_CHECK(snapshot.selection_start == 1 && snapshot.selection_end == 2);
    IME_CHECK(snapshot.segments.size() == 3 && snapshot.segments[1].start == 1 && snapshot.segments[1].end == 2);
    IME_CHECK(_sapp_tc_ime_decode(units, 2, {}, {}).caret == 1);
    IME_CHECK(_sapp_tc_ime_decode(units, -5, {}, {}).caret == 0);
    IME_CHECK(_sapp_tc_ime_decode(units, 99, {}, {}).caret == 3);
    IME_CHECK(_sapp_tc_ime_decode({0xD800, 'a', 0xDC00}, 3, {}, {}).text == U"\uFFFDa\uFFFD");
    IME_CHECK(_sapp_tc_ime_decode({0xD800}, 1, {}, {}).text == U"\uFFFD");
    for (auto clauses : {std::vector<uint32_t>{0, 999, 4}, {0, 3, 1, 4}, {0, 2, 4}}) {
        auto invalid = _sapp_tc_ime_decode(units, 3, {1}, clauses);
        IME_CHECK(invalid.segments.empty() && invalid.selection_start == invalid.caret);
    }
    auto unknown = _sapp_tc_ime_decode(units, 0, {99, 99, 99, 99}, {});
    IME_CHECK(unknown.segments.size() == 1 && unknown.segments[0].style == _sapp_tc_ime_snapshot::Style::Unspecified);
    IME_CHECK(_sapp_tc_ime_decode({}, 9, {}, {0}).text.empty());
}
void exerciseEvents() {
    tcCoreTest::WindowFixture first(17421), second(17422);
    auto& a = *first.window; auto& b = *second.window;
    tcCoreTest::InjectedWindow nativeA(a, 17421), nativeB(b, 17422);
    auto observer = internal::makeConstructedAppAt<App>(&a.ctx_);
    internal::AppOwnerScope owner(internal::appOwner(*observer));
    int receivedA = 0, receivedB = 0, lower = 0;
    auto listenA = a.events().imeComposition.listen([&](ImeCompositionEventArgs& e) {
        ++receivedA;
        IME_CHECK(internal::currentWindowContext().hostWindow == &a);
        IME_CHECK(e.text == U"😀本" && e.caret == 1 && e.selection.start == 1 && e.selection.end == 2);
        IME_CHECK(e.segments.size() == 1 && e.segments[0].style == ImeCompositionEventArgs::Style::Target);
        e.consumed = true;
    }, 0);
    auto listenLower = a.events().imeComposition.listen([&](auto&) { ++lower; }, 1);
    auto listenB = b.events().imeComposition.listen([&](auto&) { ++receivedB; });
    _sapp_tc_ime_snapshot snapshot = _sapp_tc_ime_decode({0xD83D, 0xDE00, 0x672C}, 2, {0, 0, 1}, {});
    // Select only the target segment for the routing/copy assertion.
    snapshot.segments.erase(snapshot.segments.begin());
    sapp_event event{}; event.type = SAPP_EVENTTYPE_TC_IME_COMPOSITION; event._tc_ime_composition = &snapshot;
    IME_CHECK(nativeA.send(event));
    IME_CHECK(receivedA == 1 && receivedB == 0 && lower == 0);
    IME_CHECK(nativeB.send(event));
    IME_CHECK(receivedA == 1 && receivedB == 1);
    // Unsupported platforms store all setters without native input/side effects.
    for (auto* window : {&a, &b}) {
        window->setImeEnabled(false); window->setImeEnabled(true);
        window->setImePresentation(ImePresentation::Inline);
        window->setImeCaretRect(Rect(20, 30, 1, 18));
        window->setImeCaretRect(Rect(std::numeric_limits<float>::quiet_NaN(), 0, 1, 18));
        window->setImePresentation(ImePresentation::System);
    }
    IME_CHECK(receivedA == 1 && receivedB == 1);
}
void exerciseReentrantCancel(bool fromRaw) {
    tcCoreTest::WindowFixture fixture(17423);
    auto& window = *fixture.window;
    tcCoreTest::InjectedWindow native(window, 17423);
    auto observer = internal::makeConstructedAppAt<App>(&window.ctx_);
    internal::AppOwnerScope owner(internal::appOwner(*observer));
    auto snapshot = _sapp_tc_ime_decode({'a', 'b', 'c'}, 3, {}, {});
    _sapp_tc_ime_snapshot empty;
    auto cancel = [&] {
        window.setImeEnabled(false);
        // Linux's native endpoint is inert. The virtual native producer models
        // the synchronous empty snapshot emitted by Windows when disabling IME.
        sapp_event event{}; event.type = SAPP_EVENTTYPE_TC_IME_COMPOSITION; event._tc_ime_composition = &empty;
        IME_CHECK(native.send(event));
    };
    auto listenerA = window.events().imeComposition.listen([&](ImeCompositionEventArgs& e) {
        if (!fromRaw && !e.text.empty()) cancel();
    }, 0);
    std::vector<std::u32string> seen;
    auto listenerB = window.events().imeComposition.listen([&](ImeCompositionEventArgs& e) {
        seen.push_back(e.text);
    }, 1);
    auto rawA = window.events().rawEvent.listen([&](const sapp_event& e) {
        if (fromRaw && e.type == SAPP_EVENTTYPE_TC_IME_COMPOSITION &&
            !static_cast<const _sapp_tc_ime_snapshot*>(e._tc_ime_composition)->text.empty()) cancel();
    }, 0);
    std::vector<std::u32string> rawSeen;
    auto rawB = window.events().rawEvent.listen([&](const sapp_event& e) {
        if (e.type == SAPP_EVENTTYPE_TC_IME_COMPOSITION)
            rawSeen.push_back(static_cast<const _sapp_tc_ime_snapshot*>(e._tc_ime_composition)->text);
    }, 1);
    sapp_event event{}; event.type = SAPP_EVENTTYPE_TC_IME_COMPOSITION; event._tc_ime_composition = &snapshot;
    IME_CHECK(native.send(event));
    IME_CHECK(seen.size() == 1 && seen.back().empty());
    IME_CHECK(!rawSeen.empty() && rawSeen.back().empty());
    IME_CHECK(rawSeen.size() == (fromRaw ? 1u : 2u));
}
void exerciseFocusCommit(bool resultAfterFocusLoss) {
    tcCoreTest::WindowFixture first(17424), second(17425);
    auto& a = *first.window; auto& b = *second.window;
    tcCoreTest::InjectedWindow nativeA(a, 17424), nativeB(b, 17425);
    auto observer = internal::makeConstructedAppAt<App>(&a.ctx_);
    internal::AppOwnerScope owner(internal::appOwner(*observer));
    std::u32string marked, committedA, committedB;
    auto composition = a.events().imeComposition.listen([&](ImeCompositionEventArgs& e) { marked = e.text; });
    auto charsA = a.events().charInput.listen([&](CharEventArgs& e) {
        IME_CHECK(marked.empty()); committedA += char32_t(e.codepoint);
    });
    auto charsB = b.events().charInput.listen([&](CharEventArgs& e) { committedB += char32_t(e.codepoint); });
    // Localized key metadata never commits text, including repeats/key-up.
    sapp_event key{}; key.type = SAPP_EVENTTYPE_KEY_DOWN;
    key.key_code = SAPP_KEYCODE_A; key.char_code = 0x1F600;
    IME_CHECK(nativeA.send(key));
    key.key_repeat = true; IME_CHECK(nativeA.send(key));
    key.type = SAPP_EVENTTYPE_KEY_UP; IME_CHECK(nativeA.send(key));
    IME_CHECK(committedA.empty() && committedB.empty());
    auto snapshot = _sapp_tc_ime_decode({0x65E5, 0xD83D, 0xDE00}, 3, {}, {});
    _sapp_tc_ime_snapshot empty;
    sapp_event event{}; event.type = SAPP_EVENTTYPE_TC_IME_COMPOSITION; event._tc_ime_composition = &snapshot;
    IME_CHECK(nativeA.send(event) && marked == U"日😀");
    auto loseFocus = [&] {
        sapp_event focus{}; focus.type = SAPP_EVENTTYPE_UNFOCUSED;
        IME_CHECK(nativeA.send(focus));
        focus.type = SAPP_EVENTTYPE_FOCUSED;
        IME_CHECK(nativeB.send(focus));
    };
    // The virtual producer models the OS commit, including a result addressed
    // to A after B gains focus. Focus loss must not block A's final charInput.
    if (resultAfterFocusLoss) loseFocus();
    event._tc_ime_composition = &empty; IME_CHECK(nativeA.send(event));
    event = {}; event.type = SAPP_EVENTTYPE_CHAR;
    for (char32_t scalar : std::u32string_view(U"日😀")) {
        event.char_code = scalar; IME_CHECK(nativeA.send(event));
    }
    if (!resultAfterFocusLoss) loseFocus();
    event.char_code = 'b'; IME_CHECK(nativeB.send(event));
    IME_CHECK(marked.empty() && committedA == U"日😀" && committedB == U"b");
}
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--manual") {
        for (int i = 2; i < argc; ++i) {
            if (std::string(argv[i]) == "--pixel-perfect") imeManual::pixelPerfect = true;
            if (std::string(argv[i]) == "--no-high-dpi") imeManual::highDpi = false;
        }
        return tc::runApp<imeManual::ManualApp>(imeManual::settings("IME A"));
    }
    decode(); exerciseEvents(); exerciseReentrantCancel(false); exerciseReentrantCancel(true);
    exerciseFocusCommit(false); exerciseFocusCommit(true);
    return failures ? 1 : 0;
}
