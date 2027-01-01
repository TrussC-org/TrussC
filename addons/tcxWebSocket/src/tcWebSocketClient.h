#pragma once

#include "tc/network/tcTcpClient.h"
#ifndef __EMSCRIPTEN__
#include "tcTlsClient.h"
#endif
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <chrono>

#ifdef __EMSCRIPTEN__
#include <emscripten/websocket.h>
#endif

using namespace std;
using namespace trussc;

namespace tcx::websocket {

// =============================================================================
// WebSocket Event Args
// =============================================================================
struct EventArgs {
    std::string message;
    std::vector<char> data;
    bool isBinary = false;
};

namespace detail {
struct WebSocketIngressTest;
// Fills args from a message as Emscripten's WebSocket API reports it. For a
// text message, Emscripten writes the UTF-8 string NUL-terminated and counts
// the terminator in numBytes; it is dropped here so the web build delivers
// the same message and data as native ("hello" -> 5 bytes). Binary messages
// are copied as they are.
inline void fillMessageArgs(EventArgs& args, const unsigned char* data,
                            size_t numBytes, bool isText) {
    args.isBinary = !isText;
    args.data.clear();
    args.message.clear();
    if (numBytes == 0 || data == nullptr) return;
    if (isText && data[numBytes - 1] == 0) --numBytes;
    args.data.assign(data, data + numBytes);
    if (isText) args.message.assign(reinterpret_cast<const char*>(data), numBytes);
}
}  // namespace detail

// =============================================================================
// Client
// Messages default to 64 MiB; native upgrade headers default to 64 KiB.
// The browser assembles messages itself; Web only bounds delivery into WASM.
// =============================================================================
class Client {
public:
    enum class State {
        Disconnected,
        Connecting,
        Open,
        Closing
    };

    // -------------------------------------------------------------------------
    // Events
    //
    // THREADING (native): these events fire on the internal threads of the
    // TcpClient / tcx::tls::Client underneath, not on the main thread:
    //  - onOpen, onMessage: the receive thread.
    //  - onClose: the receive thread when the server closes the connection or
    //    it fails; the calling thread, before the call returns, when the app
    //    calls disconnect() or connect(). For the handshake timeout below:
    //    the receive thread when it runs out during the TLS handshake, the
    //    main thread when it runs out waiting for the 101.
    //  - onError: the connect or receive thread for a failed connect or TLS
    //    handshake (the TLS handshake timeout included), the receive thread
    //    for a protocol error, the main thread for the 101 timeout.
    // A listener that touches the Node tree, GPU resources, or unguarded app
    // state must opt into main-thread delivery:
    //
    //   listener = ws.onMessage.listen(fn, Deliver::Main);
    //
    // Plain listen(fn) runs inline on the firing thread (see tcTcpClient.h).
    // An inline onClose or onError listener may call connect() to reconnect:
    // the old client's receive thread stops without touching it again (#262).
    // On Emscripten the browser fires them all on the main thread.
    // -------------------------------------------------------------------------
    Event<void> onOpen;
    Event<EventArgs> onMessage;
    Event<void> onClose;
    Event<TcpErrorEventArgs> onError;

    // -------------------------------------------------------------------------
    // Constructor / Destructor
    // -------------------------------------------------------------------------
    Client();
    ~Client();

    // -------------------------------------------------------------------------
    // Management
    // -------------------------------------------------------------------------
    bool connect(const std::string& url);
    void disconnect();

    // A string goes out as a text message (it must be UTF-8), a vector as a
    // binary message, on native and web alike.
    bool send(const std::string& message);
    bool send(const std::vector<char>& data);

