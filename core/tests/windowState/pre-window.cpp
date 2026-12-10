#include <TrussC.h>
#include <cstdio>
#include <cstdlib>

extern "C" unsigned prewindowNativeQueries();

using namespace trussc;
namespace {
int failures = 0, checks = 0, constructors = 0;
void check(const char* phase, const char* name, bool ok) {
    ++checks;
    if (!ok) { ++failures; std::printf("pre-window: FAIL: %s: %s\n", phase, name); }
}
struct Snapshot {
    float dpi = getDpiScale();
    int width = getFramebufferWidth(), height = getFramebufferHeight();
};
// Exercise the first host-state access before main(), as a static Font can do.
const Snapshot initial;
void unavailableGetters(const char* phase) {
    check(phase, "no implicit Window", internal::resolveWindow() == nullptr);
    check(phase, "unavailable DPI", getDpiScale() == 0);
    check(phase, "unavailable framebuffer", getFramebufferWidth() == 0 && getFramebufferHeight() == 0);
    check(phase, "unavailable window size", getWindowSize() == Vec2(0, 0) && getAspectRatio() == 0);
    check(phase, "fallback capture extent", internal::captureWindowSize(internal::currentWindowContext()) == std::pair<size_t, size_t>(0, 0));
}
void getters(const char* phase, float dpi, int width, int height) {
    check(phase, "capture window size", internal::captureWindowSize(internal::currentWindowContext()) == std::pair<size_t, size_t>(width, height));
    check(phase, "DPI", getDpiScale() == dpi);
    check(phase, "framebuffer width", getFramebufferWidth() == width);
    check(phase, "framebuffer height", getFramebufferHeight() == height);
    for (bool pixels : {false, true}) {
        internal::pixelPerfectMode() = pixels;
        const float scale = pixels ? 1.f : dpi;
        const int w = int(width / scale), h = int(height / scale);
        check(phase, "window width", getWindowWidth() == w);
        check(phase, "window height", getWindowHeight() == h);
        check(phase, "window size", getWindowSize() == Vec2(w, h));
        check(phase, "aspect ratio", getAspectRatio() == float(width) / height);
        auto& target = internal::currentTarget();
        const bool savedFbo = target.isFbo;
        const int savedWidth = target.width, savedHeight = target.height;
        for (bool fbo : {false, true}) {
            target.isFbo = fbo; target.width = 1001; target.height = 667;
            const float drawingScale = fbo ? 1.f : scale;
            check(phase, "drawing width", getViewportWidth() == int(1001 / drawingScale));
            check(phase, "drawing height", getViewportHeight() == int(667 / drawingScale));
            check(phase, "drawing size", getViewportSize() == Vec2(int(1001 / drawingScale), int(667 / drawingScale)));
            check(phase, "target pixel scale", internal::targetPixelScale() == drawingScale);
            check(phase, "fractional target logical size", internal::targetLogicalSize() == Vec2(1001 / drawingScale, 667 / drawingScale));
        }
        target.isFbo = savedFbo; target.width = savedWidth; target.height = savedHeight;
        check(phase, "pixel to logical size", internal::framebufferToLogical(width, getDpiScale()) == int(width / dpi));
        check(phase, "App size scale", internal::appSizeDpi(getDpiScale()) == scale);
        check(phase, "pointer pixel to logical scale", internal::appPointerScale(getDpiScale()) == 1.f / scale);
    }
}
// Change native values before each reader, so another getter cannot refresh its
// cache on its behalf. Exercise drawing targets and both coordinate modes too.
void changingGetters(const char* phase) {
    struct Reader { const char* name; bool (*read)(float, int, int); };
    const Reader readers[] = {
        {"DPI independently", [](float d,int,int) { return getDpiScale()==d; }},
        {"framebuffer width independently", [](float,int w,int) { return getFramebufferWidth()==w; }},
        {"framebuffer height independently", [](float,int,int h) { return getFramebufferHeight()==h; }},
        {"capture independently", [](float,int w,int h) { return internal::captureWindowSize(internal::currentWindowContext())==std::pair<size_t,size_t>(w,h); }},
        {"window width independently", [](float d,int w,int) { return getWindowWidth()==int(w/(internal::pixelPerfectMode()?1.f:d)); }},
        {"window height independently", [](float d,int,int h) { return getWindowHeight()==int(h/(internal::pixelPerfectMode()?1.f:d)); }},
        {"window size independently", [](float d,int w,int h) { float s=internal::pixelPerfectMode()?1.f:d; return getWindowSize()==Vec2(int(w/s),int(h/s)); }},
        {"aspect independently", [](float,int w,int h) { return getAspectRatio()==float(w)/h; }},
        {"drawing width independently", [](float d,int,int) { float s=internal::currentTarget().isFbo||internal::pixelPerfectMode()?1.f:d; return getViewportWidth()==int(1001/s); }},
        {"drawing height independently", [](float d,int,int) { float s=internal::currentTarget().isFbo||internal::pixelPerfectMode()?1.f:d; return getViewportHeight()==int(667/s); }},
        {"drawing size independently", [](float d,int,int) { float s=internal::currentTarget().isFbo||internal::pixelPerfectMode()?1.f:d; return getViewportSize()==Vec2(int(1001/s),int(667/s)); }},
        {"target scale independently", [](float d,int,int) { return internal::targetPixelScale()==(internal::currentTarget().isFbo||internal::pixelPerfectMode()?1.f:d); }},
        {"target extent independently", [](float d,int,int) { float s=internal::currentTarget().isFbo||internal::pixelPerfectMode()?1.f:d; return internal::targetLogicalSize()==Vec2(1001/s,667/s); }},
        {"conversion independently", [](float d,int w,int) { return internal::framebufferToLogical(w,getDpiScale())==int(w/d); }},
        {"App scale independently", [](float d,int,int) { return internal::appSizeDpi(getDpiScale())==(internal::pixelPerfectMode()?1.f:d); }},
        {"pointer scale independently", [](float d,int,int) { return internal::appPointerScale(getDpiScale())==(internal::pixelPerfectMode()?1.f:1.f/d); }},
    };
    const std::string savedDpi=std::getenv("TC_PREWINDOW_NATIVE_DPI");
    const std::string savedWidth=std::getenv("TC_PREWINDOW_NATIVE_WIDTH");
    const std::string savedHeight=std::getenv("TC_PREWINDOW_NATIVE_HEIGHT");
    auto& target=internal::currentTarget();
    const bool savedFbo=target.isFbo, savedPixels=internal::pixelPerfectMode();
    const int savedTargetWidth=target.width, savedTargetHeight=target.height;
    int index=0;
    for (bool pixels : {false,true}) for (bool fbo : {false,true}) {
        internal::pixelPerfectMode()=pixels;
        target.isFbo=fbo; target.width=1001; target.height=667;
        for (auto reader : readers) {
            const float dpi=(index%2)?1.5f:2.f;
            const int width=1501+index*2, height=901+index*2;
            setenv("TC_PREWINDOW_NATIVE_DPI", (index%2)?"1.5":"2", 1);
            setenv("TC_PREWINDOW_NATIVE_WIDTH", std::to_string(width).c_str(), 1);
            setenv("TC_PREWINDOW_NATIVE_HEIGHT", std::to_string(height).c_str(), 1);
            check(phase, reader.name, reader.read(dpi,width,height));
            ++index;
        }
    }
    target.isFbo=savedFbo; target.width=savedTargetWidth; target.height=savedTargetHeight;
    internal::pixelPerfectMode()=savedPixels;
    setenv("TC_PREWINDOW_NATIVE_DPI", savedDpi.c_str(), 1);
    setenv("TC_PREWINDOW_NATIVE_WIDTH", savedWidth.c_str(), 1);
    setenv("TC_PREWINDOW_NATIVE_HEIGHT", savedHeight.c_str(), 1);
}
struct ConstructorApp : App {
    ConstructorApp() {
        ++constructors;
        getters("App constructor sees selected metadata", 3, 1801, 1001);
    }
};
struct HeadlessApp : App {
    HeadlessApp() {
        check("headless", "explicit non-window context", internal::currentWindowContext().hostWindow == nullptr);
        // Establish an earlier observation within this same headless run.
        (void)getDpiScale();
        setenv("TC_PREWINDOW_NATIVE_DPI", "1.25", 1);
        setenv("TC_PREWINDOW_NATIVE_WIDTH", "1701", 1);
        setenv("TC_PREWINDOW_NATIVE_HEIGHT", "951", 1);
        getters("headless constructor after native change", sapp_dpi_scale(), sapp_width(), sapp_height());
        changingGetters("headless constructor live readers");
    }
    void setup() override {
        setenv("TC_PREWINDOW_NATIVE_DPI", "2.5", 1);
        setenv("TC_PREWINDOW_NATIVE_WIDTH", "2701", 1);
        setenv("TC_PREWINDOW_NATIVE_HEIGHT", "1551", 1);
        getters("headless setup after another native change", sapp_dpi_scale(), sapp_width(), sapp_height());
        changingGetters("headless setup live readers");
        exitApp();
    }
};
}
int main() {
    getMainThreadId();
    setLogLevel(LogLevel::Silent); // Expected unavailable-window queries below.
    check("static", "DPI", initial.dpi == 0);
    check("static", "width", initial.width == 0);
    check("static", "height", initial.height == 0);
    unavailableGetters("prelaunch");
    auto main = std::make_shared<Window>();
    check("prelaunch", "unbound", !main->isOpen());
    check("prelaunch", "closed Window width", main->getWidth() == 0);
    check("prelaunch", "closed Window height", main->getHeight() == 0);
    check("prelaunch", "closed Window visibility", !main->isOccluded());
    // Native changes cannot turn the non-window fallback into a live Window.
    setenv("TC_PREWINDOW_NATIVE_DPI", "1.5", 1);
    setenv("TC_PREWINDOW_NATIVE_WIDTH", "1501", 1);
    setenv("TC_PREWINDOW_NATIVE_HEIGHT", "901", 1);
    unavailableGetters("prelaunch after native changes");
    auto secondary = std::make_shared<Window>();
    check("secondary", "unbound defaults", trussc::internal::WindowRequestAccess::context(*secondary).dpiScale == 1 && trussc::internal::WindowRequestAccess::context(*secondary).fbWidth == 0 && trussc::internal::WindowRequestAccess::context(*secondary).fbHeight == 0);
    WindowSettings settings;
    const sapp_desc descriptor = buildAppDescriptor<ConstructorApp>(settings);
    check("descriptor", "App factory is deferred until bootstrap", constructors == 0 && descriptor.init_userdata_cb != nullptr);
    auto* prepared = static_cast<Window*>(descriptor.user_data);
    check("descriptor", "unbound", prepared && !prepared->isOpen());
    unavailableGetters("descriptor leaves fallback intact");
    // Each launch prepares a fresh closed receiver, without native read-through.
    setenv("TC_PREWINDOW_NATIVE_DPI", "2", 1);
    setenv("TC_PREWINDOW_NATIVE_WIDTH", "2561", 1);
    setenv("TC_PREWINDOW_NATIVE_HEIGHT", "1441", 1);
    auto launch = internal::prepareLaunchWindow(settings);
    check("second launch", "fresh closed receiver", launch.get() != prepared && !launch->isOpen());
    unavailableGetters("second launch leaves fallback intact");
    // Once bound, metadata remains authoritative despite different native values.
    sapp_tc_window_metadata metadata{};
    metadata.fb_width = 1801; metadata.fb_height = 1001; metadata.dpi_scale = 3;
    internal::publishWindowMetadata(*main, metadata);
    internal::WindowRequestAccess::bindForTests(*main, 1000);
    internal::currentWindowCtx() = &internal::WindowRequestAccess::context(*main);
    { auto app = internal::makeConstructedAppAt<ConstructorApp>(internal::currentWindowCtx()); }
    const unsigned boundQueries = prewindowNativeQueries();
    getters("main metadata", 3, 1801, 1001);
    check("main metadata", "bound readers make no native dimension queries", prewindowNativeQueries() == boundQueries);
    check("main metadata", "Window logical width", main->getWidth() == int(1801 / 3.f));
    check("main metadata", "Window logical height", main->getHeight() == int(1001 / 3.f));
    metadata.fb_width = 701; metadata.fb_height = 501; metadata.dpi_scale = 1.25f;
    internal::publishWindowMetadata(*secondary, metadata);
    internal::WindowRequestAccess::unbind(*main);
    internal::WindowRequestAccess::bindForTests(*secondary, 1001);
    internal::currentWindowCtx() = &trussc::internal::WindowRequestAccess::context(*secondary);
    getters("secondary metadata", 1.25f, 701, 501);
    internal::WindowRequestAccess::unbind(*secondary);
    internal::WindowRequestAccess::bindForTests(*main, 1000);
    internal::currentWindowCtx() = &internal::WindowRequestAccess::context(*main);
    getters("main isolated", 3, 1801, 1001);
    // A new Runtime run cannot start while launch windows are retained.
    // Closed handles retain their own metadata across subsequent headless runs.
    internal::WindowRequestAccess::unbind(*main);
    internal::shutdownRuntime();
    runHeadlessApp<HeadlessApp>();
    check("headless", "restores caller context", internal::currentWindowCtx() == &internal::WindowRequestAccess::context(*main));
    check("headless", "leaves closed receiver metadata intact", internal::windowDimensions(internal::WindowRequestAccess::context(*main)).fbWidth == 1801);
    // Headless reads through for its whole run without binding a native Window.
    setenv("TC_PREWINDOW_NATIVE_DPI", "1.5", 1);
    runHeadlessApp<HeadlessApp>();
    internal::WindowRequestAccess::unbind(*main);
    check("closed receiver", "retains cached metadata", internal::windowDimensions(internal::WindowRequestAccess::context(*main)).fbWidth == 1801);
    check("closed receiver", "closed Window dimensions", main->getWidth() == 0 && main->getHeight() == 0);
    internal::currentWindowCtx() = nullptr;
    unavailableGetters("fallback remains isolated");
    std::printf("pre-window: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
