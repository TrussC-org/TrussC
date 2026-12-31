// =============================================================================
// exampleMath - Use TrussC math functions in Lua to animate a rotating wireframe box.
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
    lua = tcx_lua.createState();

    std::string setupLuaSource = R"LUA(
        print("sin(1) = " .. sin(1))
        print("cos(1) = " .. cos(1))
        print("tan(1) = " .. tan(1))
        print("abs(-1) = " .. abs(-1))
        print("floor(1.5) = " .. floor(1.5))
        print("random() = " .. random())
        print("random() = " .. random())
        print("randomInt(1, 10) = " .. randomInt(1, 10))
        print("randomInt(1, 10) = " .. randomInt(1, 10))
        print("deg2rad(180) = " .. deg2rad(180))
    )LUA";

    sol::optional<sol::error> result = lua->safe_script(setupLuaSource);
	if (result.has_value()) {
		std::cerr << "Lua execution failed: "
		          << result.value().what() << std::endl;
	}
}

void tcApp::update() {

}

void tcApp::draw() {
    if(isFirstDraw){
        std::string drawLuaSource = R"LUA(
            function draw()
                clear(0.12, 1.0)

                -- Rotating box
                noFill()
                p = Vec3.new(getWindowWidth() / 2, getWindowHeight() / 2 + 30.0 * sin(getElapsedTimef()), 0)
                translate(p)
                rotate(getElapsedTimef() * 0.1, getElapsedTimef() * 0.15, 0);
                drawBox(200.0)
            end
        )LUA";

        lua->script(drawLuaSource);

        isFirstDraw = false;
    }

    // lua->script("draw()");
    ((*lua)["draw"])();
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