    // Send a Ping. Answering the server's Pings keeps a reachable connection
    // alive, but it cannot reveal one that is gone: when the network drops
    // silently mid-path, the server's Ping and its close never arrive, so the
    // client stays Open and never reconnects. A long-lived client should ping
    // on a timer, so a dead connection surfaces through TCP -- a retransmission
    // timeout, or an RST once the path is back -- instead of hanging until the
    // app restarts. It also keeps idle timeouts in proxies from firing when the
    // server does not ping.
    //
    // The Pong is not reported to the app; a failure shows up as a disconnect.
    // Bound (platform): RFC 6455 control frames permit at most 125 payload bytes. Overflow truncates the payload, warns once per owning client and counts every truncation.
    // Returns false when not connected, and on Emscripten, where the browser
    // owns the connection and exposes no ping.
    bool sendPing(const std::string& payload = "keepalive");

    // Limits applied to the next connect(). Invalid values leave the limit unchanged.
    // Bound (security): network messages need a finite memory allowance. Overflow rejects the message with native Close 1009 (Web 4009), warns once and is counted.
    bool setMaxMessageSize(size_t bytes);
    // Bound (security): upgrade metadata needs a finite memory allowance. Overflow rejects the upgrade, closes once, warns once and is counted.
    // Includes CRLFCRLF. Minimum 4 bytes. Native only; browsers own the upgrade.
    bool setMaxHandshakeSize(size_t bytes);

    State getState() const { return trussc::internal::sharedLoad(state_)->state_; }
    bool isConnected() const { return getState() == State::Open; }

    // TLS certificate verification (wss:// only, no effect on Emscripten).
    // Default: verification is REQUIRED. Calling setTlsVerifyNone() before connect()
    // disables verification — intended only for development against self-signed
    // certs. Never use in production as it silently allows MITM.
    void setTlsVerifyNone(bool disable = true) { tlsVerifyNone_ = disable; }
    // Optional custom CA certificate (PEM). Applied to the underlying tcx::tls::Client on
    // connect(). Empty string means use the system default trust store.
    void setTlsCACertificate(const std::string& pem) { tlsCaPem_ = pem; }

    // TCP connect deadline in seconds. Default 0 = OS timeout. Forwarded to
    // TcpClient / tcx::tls::Client on the next connect(). No effect on Emscripten.
    void setConnectTimeout(float seconds) { connectTimeout_ = seconds > 0.0f ? seconds : 0.0f; }

    // Time allowed for the opening handshake, in seconds, counted from the
    // moment the TCP connection is up. Default 15. 0 = no deadline. One
    // deadline covers both stages: the TLS handshake (wss://) and then the
    // server's "101 Switching Protocols" answer to the upgrade request, so
    // the whole handshake never waits longer than this. When it runs out:
    //  - during the TLS handshake (tcx::tls::Client::setHandshakeTimeout(), checked
    //    on the receive thread): the connection is closed, then onError and
    //    onClose fire on the receive thread;
    //  - while waiting for the 101 (checked once per frame on the main
    //    thread, update event, so it needs the app's main loop): the connection
    //    is closed, then onError and onClose fire on the main thread, unless
    //    an onError listener already disconnected, reconnected or destroyed
    //    the client.
    // The TCP connect before it uses setConnectTimeout() (default: OS).
    // Applies to the next connect(). No effect on Emscripten, where the
    // browser owns the handshake.
    void setHandshakeTimeout(float seconds) { handshakeTimeout_ = seconds > 0.0f ? seconds : 0.0f; }

private:
    friend struct detail::WebSocketIngressTest;
    struct IngressRejections {
        std::atomic<uint64_t> upgrades{0}, messages{0}, controls{0}, configurations{0};
        std::atomic<bool> controlTruncationWarned{false};
    };
    enum class IngressLimit { Upgrade, Message, Control };
    struct ConnectionState : std::enable_shared_from_this<ConnectionState> {
    void setupClient(bool useTls);
    bool connect(const std::string& url);
    void disconnect(bool external = false);
    // Origin of this run's close: local disconnect opts out before joining TCP.
    std::atomic<bool> externalClose_{true};
    bool send(const std::string& message);
    bool send(const std::vector<char>& data);
    bool sendMessage(uint8_t opcode, const char* data, size_t len);
    bool sendPing(const std::string& payload);
    trussc::internal::EventSnapshotDelivery<void> onOpen, onClose;
    trussc::internal::EventSnapshotDelivery<EventArgs> onMessage;
    trussc::internal::EventSnapshotDelivery<TcpErrorEventArgs> onError;
    void handleRawReceive(TcpReceiveEventArgs& args);
    void handleTcpConnect(TcpConnectEventArgs& args);
    void handleTcpDisconnect(TcpDisconnectEventArgs& args);

