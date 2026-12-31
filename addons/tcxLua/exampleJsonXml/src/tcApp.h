#pragma once

#include <TrussC.h>
#include <tcxLua.h>
using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void update() override;
    void draw() override;

    void keyPressed(int key) override;
    void keyReleased(int key) override;

    void mousePressed(const MouseEventArgs& e) override;
    void mouseReleased(const MouseEventArgs& e) override;
    void mouseMoved(const MouseMoveEventArgs& e) override;
    void mouseDragged(const MouseDragEventArgs& e) override;
    void mouseScrolled(const ScrollEventArgs& e) override;

    void windowResized(int width, int height) override;
    void filesDropped(const vector<fs::path>& files) override;
    void exit() override;

    void testJson();
    void testXml();
    void addMessage(const std::string& msg);

    tcx::lua::Bindings tcx_lua;
    std::shared_ptr<sol::state> lua;

    bool isFirstDraw = true;
    bool isFirstKey = true;
};
