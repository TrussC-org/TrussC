// =============================================================================
// exampleSimple - Run a Lua greeting with sol2 and draw a rotating wireframe box in C++.
// =============================================================================

#include "tcApp.h"

#include "sol/sol.hpp"

void tcApp::setup() {
    sol::state lua;

    // lua.open_libraries(sol::lib::base, sol::lib::jit);
    lua.open_libraries(sol::lib::base);

    sol::optional<sol::error> result = lua.safe_script("print(\"Hello from Lua!\")");
	if (result.has_value()) {
		std::cerr << "Lua execution failed: "
		          << result.value().what() << std::endl;
	}
}

void tcApp::update() {

}

void tcApp::draw() {
    clear(0.12f);

    // Rotating box
    noFill();
    translate(getWindowWidth() / 2, getWindowHeight() / 2);
    rotate(getElapsedTimef() *0.1f, getElapsedTimef() *0.15f, 0);
    drawBox(200.0f);
}

void tcApp::keyPressed(int key) {}
void tcApp::keyReleased(int key) {}

void tcApp::mousePressed(const MouseEventArgs& e) {}
void tcApp::mouseReleased(const MouseEventArgs& e) {}
void tcApp::mouseMoved(const MouseMoveEventArgs& e) {}
void tcApp::mouseDragged(const MouseDragEventArgs& e) {}
void tcApp::mouseScrolled(const ScrollEventArgs& e) {}

void tcApp::windowResized(int width, int height) {}
void tcApp::filesDropped(const vector<fs::path>& files) {}
void tcApp::exit() {}