    // Main thread, every frame: fails the connection when the 101 has not
    // arrived within handshakeTimeout_ of the TCP connect (disconnect, then
    // onError -> onClose, skipped when an onError listener already
    // disconnected, reconnected or destroyed the client)
    void checkHandshakeTimeout();

    void sendHandshake();
    void processHandshake(const std::string& header);
    void processFrame();
    void sendPong(const std::vector<char>& payload);

    // One masked control frame (Ping / Pong / Close), sent in a single write.
    bool sendControl(uint8_t opcode, const char* data, size_t len);

    // Fails the connection (RFC 6455 7.1.7): sends Close with statusCode,
    // notifies onError, then disconnect() (which fires onClose). disconnect()
    // is skipped when the onError listener already disconnected, reconnected
    // or destroyed the client. The caller must return right after without
    // touching members: any of the listeners may have done so (#262).
    void failConnection(uint16_t statusCode, const std::string& reason);
    void rejectIngress(IngressLimit limit, uint16_t statusCode, const std::string& reason);
    std::shared_ptr<IngressRejections> rejections_ = std::make_shared<IngressRejections>();
    bool ingressRejected_ = false;

    // Bound (security): network messages need a finite memory allowance. Overflow rejects the message with native Close 1009 (Web 4009), warns once and is counted.
    size_t maxMessageSize_ = 64ull * 1024 * 1024;
    // Bound (security): upgrade metadata needs a finite memory allowance. Overflow rejects the upgrade, closes once, warns once and is counted.
    size_t maxHandshakeSize_ = 64 * 1024;
    // Only an admitted frame's bytes are copied from a TCP delivery.
    size_t frameBytesNeeded_ = 2;

    // Default for setHandshakeTimeout(), in seconds. Why 15:
    //  - The OS never times out a server that accepted the TCP connection
    //    and then stays silent (a hung server process, a captive portal, a
    //    middlebox), so without a deadline the client stays Connecting
    //    forever and no event fires.
    //  - A TLS handshake plus the HTTP 101 is a few round trips and normally
    //    finishes in well under a few seconds, even on slow links.
    //  - The value is deliberately generous: a too-short timeout broke
    //    Schannel renegotiation in tcxCurl (commit a3b79116). A longer value
    //    only delays noticing a stalled server.
    // The TCP connect stage has an OS timeout of its own and is left to it.
    static constexpr float defaultHandshakeTimeout_ = 15.0f;

    std::unique_ptr<TcpClient> client_;
    EventListener receiveListener_;
    EventListener connectListener_;
    EventListener disconnectListener_;
    EventListener timeoutListener_;   // update event, checkHandshakeTimeout()

    float connectTimeout_ = 0.0f;
    // setHandshakeTimeout()'s value (atomic: read on the receive thread too)
    std::atomic<float> handshakeTimeout_{defaultHandshakeTimeout_};
    // Set when the upgrade request goes out (the TCP / TLS connection is up)
    // and cleared by whoever ends the wait first: the 101 on the receive
    // thread, the timeout on the main thread, the server closing the
    // connection (handleTcpDisconnect()), or disconnect().
    std::atomic<bool> awaitingUpgrade_{false};
    // Where the 101 deadline counts from, as steady_clock nanoseconds: the
    // TCP connect (for wss://, tcx::tls::Client::getTcpConnectTime())
    std::atomic<int64_t> upgradeStartNs_{0};

    std::atomic<State> state_{State::Disconnected};
    std::string host_;
    std::string path_ = "/";
    int port_ = 80;
    bool useTls_ = false;

