#pragma once

// Browsers cannot accept connections, so Server exists on native only. A web
// build uses tcx::websocket::Client.
#ifndef __EMSCRIPTEN__

#include "tcWebSocketClient.h"
#include "tc/network/tcTcpServer.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tcx::websocket {

// A client finished the opening handshake.
struct ServerOpenEventArgs {
    int clientId = -1;
    std::string host;    // client IP address (the proxy's, behind a reverse proxy)
    int port = 0;
    std::string path;    // request target, e.g. "/room/1?name=foo"
    std::string origin;  // page origin sent by a browser; empty from native clients
};

struct ServerMessageEventArgs : EventArgs {
    int clientId = -1;
};

struct ServerCloseEventArgs {
    int clientId = -1;
    // RFC 6455 close code. 1005: the client gave none. 1006: the connection
    // was lost without a Close.
    uint16_t code = 1006;
    std::string reason;
    bool wasClean = false;  // both sides exchanged a Close
};

// =============================================================================
// Server - accepts WebSocket connections (ws://) from browsers and native apps.
//
//   Server server;
//   EventListener onMessage = server.onMessage.listen(
//       [&](ServerMessageEventArgs& e) { server.sendAsync(e.clientId, e.message); },
//       Deliver::Main);
//   server.start(9000);
//
// For wss://, put a TLS reverse proxy (Caddy, nginx) in front. A page served
// over https:// can only connect to wss://, localhost excepted.
//
// Requires the app's main loop (windowed or runHeadlessApp()): the handshake
// and close deadlines and the keepalive Pings run on the update event.
// =============================================================================
class Server {
public:
    // -------------------------------------------------------------------------
    // Events
    //
    // THREADING: like TcpServer, these fire on internal threads, one receive
    // thread per client. A listener that touches the Node tree, GPU resources
    // or unguarded app state must opt into main-thread delivery:
    //
    //   listener = server.onMessage.listen(fn, Deliver::Main);
    //
    // For one client the order is always onOpen, onMessage..., onClose, never
    // overlapping. onClose fires exactly once for every onOpen, also after
    // disconnectClient() and stop(). When it is called for while a listener for
    // that client is still running on another thread, or from that listener
    // itself, it fires as soon as the listener returns. A connection that never
    // finishes the handshake fires neither.
    //
    // A listener must not throw. Deliver::Main queues events until the next
    // update, without a limit unless the event has a setMainThreadDeliveryLimit().
    // -------------------------------------------------------------------------
    Event<ServerOpenEventArgs> onOpen;
    Event<ServerMessageEventArgs> onMessage;
    Event<ServerCloseEventArgs> onClose;
    // clientId is -1 for the server itself (e.g. the port is in use).
    Event<TcpServerErrorEventArgs> onError;

    Server();
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    // -------------------------------------------------------------------------
    // Management
    // -------------------------------------------------------------------------
    // See TcpServer::setBindAddress(): "127.0.0.1" accepts only this machine,
    // which is what a server behind a reverse proxy on the same host wants.
    void setBindAddress(const std::string& address);
    // Port 0 lets the OS pick; read it with getPort(). maxClients also counts
    // connections still in the handshake. Returns false if already running.
    bool start(int port, int maxClients = 64);
    // Sends Close 1001 to every client, waits briefly for it to go out, then
    // disconnects them.
    void stop();
    bool isRunning() const;
    int getPort() const;

    // Clients that finished the handshake.
    std::vector<int> getClientIds() const;
    int getClientCount() const;

    // Starts the closing handshake and returns at once. The connection ends
    // when the client answers, or after 5 seconds. Use 1000 or an application
    // code (3000-4999); `reason` holds at most 123 bytes of UTF-8.
    void disconnectClient(int clientId, uint16_t code = 1000, const std::string& reason = "");

    // -------------------------------------------------------------------------
    // Send
    //
    // Messages are queued and written by another thread, so one slow client
    // stalls neither the caller nor the others. A falsy result means nothing
    // was queued. A string goes out as text (it must be UTF-8, or browsers
    // close the connection), a vector as binary.
    // -------------------------------------------------------------------------
    SendResult sendAsync(int clientId, const std::string& message);
    SendResult sendAsync(int clientId, const std::vector<char>& data);
    // Every client. Returns how many accepted it.
    int broadcastAsync(const std::string& message);
    int broadcastAsync(const std::vector<char>& data);
    // Bytes queued for this client and not yet written. A growing number means
    // the client cannot keep up; skip updates that a later one will replace.
    size_t getSendAsyncPendingBytes(int clientId) const;
    // Per-client high-water mark, 16 MiB by default (see TcpServer).
    void setSendAsyncBufferSize(size_t bytes);

    // -------------------------------------------------------------------------
    // Settings
    // -------------------------------------------------------------------------
    // TCP_NODELAY, on by default: WebSocket messages are usually small and
    // latency-sensitive. See TcpServer::setNoDelay().
    void setNoDelay(bool noDelay);
    // Browsers let any web page open a WebSocket to any server. When this list
    // is not empty, only pages from these origins ("https://example.com") may
    // connect. Clients that send no origin (native apps) are always accepted,
    // so this is not authentication.
    void setAllowedOrigins(const std::vector<std::string>& origins);
    // Largest message a client may send, 1 MiB by default. Applies to
    // connections made after the call. Zero is refused.
    bool setMaxMessageSize(size_t bytes);
    // Time for a new connection to finish the handshake, 10 s by default.
    // 0 waits forever.
    void setHandshakeTimeout(float seconds);
    // Ping a client this often, 30 s by default, 0 never. Keeps proxies from
    // closing idle connections, and drops a client (code 1006) when nothing at
    // all arrived from it for two intervals.
    void setPingInterval(float seconds);

private:
    struct State;
    std::shared_ptr<State> state_;
};

} // namespace tcx::websocket

#endif // __EMSCRIPTEN__
