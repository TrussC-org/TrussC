// =============================================================================
// exampleLiveUpdate - Edit a Lua expression while a circle moves using its calculated coordinates.
//
// Type numbers and arithmetic symbols to edit the expression; use uppercase X and Y
// for coordinates and uppercase M for multiplication.
// Press Backspace to delete or R to reset.
// =============================================================================

#include "tcApp.h"

void tcApp::setup() {
    lua.open_libraries(sol::lib::base);

    fbo.allocate(getWidth(), getHeight());

    reset();
}

void tcApp::reset() {
    x = getWidth() / 2;
    y = getHeight() / 2;

    script = "x + 1, y + 1";
    compiledScript.clear();
}

void tcApp::updateFbo() {
    fbo.begin();
    clear(0, 0);
    setColor(colors::green);
    drawBitmapString("x, y = " + script, 0, 0);
    fbo.end();
}

void tcApp::update() {

    updateFbo();

    lua["x"] = x;
    lua["y"] = y;

    // Rebuild `step` when the typed expression changes. While typing, the
    // expression is often incomplete; script_pass_on_error returns that syntax
    // error instead of throwing, and `step` is cleared so nothing runs until
    // the expression is valid again.
    if (script != compiledScript) {
        compiledScript = script;
        stepErrorLogged.emplace();
        auto result = lua.safe_script("function step() x, y = " + script + " end", sol::script_pass_on_error, "live-update", sol::load_mode::text);
        if (!result.valid()) {
            sol::error err = result;
            logError("tcxLua") << err.what();
            lua["step"] = sol::lua_nil;
        }
    }

    // Keep trying each frame, but log only once for this compiled expression.
    // The shared call helper logs every failure, so gate the example's own
    // protected call here instead.
    sol::object target = lua["step"];
    if (target.get_type() == sol::type::function) {
        sol::protected_function step = target;
        auto result = step();
        if (!result.valid() && stepErrorLogged->isFirstTime()) {
            sol::error err = result;
            logError("tcxLua") << err.what();
        }
    } else if (target.get_type() != sol::type::lua_nil && target.get_type() != sol::type::none
               && stepErrorLogged->isFirstTime()) {
        logError("tcxLua") << "step: expected a Lua function";
    }

    auto&& _x = lua["x"];
    auto&& _y = lua["y"];

    if(_x.get_type() == sol::type::number){
        x = _x.get<float>();
    }

    if(_y.get_type() == sol::type::number){
        y = _y.get<float>();
    }

    if(x > getWidth()){
        x = fmodf(x, getWidth());
    }
    if(y > getHeight()){
        y = fmodf(y, getHeight());
    }
    if(x < 0){
        x = getWidth() - fmodf(fabsf(x), getWidth());
    }
    if(y < 0){
        y = getHeight() - fmodf(fabs(y), getHeight());
    }
}

void tcApp::draw() {
    clear(0.0f);

    setColor(colors::white);
    drawCircle(x, y, 20);

    pushMatrix();
    translate(20, 20);
    scale(3);
    setColor(colors::white);
    fbo.draw(0, 0);
    popMatrix();

    setColor(colors::white);
    drawBitmapString("Type anykey! ( Type [R] to reset )", 20, getHeight() - 50);
    drawBitmapString("[M] = insert multiply", 20, getHeight() - 30);
}

void tcApp::keyPressed(int key) {
    if(key == KEY_BACKSPACE){
        if(script.size() > 0){
            script.pop_back();
        }
    }else if(key == 'r' || key == 'R'){
        reset();
    }else if('a' <= key && key <= 'z'){
        
    }else if('A' <= key && key <= 'A'){

    }else if(
        ('0' <= key && key <= '9')
        || key == '.' || key == ',' || key == ' ' || key == '='
        || key == ';' || key == ':'
        || key == '/' || key == '*'
        || key == '-' || key == '+'
        || key == 'x' || key == 'y'
        || key == 'X' || key == 'Y'
        || key == 'm' || key == 'M'){

        if(key == '='){
            key = '+';
        }else if(key == ';'){
            key = '+';
        }else if(key == ':'){
            key = '+';
        }else if(key == 'X'){
            key = 'x';
        }else if(key == 'Y'){
            key = 'y';
        }else if(key == 'm' || key == 'M'){
            key = '*';
        }

        char s[2] = {static_cast<char>(key), '\0'};
        script = script + std::string(s);
    }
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
