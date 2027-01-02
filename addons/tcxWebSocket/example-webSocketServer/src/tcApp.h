#pragma once

#include <TrussC.h>
#include <tcxWebSocket.h>

using namespace std;
using namespace tc;

class tcApp : public App {
public:
    void setup() override;
    void draw() override;
    void mouseMoved(Vec2 pos) override;

private:
    struct Player {
        Vec2 pos;
        Color color;
    };

    static constexpr int kPort = 9003;

    // Declared before the server, so that they outlive it
    map<int, Player> players;
    string status;

#ifndef __EMSCRIPTEN__
    tcx::websocket::Server server;
    EventListener openListener, messageListener, closeListener, errorListener;
#endif

    void share(int id, const Player& player);
};
