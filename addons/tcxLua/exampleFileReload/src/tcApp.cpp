// =============================================================================
// exampleFileReload - Load a Lua script from disk to draw a circle that follows the mouse.
//
// Edit bin/data/sketch.lua and press R to reload it.
// Move the mouse to position the circle; press W, Y, or B for white, yellow, or blue.
// Press L or S for a large or small circle; use [ and ] to decrease or increase its radius.
// =============================================================================

#include "tcApp.h"

#if defined(TARGET_OS_IPHONE) && TARGET_OS_IPHONE == 1
#define FILE_RELOAD_UNSUPPORTED
#elif defined(__ANDROID__)
#define FILE_RELOAD_UNSUPPORTED
#elif defined(__EMSCRIPTEN__)
#define FILE_RELOAD_UNSUPPORTED
#elif defined(_WIN32)
#define FILE_RELOAD_SUPPORTED
#elif defined(TARGET_OS_MAC) && TARGET_OS_MAC == 1
#define FILE_RELOAD_SUPPORTED
#elif defined(__linux__)
#define FILE_RELOAD_SUPPORTED
#else
#define FILE_RELOAD_UNSUPPORTED
#endif

#ifdef _WIN32
std::string sep = "\\";
#else
std::string sep = "/";
#endif // _WIN32

void tcApp::reloadLuaFile(){
#ifdef FILE_RELOAD_SUPPORTED
    std::string luaScriptBaseName = "sketch.lua";
    fs::path luaScriptPath = getDataPath(luaScriptBaseName);

    if(fileExists(luaScriptPath)){
        // runFile logs a syntax or runtime error and returns false; the app keeps
        // running, so fixing the script and pressing R recovers.
        tcx::lua::Bindings::runFile(*lua, luaScriptPath);
    }else{
        logError("tcApp") << "Lua file not found at: " << luaScriptPath;
    }
#else
    logWarning("tcApp") << "[file reload] sorry, this platform currently not supported";
#endif // FILE_RELOAD_SUPPORTED
}

void tcApp::setup() {
    lua = tcx_lua.createState();

    reloadLuaFile();

#ifdef FILE_RELOAD_SUPPORTED
    tcx::lua::Bindings::call(*lua, "setup");
#endif // FILE_RELOAD_SUPPORTED
}

void tcApp::update() {
#ifdef FILE_RELOAD_SUPPORTED
    tcx::lua::Bindings::call(*lua, "update");
#endif // FILE_RELOAD_SUPPORTED
}

void tcApp::draw() {
    pushStyle();

#ifdef FILE_RELOAD_SUPPORTED
    tcx::lua::Bindings::call(*lua, "draw");
#endif // FILE_RELOAD_SUPPORTED

    popStyle();

#ifdef FILE_RELOAD_SUPPORTED
    setColor(1.0f);
    drawBitmapString("key [R] to reload lua file", 20, getHeight() - 50);
#else
    setColor(1.0f, 1.0f, 0.0f);
    drawBitmapString("[Error] file reload: sorry, this platform currently not supported", 20, 20);
#endif // FILE_RELOAD_SUPPORTED
}

void tcApp::keyPressed(int key) {
#ifdef FILE_RELOAD_SUPPORTED
    tcx::lua::Bindings::call(*lua, "keyPressed", key);

    if(key == 'r' || key == 'R'){
        reloadLuaFile();
        tcx::lua::Bindings::call(*lua, "setup");
    }
#endif // FILE_RELOAD_SUPPORTED
}

void tcApp::keyReleased(int key) {}

void tcApp::mousePressed(const MouseEventArgs& e) {}
void tcApp::mouseReleased(const MouseEventArgs& e) {}
void tcApp::mouseMoved(const MouseMoveEventArgs& e) {}
void tcApp::mouseDragged(const MouseDragEventArgs& e) {}
void tcApp::mouseScrolled(const ScrollEventArgs& e) {}

void tcApp::windowResized(int width, int height) {}
void tcApp::filesDropped(const vector<fs::path>& files) {}
void tcApp::exit() {}
