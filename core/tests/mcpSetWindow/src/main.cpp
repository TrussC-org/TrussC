#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcInjectedWindowTest.h"
#include "../../common/tcDisplayTest.h"
#include <cstdio>
#include <limits>
#include <thread>

namespace {
#ifndef __EMSCRIPTEN__
using namespace tc;
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("mcpSetWindow: %s: %s\n", label, ok ? "PASS" : "FAIL");
    if (!ok) ++failures;
}
std::string request(const char* name, const json& args) {
    return json{{"jsonrpc", "2.0"}, {"id", 1730}, {"method", "tools/call"},
        {"params", {{"name", name}, {"arguments", args}}}}.dump();
}
json content(const json& reply) {
    if (!reply.contains("result") || reply["result"].value("isError", false)) return nullptr;
    return json::parse(reply["result"]["content"][0]["text"].get<std::string>());
}
json immediate(const char* name, const json& args) {
    return json::parse(mcp::internal::Server::instance().processMessage(request(name, args)));
}
#ifndef __EMSCRIPTEN__
using Reply = std::future<mcp::internal::ReplyThunk>;
Reply queue(const json& args, const char* tool = "tc_set_window") {
    auto promise = std::make_shared<std::promise<mcp::internal::ReplyThunk>>();
    auto future = promise->get_future();
    mcp::internal::getHttpChannel().send(mcp::McpRequest{request(tool, args), promise});
    mcp::processHttpQueue();
    return future;
}
json finish(Reply& future) {
    if (future.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
        throw std::runtime_error("expected completed response");
    return json::parse(future.get()());
}
void frame(tc::Window& window) {
    mcp::internal::drainDeferredResponses(&internal::WindowRequestAccess::context(window), true,
        std::chrono::steady_clock::time_point::min(), false);
}
json applied(tc::Window& window, const json& args) {
    auto future = queue(args);
    for (int i = 0; i < 3; ++i) frame(window);
    return content(finish(future));
}
int px = 10, py = 20, controls = 0, clientSizeQueries = 0;
bool full = false;
void install(tcCoreTest::InjectedWindow& native) {
    native.operations.position = [](const tc::Window&) { return IVec2{px, py}; };
    native.operations.setPosition = [](tc::Window&, int x, int y) { px = x; py = y; ++controls; };
    native.operations.setSize = [](tc::Window& w, double width, double height, bool) {
        auto& b = internal::WindowRequestAccess::binding(w);
        auto& n = *static_cast<tcCoreTest::InjectedWindow*>(b.user);
        n.metadata.fb_width = n.metadata.width = static_cast<int>(width);
        n.metadata.fb_height = n.metadata.height = static_cast<int>(height);
        ++controls;
    };
    native.operations.setFullscreen = [](tc::Window&, bool value) { full = value; ++controls; };
    native.operations.fullscreenPhase = [](const tc::Window&) -> uint32_t { return full ? 2 : 0; };
}

// The display mode exercises production native operations and the host's real
// deferred drain. With no WM, fullscreen can remain false; compare the actual
// state, never mistake a request echo for confirmation from the WM.
struct DisplayApp : App {
    Reply pending;
    size_t phase = 0;
    bool completed = false;
    std::chrono::steady_clock::time_point deadline;
    std::vector<json> actions{{{"x", 100}, {"y", 80}}, {{"width", 400}, {"height", 300}},
        {{"fullscreen", true}}, {{"fullscreen", false}},
        {{"x", 150}, {"y", 120}, {"width", 420}, {"height", 320}, {"fullscreen", true}},
        {{"fullscreen", false}}};
    void setup() override {
        mcp::setToolLevel(mcp::ToolLevel::Control);
        deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
        auto& window = *internal::openWindows().front();
        const auto& binding = internal::WindowRequestAccess::binding(window);
        if (binding.operations->readClientSize) {
            // Stay in setup: no native tick may refresh drawing dimensions.
            auto resize = queue({{"width", 360}, {"height", 260}});
            int width = 0, height = 0;
            bool observed = false;
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            do {
                observed = binding.operations->readClientSize(binding.handle, binding.user, width, height);
                if (observed && (width != binding.metadata.fb_width || height != binding.metadata.fb_height)) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            } while (std::chrono::steady_clock::now() < until);
            // A WM may delay or clamp the request. Assert the native observation,
            // including the old size if it has not changed by this bounded wait.
            const float scale = binding.metadata.dpi_scale > 0 ? binding.metadata.dpi_scale : 1;
            mcp::internal::drainDeferredResponses(nullptr, false, std::chrono::steady_clock::time_point::max());
            const auto state = content(finish(resize));
            check("native no-frame deadline matches observed client size", observed &&
                state["applied"]["width"] == int(float(width) / scale + 0.5f) &&
                state["applied"]["height"] == int(float(height) / scale + 0.5f));
        }
    }
    void update() override {
        if (std::chrono::steady_clock::now() >= deadline) {
            check("display sequence completed before watchdog", false); exitApp(); return;
        }
        if (pending.valid()) {
            if (pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            const auto result = content(finish(pending));
            const auto state = content(immediate("tc_list_windows", json::object()))["windows"][0];
            bool matches = result.is_object();
            for (const char* field : {"x", "y", "width", "height", "fullscreen"})
                matches &= result.is_object() && result["applied"][field] == state[field];
            check("native response matches actual listed state", matches);
            if (phase == 0) check("native move", state["x"] == 100 && state["y"] == 80);
            if (phase == 1) check("native resize", state["width"] == 400 && state["height"] == 300);
            std::printf("native action %zu: %s\n", phase, result.dump().c_str());
            ++phase;
        }
        if (phase == actions.size()) { completed = true; exitApp(); return; }
        pending = queue(actions[phase]);
    }
    void cleanup() override { check("display actions completed", completed); }
};
#endif
#endif // !__EMSCRIPTEN__
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
#if defined(__EMSCRIPTEN__)
    (void)argc; (void)argv;
    return 0; // HTTP queue fixture is desktop-only.
#else
#if defined(_WIN32)
    _putenv_s("TRUSSC_MCP", "0");
#else
    setenv("TRUSSC_MCP", "0", 1);
#endif
    if (argc > 1 && std::string(argv[1]) == "--display")
        return tcCoreTest::runDisplayTest<DisplayApp>(WindowSettings{}.setSize(640, 480), failures);
    getMainThreadId();
    tc::Window window;
    tcCoreTest::InjectedWindow native(window);
    install(native);
    internal::currentWindowCtx() = &internal::WindowRequestAccess::context(window);
    mcp::setToolLevel(mcp::ToolLevel::Control);
    auto list = content(immediate("tc_list_windows", json::object()))["windows"][0];
    check("list includes position, size and fullscreen", list["x"] == px && list["y"] == py &&
        list["width"] == 640 && list["height"] == 480 && list["fullscreen"] == false);
    const auto ids = json::array({internal::WindowRequestAccess::creationId(window)}).dump();
    for (const char* tool : {"tc_set_window", "tc_mouse_move", "tc_get_node_tree"}) {
        const auto missing = immediate(tool, {{"window", 9}, {"x", 1}, {"y", 2}});
        check("unknown ID names the missing Window and available IDs", missing["result"].value("isError", false) &&
            missing["result"]["content"][0]["text"] == "no Window 9; available IDs: " + ids);
    }
    for (const char* field : {"x", "y", "width", "height"}) {
        for (const json& value : {json(nullptr), json(true), json("1"), json(1.5), json(1.0),
                json::array(), json::object(), json(1e100), json(std::numeric_limits<uint64_t>::max()),
                json(std::numeric_limits<double>::infinity()), json(std::numeric_limits<double>::quiet_NaN())}) {
            const int before = controls;
            const auto reply = immediate("tc_set_window", {{field, value}, {"fullscreen", true}});
            check("invalid numeric input rejected before side effects", controls == before &&
                (reply.contains("error") || reply["result"].value("isError", false)));
        }
    }
    for (const auto& args : {json{{"width", 0}}, json{{"height", -1}}, json{{"fullscreen", 1}},
            json{{"window", 0}}, json{{"window", 123456}}, json{{"window", 1.5}}}) {
        auto result = immediate("tc_set_window", args);
        check("invalid dimensions, bool and target fail", result.contains("error") || result["result"].value("isError", false));
    }
    for (const auto& args : {json{{"x", 100}, {"y", 80}, {"width", 2147483647}, {"height", 300}, {"fullscreen", true}},
            json{{"width", 32768}}, json{{"height", 32768}}, json{{"x", -32769}},
            json{{"x", 32768}}, json{{"y", -32769}}, json{{"y", 32768}}}) {
        const int before = controls;
        const auto beforeState = content(immediate("tc_list_windows", json::object()))["windows"][0];
        const auto reply = immediate("tc_set_window", args);
        check("out-of-range extents reject entire request without mutation", controls == before &&
            (reply.contains("error") || reply["result"].value("isError", false)) &&
            content(immediate("tc_list_windows", json::object()))["windows"][0] == beforeState);
    }
    auto negative = applied(window, {{"x", -1}, {"y", -1}});
    check("negative one is a real position", negative["applied"]["x"] == -1 && negative["applied"]["y"] == -1);
    native.operations.position = nullptr;
    auto unknown = applied(window, {{"width", 640}});
    list = content(immediate("tc_list_windows", json::object()))["windows"][0];
    check("unavailable position is null in applied and list", unknown["applied"]["x"].is_null() &&
        unknown["applied"]["y"].is_null() && list["x"].is_null() && list["y"].is_null());
    install(native);
    check("move reports applied position", applied(window, {{"x", -50}, {"y", 80}})["applied"]["x"] == -50);
    check("partial move preserves other coordinate", applied(window, {{"x", 30}})["applied"]["y"] == 80);
    check("resize reports applied size", applied(window, {{"width", 400}, {"height", 700}})["applied"]["height"] == 700);
    check("partial resize preserves other extent", applied(window, {{"width", 410}})["applied"]["height"] == 700);
    check("fullscreen on", applied(window, {{"fullscreen", true}})["applied"]["fullscreen"] == true);
    auto blocked = applied(window, {{"x", 1}, {"height", 20}, {"fullscreen", false}});
    check("fullscreen geometry gets individual refusal; exit still applies", blocked["unsupported"].contains("x") &&
        blocked["unsupported"].contains("height") && blocked["applied"]["fullscreen"] == false);
    check("fullscreen refusal text has no leading separator", blocked["unsupported"]["x"] ==
        "ignored while fullscreen; call it once isFullscreen() returns false" &&
        blocked["unsupported"]["height"] == blocked["unsupported"]["x"]);
    auto combined = applied(window, {{"x", 100}, {"y", 80}, {"width", 400}, {"height", 700}, {"fullscreen", true}});
    check("combined call applies geometry before entering fullscreen", combined["applied"] ==
        json{{"x", 100}, {"y", 80}, {"width", 400}, {"height", 700}, {"fullscreen", true}});
    applied(window, {{"fullscreen", false}});
    native.operations.setPosition = nullptr;
    auto unsupported = applied(window, {{"x", 10}, {"y", 20}, {"width", 450}});
    check("unsupported fields are reported while supported resize succeeds", unsupported["unsupported"].size() == 2 &&
        unsupported["unsupported"].contains("x") && unsupported["unsupported"].contains("y") &&
        unsupported["applied"]["x"] == 100 && unsupported["applied"]["width"] == 450);
    install(native);
    native.operations.fullscreenPhase = [](const tc::Window&) -> uint32_t { return 1; };
    check("entering fullscreen refusal text", applied(window, {{"width", 300}})["unsupported"]["width"] ==
        "ignored: the window is entering fullscreen");
    native.operations.fullscreenPhase = [](const tc::Window&) -> uint32_t { return 3; };
    check("leaving fullscreen refusal text", applied(window, {{"y", 10}})["unsupported"]["y"] ==
        "ignored: the window is still leaving fullscreen; call it once isFullscreen() returns false");
    install(native);
    // Simulate a WM clamp and delayed native metadata, independent of sleep.
    auto pending = queue({{"width", 500}});
    native.metadata.fb_width = native.metadata.width = 480;
    frame(window); frame(window);
    check("observation waits a few frames", pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready);
    frame(window);
    check("reports WM clamp without error", content(finish(pending))["applied"]["width"] == 480);
    applied(window, {{"width", 450}, {"height", 350}});
    pending = queue({{"x", 123}, {"width", 600}, {"height", 300}});
    // Emulate X11: the draw record stays at 450x350 until a native tick, while
    // the server already has 1200x600 client pixels at the target's 2x DPI.
    native.metadata.fb_width = 900; native.metadata.fb_height = 700;
    native.metadata.width = 450; native.metadata.height = 350;
    native.metadata.dpi_scale = 2;
    native.metadata.occluded = true;
    native.operations.readClientSize = [](sapp_tc_window, void*, int& width, int& height) {
        ++clientSizeQueries;
        width = 1200; height = 600; return true;
    };
    clientSizeQueries = 0;
    check("native resize precedes frame-updated Window size", window.getWidth() == 450 && window.getHeight() == 350);
    mcp::internal::drainDeferredResponses(nullptr, false, std::chrono::steady_clock::time_point::max());
    check("no-frame timeout reports native size at target DPI", content(finish(pending))["applied"] ==
        json{{"x", 123}, {"y", 80}, {"width", 600}, {"height", 300}, {"fullscreen", false}});
    check("one size query per reply", clientSizeQueries == 1);
    check("reply does not publish native size into Window or metadata", window.getWidth() == 450 &&
        window.getHeight() == 350 && native.metadata.fb_width == 900 && native.metadata.fb_height == 700 &&
        internal::WindowRequestAccess::binding(window).metadata.fb_width == 900 &&
        internal::WindowRequestAccess::binding(window).metadata.fb_height == 700);
    native.operations.readClientSize = nullptr;
    native.metadata.dpi_scale = 1;
    native.metadata.fb_width = native.metadata.width = 600;
    native.metadata.fb_height = native.metadata.height = 300;
    pending = queue({{"width", 490}});
    const auto readMetadata = native.operations.readMetadata;
    native.operations.readMetadata = [](sapp_tc_window, void*, sapp_tc_window_metadata&) { return false; };
    for (int i = 0; i < 3; ++i) frame(window);
    check("native disappearance returns error instead of stale state", finish(pending)["result"].value("isError", false));
    native.operations.readMetadata = readMetadata;
    // A normal frame deferral after a control must still finish on one frame.
    mcp::tool("observation_probe", "ordinary frame deferral").bind(std::function<json()>([]() -> json {
        mcp::deferToolResultUntilAfterFrame([]() -> json { return {{"probe", true}}; });
        return nullptr;
    }));
    auto probe = queue(json::object(), "observation_probe");
    frame(window);
    check("ordinary frame deferral keeps its behavior", content(finish(probe))["probe"] == true);
    check("observation state reset after request", !mcp::internal::deferralState().observeWindow);
    {
        tc::Window peer;
        tcCoreTest::InjectedWindow other(peer, 702);
        install(other);
        const auto ambiguous = immediate("tc_set_window", {{"x", 1}});
        check("ambiguous target rejected", ambiguous.contains("error") || ambiguous["result"].value("isError", false));
        const auto bothIds = json::array({internal::WindowRequestAccess::creationId(window),
            internal::WindowRequestAccess::creationId(peer)}).dump();
        check("omitted ambiguous ID keeps its instruction", ambiguous["result"]["content"][0]["text"] ==
            "Specify a Window ID; available IDs: " + bothIds);
        auto named = applied(peer, {{"window", internal::WindowRequestAccess::creationId(peer)}, {"width", 210}});
        check("explicit window targets peer", named["applied"]["width"] == 210 && window.getWidth() == 450);
        pending = queue({{"window", internal::WindowRequestAccess::creationId(peer)}, {"x", 42}});
        mcp::internal::retireDeferredTarget(&internal::WindowRequestAccess::context(peer));
        internal::WindowRequestAccess::unbind(peer);
        auto closed = finish(pending);
        check("window closed mid-call returns error", closed["result"].value("isError", false));
    }
    for (auto level : {mcp::ToolLevel::ReadOnly, mcp::ToolLevel::Public}) {
        mcp::setToolLevel(level);
        const auto denied = immediate("tc_set_window", {{"x", 1}});
        check("control grant required", denied.contains("error") || denied["result"].value("isError", false));
    }
    return failures ? 1 : 0;
#endif
}
