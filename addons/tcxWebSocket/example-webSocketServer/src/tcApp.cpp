// =============================================================================
// example-webSocketServer - Share pointers between this window and browser pages through a WebSocket server.
// =============================================================================
//
// Run the app, then open bin/data/client.html in one or more browsers on this
// machine. Every pointer shows up everywhere.
//
// Messages are JSON text:
//   page -> server   {"x": 0.5, "y": 0.5}                      0-1 in the window
//   server -> page   {"id": 1, "x": .., "y": .., "hue": ..}    a pointer moved
//                    {"id": 1, "left": true}                   a page closed
// =============================================================================

#include "tcApp.h"

namespace {
constexpr int kOwnId = 0;  // this window's own pointer; client ids start at 1
float hueOf(int id) { return fmod(id * 0.381966f, 1.0f); }
}

void tcApp::setup() {
    players[kOwnId] = {Vec2(0.5f, 0.5f), Color::fromHSB(hueOf(kOwnId), 0.7f, 1.0f)};

#ifdef __EMSCRIPTEN__
    status = "A browser cannot accept connections. Run this example natively.";
#else
    // The server's events fire on its own threads. Deliver::Main moves them to
    // the main thread, so `players` needs no lock.
    openListener = server.onOpen.listen([this](tcx::websocket::ServerOpenEventArgs& e) {
        logNotice() << "Client " << e.clientId << " joined from " << e.host;
        players[e.clientId] = {Vec2(0.5f, 0.5f), Color::fromHSB(hueOf(e.clientId), 0.7f, 1.0f)};
        // Tell everyone about the new one, and the new one about everyone
        for (auto& [id, player] : players) share(id, player);
    }, Deliver::Main);

    messageListener = server.onMessage.listen([this](tcx::websocket::ServerMessageEventArgs& e) {
        // Whatever a client sends can be wrong: check it before using it
        Json msg = Json::parse(e.message, nullptr, false);
        if (!msg.is_object() || !msg.contains("x") || !msg.contains("y") ||
            !msg["x"].is_number() || !msg["y"].is_number()) return;
        auto it = players.find(e.clientId);
        if (it == players.end()) return;
        it->second.pos = Vec2(clamp(msg["x"].get<float>(), 0.0f, 1.0f), clamp(msg["y"].get<float>(), 0.0f, 1.0f));
        share(e.clientId, it->second);
    }, Deliver::Main);

    closeListener = server.onClose.listen([this](tcx::websocket::ServerCloseEventArgs& e) {
        logNotice() << "Client " << e.clientId << " left (" << e.code << ")";
        players.erase(e.clientId);
        server.broadcastAsync(Json{{"id", e.clientId}, {"left", true}}.dump());
    }, Deliver::Main);

    errorListener = server.onError.listen([this](TcpServerErrorEventArgs& e) {
        logError() << e.message;
    }, Deliver::Main);

    // Only this machine. Remove this line to accept the whole network, and
    // consider setAllowedOrigins() then.
    server.setBindAddress("127.0.0.1");
    status = server.start(kPort) ? "ws://127.0.0.1:" + to_string(kPort) + " - open bin/data/client.html in a browser"
                                 : "Could not open port " + to_string(kPort);
#endif
}

void tcApp::share(int id, const Player& player) {
#ifndef __EMSCRIPTEN__
    server.broadcastAsync(Json{{"id", id}, {"x", player.pos.x}, {"y", player.pos.y}, {"hue", hueOf(id)}}.dump());
#endif
}

void tcApp::mouseMoved(Vec2 pos) {
    auto& own = players[kOwnId];
    own.pos = Vec2(pos.x / getWindowWidth(), pos.y / getWindowHeight());
    share(kOwnId, own);
}

void tcApp::draw() {
    clear(0.1f);

    for (auto& [id, player] : players) {
        const Vec2 p(player.pos.x * getWindowWidth(), player.pos.y * getWindowHeight());
        setColor(player.color);
        drawCircle(p, 12);
        drawBitmapString(id == kOwnId ? "this window" : "client " + to_string(id), p.x + 18, p.y + 5);
    }

    setColor(1.0f);
    drawBitmapString(status, 20, 30);
    drawBitmapString("Browsers connected: " + to_string(players.size() - 1), 20, 50);
}