    std::vector<char> receiveBuffer_;
    // Fragmented message in progress (RFC 6455 5.4): payload of the frames so
    // far and the opcode of its first frame (0x1 text, 0x2 binary; 0 = none).
    std::vector<char> fragmentBuffer_;
    int fragmentOpcode_ = 0;

    // Lets failConnection() see, after notifying, whether a listener destroyed
    // the client (alive_ false) or disconnected / reconnected it (connection_
    // changed). alive_ is copied before the notification and checked first.
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::atomic<unsigned> connection_{0};
    std::string handshakeNonce_;

    bool tlsVerifyNone_ = false;
    std::string tlsCaPem_;

#ifdef __EMSCRIPTEN__
    EMSCRIPTEN_WEBSOCKET_T wsHandle_ = 0;
    static void onEmscriptenMessageLimit(void* userData);
    static EM_BOOL onEmscriptenOpen(int eventType, const EmscriptenWebSocketOpenEvent *websocketEvent, void *userData);
    static EM_BOOL onEmscriptenMessage(int eventType, const EmscriptenWebSocketMessageEvent *websocketEvent, void *userData);
    static EM_BOOL onEmscriptenClose(int eventType, const EmscriptenWebSocketCloseEvent *websocketEvent, void *userData);
    static EM_BOOL onEmscriptenError(int eventType, const EmscriptenWebSocketErrorEvent *websocketEvent, void *userData);
#endif
    };
    trussc::internal::AtomicSharedPtr<ConnectionState> state_{std::make_shared<ConnectionState>()};
    std::shared_ptr<std::atomic<bool>> alive_ = std::make_shared<std::atomic<bool>>(true);
    std::shared_ptr<trussc::internal::NetworkDelivery> delivery_ = std::make_shared<trussc::internal::NetworkDelivery>();
    std::shared_ptr<trussc::internal::EventSnapshotDelivery<void>::Target> openTarget_, closeTarget_;
    std::shared_ptr<trussc::internal::EventSnapshotDelivery<EventArgs>::Target> messageTarget_;
    std::shared_ptr<trussc::internal::EventSnapshotDelivery<TcpErrorEventArgs>::Target> errorTarget_;
    bool tlsVerifyNone_ = false;
    std::string tlsCaPem_;
    float connectTimeout_ = 0.0f;
    // Bound (security): network messages need a finite memory allowance. Overflow rejects the message with native Close 1009 (Web 4009), warns once and is counted.
    size_t maxMessageSize_ = 64ull * 1024 * 1024;
    // Bound (security): upgrade metadata needs a finite memory allowance. Overflow rejects the upgrade, closes once, warns once and is counted.
    size_t maxHandshakeSize_ = 64 * 1024;
    std::shared_ptr<IngressRejections> rejections_ = std::make_shared<IngressRejections>();
    std::atomic<float> handshakeTimeout_{15.0f};

};

}  // namespace tcx::websocket

// Compatibility names are removed in v1.0.0.
namespace tcx { using WebSocketEventArgs [[deprecated("Use tcx::websocket::EventArgs. Will be removed in v1.0.0")]] = tcx::websocket::EventArgs; }
namespace tcx { using WebSocketClient [[deprecated("Use tcx::websocket::Client. Will be removed in v1.0.0")]] = tcx::websocket::Client; }
namespace trussc { using WebSocketEventArgs [[deprecated("Use tcx::websocket::EventArgs. Will be removed in v1.0.0")]] = tcx::websocket::EventArgs; }
namespace trussc { using WebSocketClient [[deprecated("Use tcx::websocket::Client. Will be removed in v1.0.0")]] = tcx::websocket::Client; }

namespace tcx::websocket {
using WebSocketClient [[deprecated("Use tcx::websocket::Client. Will be removed in v1.0.0")]] = Client;
}

namespace tcx::websocket {
using WebSocketEventArgs [[deprecated("Use tcx::websocket::EventArgs. Will be removed in v1.0.0")]] = EventArgs;
}
