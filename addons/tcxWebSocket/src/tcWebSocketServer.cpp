#include "tcWebSocketServer.h"

#ifndef __EMSCRIPTEN__

#include "tcWebSocketSha1.h"
#include <TrussC.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <string_view>
#include <thread>

using namespace std;
using namespace tc;

namespace tcx::websocket {

namespace {

using Clock = chrono::steady_clock;

constexpr const char* kAcceptGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
constexpr uint16_t kNoStatus = 1005;   // Close without a code; never sent
constexpr uint16_t kAbnormal = 1006;   // no Close received; never sent
// Bound (security): an unauthenticated peer chooses the size of its upgrade
// header. Overflow answers 431 and closes.
constexpr size_t kMaxHandshakeSize = 16 * 1024;
constexpr auto kCloseTimeout = chrono::seconds(5);
// After a protocol violation the rest of the client's data is read and thrown
// away for this long. Closing at once would reset the connection, and the
// client could lose the Close that says what went wrong.
constexpr auto kFailLinger = chrono::seconds(1);
constexpr auto kStopDrain = chrono::milliseconds(200);
constexpr auto kTickInterval = chrono::milliseconds(50);

// Inside a listener of this State's TcpServer, on one of the TcpServer's own
// threads. stop() must not wait there.
thread_local const void* tlServerThreadOf = nullptr;
struct ServerThreadScope {
    const void* previous;
    explicit ServerThreadScope(const void* state) : previous(tlServerThreadOf) { tlServerThreadOf = state; }
    ~ServerThreadScope() { tlServerThreadOf = previous; }
};

// TcpServer::sendAsync() reports a refused send through onError as well as its
// result. The result is enough, and a listener must not run under a lock.
thread_local bool tlQueueing = false;
struct QueueingScope {
    QueueingScope() { tlQueueing = true; }
    ~QueueingScope() { tlQueueing = false; }
};

string toLowerAscii(string_view s) {
    string out(s);
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    return out;
}

string_view trim(string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

// A comma-separated header value contains the token, ignoring case
bool hasToken(const string& value, const char* token) {
    string_view rest = value;
    while (true) {
        const size_t comma = rest.find(',');
        if (toLowerAscii(trim(rest.substr(0, comma))) == token) return true;
        if (comma == string_view::npos) return false;
        rest.remove_prefix(comma + 1);
    }
}

// Base64 of exactly 16 bytes: 22 digits and "=="
bool isValidKey(const string& key) {
    if (key.size() != 24 || key[22] != '=' || key[23] != '=') return false;
    return all_of(key.begin(), key.begin() + 22, [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/';
    });
}

// Well-formed UTF-8 (RFC 3629): no overlong forms, surrogates or values above
// U+10FFFF.
bool isValidUtf8(const char* data, size_t size) {
    const auto* p = reinterpret_cast<const unsigned char*>(data);
    const auto* end = p + size;
    while (p < end) {
        const unsigned char c = *p;
        if (c < 0x80) { ++p; continue; }
        int more;
        unsigned char lo = 0x80, hi = 0xBF;  // allowed range of the second byte
        if (c >= 0xC2 && c <= 0xDF) more = 1;
        else if (c >= 0xE0 && c <= 0xEF) { more = 2; if (c == 0xE0) lo = 0xA0; if (c == 0xED) hi = 0x9F; }
        else if (c >= 0xF0 && c <= 0xF4) { more = 3; if (c == 0xF0) lo = 0x90; if (c == 0xF4) hi = 0x8F; }
        else return false;
        if (end - p <= more) return false;
        if (p[1] < lo || p[1] > hi) return false;
        for (int i = 2; i <= more; ++i) if ((p[i] & 0xC0) != 0x80) return false;
        p += more + 1;
    }
    return true;
}

// Codes that may appear in a Close frame (RFC 6455 7.4)
bool isSendableCode(uint16_t code) {
    return (code >= 1000 && code <= 1003) || (code >= 1007 && code <= 1014) || (code >= 3000 && code <= 4999);
}

// One unmasked frame with FIN set
vector<char> makeFrame(uint8_t opcode, const char* data, size_t size) {
    vector<char> frame;
    frame.reserve(size + 10);
    frame.push_back((char)(0x80 | opcode));
    if (size < 126) {
        frame.push_back((char)size);
    } else if (size < 65536) {
        frame.push_back((char)126);
        frame.push_back((char)(size >> 8));
        frame.push_back((char)size);
    } else {
        frame.push_back((char)127);
        for (int i = 7; i >= 0; --i) frame.push_back((char)((uint64_t)size >> (i * 8)));
    }
    if (size) frame.insert(frame.end(), data, data + size);
    return frame;
}

struct UpgradeRequest {
    string path, key, origin;
    string refusal;  // status line when refused, e.g. "400 Bad Request"
};

// Headers may contain tabs, the request line may not
bool hasControlCharacter(string_view line, bool allowTab) {
    for (char c : line) if (((unsigned char)c < 0x20 && !(allowTab && c == '\t')) || c == 0x7F) return true;
    return false;
}

// `head` is the request up to, not including, the final CRLFCRLF
UpgradeRequest parseUpgrade(string_view head) {
    UpgradeRequest out;
    auto refuse = [&](const char* status) { out.refusal = status; return out; };

    size_t lineEnd = head.find("\r\n");
    string_view line = head.substr(0, lineEnd);
    if (hasControlCharacter(line, false)) return refuse("400 Bad Request");
    const size_t sp1 = line.find(' '), sp2 = line.rfind(' ');
    if (sp1 == string_view::npos || sp2 == sp1) return refuse("400 Bad Request");
    const string_view version = line.substr(sp2 + 1);
    out.path = string(line.substr(sp1 + 1, sp2 - sp1 - 1));
    if (version.size() != 8 || version.substr(0, 7) != "HTTP/1." || version[7] < '0' || version[7] > '9' ||
        out.path.empty() || out.path.find(' ') != string::npos) return refuse("400 Bad Request");

    map<string, string> headers;
    while (lineEnd != string_view::npos) {
        head.remove_prefix(lineEnd + 2);
        lineEnd = head.find("\r\n");
        line = head.substr(0, lineEnd);
        const size_t colon = line.find(':');
        // Also refuses folded lines and a space before the colon, which
        // proxies and servers are known to read differently.
        if (colon == string_view::npos || colon == 0 ||
            line.substr(0, colon).find_first_of(" \t") != string_view::npos) return refuse("400 Bad Request");
        if (hasControlCharacter(line, true)) return refuse("400 Bad Request");
        const string name = toLowerAscii(line.substr(0, colon));
        const string value(trim(line.substr(colon + 1)));
        auto [it, added] = headers.emplace(name, value);
        if (added) continue;
        if (name == "host" || name == "origin" || name.rfind("sec-websocket-key", 0) == 0 ||
            name == "sec-websocket-version") return refuse("400 Bad Request");
        it->second += "," + value;
    }

    if (!hasToken(headers["upgrade"], "websocket") || !hasToken(headers["connection"], "upgrade") ||
        headers["sec-websocket-version"] != "13") return refuse("426 Upgrade Required");
    if (headers["host"].empty() || !isValidKey(headers["sec-websocket-key"]) || version[7] < '1')
        return refuse("400 Bad Request");
    out.key = headers["sec-websocket-key"];
    out.origin = headers["origin"];
    return out;
}

// One accepted TCP connection. The parsing members belong to the client's
// receive thread; the rest is guarded by `mutex` or atomic.
struct Connection {
    enum class Phase {
        Handshake,
        Open,
        Closing,  // our Close is queued
        Closed,   // onClose fired or is due; only the TCP connection is left
    };

    int id = -1;
    string host;
    int port = 0;
    size_t maxMessageSize = 0;

    // Held while queueing a frame, so that nothing can follow our Close and
    // nothing can precede the 101. Never held while a listener runs.
    std::mutex mutex;
    Phase phase = Phase::Handshake;
    bool closeFired = false;       // finish() ran
    bool closeQueued = false;      // false if the send queue had no room for our Close
    bool opened = false;           // onOpen fired or is about to
    bool delivering = false;       // a listener is running for this client
    bool closePending = false;     // onClose waits for that listener
    ServerCloseEventArgs closeArgs;
    Clock::time_point deadline;    // Closing, Closed: when to cut the connection
    Clock::time_point created = Clock::now();
    Clock::time_point lastPing;

    atomic<Clock::rep> lastReceive{Clock::now().time_since_epoch().count()};
    atomic<bool> dropAfterFlush{false};

    // Receive thread only
    vector<char> buffer;
    size_t scanned = 0;            // of the upgrade header
    vector<char> message;          // fragments so far
    int messageOpcode = 0;         // 0: no fragmented message in progress
    bool discard = false;          // ignore whatever else arrives

    void touch() { lastReceive = Clock::now().time_since_epoch().count(); }
    Clock::time_point lastReceived() const { return Clock::time_point(Clock::duration(lastReceive.load())); }
};
using ConnectionPtr = shared_ptr<Connection>;
using Phase = Connection::Phase;

} // namespace

// =============================================================================
// State
// =============================================================================
// Outlives the Server while one of the TcpServer's threads is in a listener.
struct Server::State : enable_shared_from_this<Server::State> {
    // Closed by ~Server(), after which no event reaches the Server's Events
    shared_ptr<tc::internal::NetworkDelivery> gate = make_shared<tc::internal::NetworkDelivery>();
    tc::internal::EventSnapshotDelivery<ServerOpenEventArgs> onOpen;
    tc::internal::EventSnapshotDelivery<ServerMessageEventArgs> onMessage;
    tc::internal::EventSnapshotDelivery<ServerCloseEventArgs> onClose;
    tc::internal::EventSnapshotDelivery<TcpServerErrorEventArgs> onError;
    shared_ptr<tc::internal::EventSnapshotDelivery<ServerOpenEventArgs>::Target> openTarget;
    shared_ptr<tc::internal::EventSnapshotDelivery<ServerMessageEventArgs>::Target> messageTarget;
    shared_ptr<tc::internal::EventSnapshotDelivery<ServerCloseEventArgs>::Target> closeTarget;
    shared_ptr<tc::internal::EventSnapshotDelivery<TcpServerErrorEventArgs>::Target> errorTarget;

    mutable mutex connectionsMutex;
    map<int, ConnectionPtr> connections;

    mutex originsMutex;
    vector<string> origins;  // lower case

    atomic<bool> stopping{false};
    atomic<bool> refusalWarned{false};
    // Bound (security): a client chooses its message size. Overflow is refused with Close 1009 from the frame header, before the payload is stored.
    atomic<size_t> maxMessageSize{1024 * 1024};
    atomic<float> handshakeTimeout{10.0f};
    atomic<float> pingInterval{30.0f};
    Clock::time_point lastTick;  // main thread

    EventListener connectL, receiveL, disconnectL, errorL, completeL, updateL;
    // Last member: its destructor joins the threads that use the ones above
    TcpServer tcp;

    void init(Server& server);
    void stop();

    ConnectionPtr find(int id) const;
    vector<ConnectionPtr> snapshot() const;

    void handleConnect(const TcpClientConnectEventArgs& e);
    void handleReceive(TcpServerReceiveEventArgs& e);
    void handleDisconnect(int id);
    void handleSendComplete(int id);
    void tick();

    bool readHandshake(const ConnectionPtr& c);
    void refuse(const ConnectionPtr& c, const string& status);
    bool readFrame(const ConnectionPtr& c, size_t& pos);
    void readClose(const ConnectionPtr& c, const char* payload, size_t size);
    void deliverMessage(const ConnectionPtr& c, int opcode, vector<char>&& payload);

    SendResult queue(int id, vector<char>&& bytes);
    SendResult sendMessage(int id, uint8_t opcode, const char* data, size_t size);
    int broadcastMessage(uint8_t opcode, const char* data, size_t size);
    void queueClose(Connection& c, uint16_t code, const string& reason);
    void fail(const ConnectionPtr& c, uint16_t code, const string& reason);
    void finish(const ConnectionPtr& c, uint16_t code, const string& reason, bool clean);
    void endDelivery(const ConnectionPtr& c);
    void dropWhenFlushed(const ConnectionPtr& c);
    void drop(int id);
};

void Server::State::init(Server& server) {
    openTarget = decltype(onOpen)::bind(server.onOpen, gate);
    messageTarget = decltype(onMessage)::bind(server.onMessage, gate);
    closeTarget = decltype(onClose)::bind(server.onClose, gate);
    errorTarget = decltype(onError)::bind(server.onError, gate);
    onOpen.target = openTarget;
    onMessage.target = messageTarget;
    onClose.target = closeTarget;
    onError.target = errorTarget;

    // Weak: a strong reference here would keep the State alive forever. The
    // locked one keeps it alive when a listener destroys the Server.
    auto on = [weak = weak_from_this()](auto fn) {
        return [weak, fn](auto& e) {
            if (auto self = weak.lock()) {
                ServerThreadScope scope(self.get());
                fn(*self, e);
            }
        };
    };
    connectL = tcp.onClientConnect.listen(on([](State& s, TcpClientConnectEventArgs& e) { s.handleConnect(e); }));
    receiveL = tcp.onReceive.listen(on([](State& s, TcpServerReceiveEventArgs& e) { s.handleReceive(e); }));
    disconnectL = tcp.onClientDisconnect.listen(on([](State& s, TcpClientDisconnectEventArgs& e) { s.handleDisconnect(e.clientId); }));
    completeL = tcp.onSendComplete.listen(on([](State& s, TcpSendCompleteEventArgs& e) { s.handleSendComplete(e.clientId); }));
    // Also fires on the thread that calls start(), so no ServerThreadScope
    errorL = tcp.onError.listen([weak = weak_from_this()](TcpServerErrorEventArgs& e) {
        if (tlQueueing) return;
        auto self = weak.lock();
        if (!self) return;
        if (e.clientId >= 0) {
            // Nothing about a connection that never opened (port scans etc.)
            auto c = self->find(e.clientId);
            if (!c) return;
            lock_guard<mutex> lock(c->mutex);
            if (!c->opened) return;
        }
        self->onError.notifyExternal(e);
    });
}

ConnectionPtr Server::State::find(int id) const {
    lock_guard<mutex> lock(connectionsMutex);
    auto it = connections.find(id);
    return it == connections.end() ? nullptr : it->second;
}

vector<ConnectionPtr> Server::State::snapshot() const {
    lock_guard<mutex> lock(connectionsMutex);
    vector<ConnectionPtr> out;
    out.reserve(connections.size());
    for (auto& [id, c] : connections) out.push_back(c);
    return out;
}

// -----------------------------------------------------------------------------
// TcpServer events
// -----------------------------------------------------------------------------
void Server::State::handleConnect(const TcpClientConnectEventArgs& e) {
    auto c = make_shared<Connection>();
    c->id = e.clientId;
    c->host = e.host;
    c->port = e.port;
    c->maxMessageSize = maxMessageSize;
    lock_guard<mutex> lock(connectionsMutex);
    connections[e.clientId] = c;
}

void Server::State::handleReceive(TcpServerReceiveEventArgs& e) {
    auto c = find(e.clientId);
    if (!c || c->discard) return;
    c->touch();
    c->buffer.insert(c->buffer.end(), e.data.begin(), e.data.end());
    {
        unique_lock<mutex> lock(c->mutex);
        if (c->phase == Phase::Handshake) {
            lock.unlock();
            if (!readHandshake(c)) return;
        }
    }

    size_t pos = 0;
    while (!c->discard && readFrame(c, pos)) {}
    if (c->discard) {
        vector<char>().swap(c->buffer);
        vector<char>().swap(c->message);
    } else {
        c->buffer.erase(c->buffer.begin(), c->buffer.begin() + pos);
    }
}

void Server::State::handleDisconnect(int id) {
    auto c = find(id);
    if (!c) return;
    finish(c, kAbnormal, "", false);
    lock_guard<mutex> lock(connectionsMutex);
    connections.erase(id);
}

void Server::State::handleSendComplete(int id) {
    auto c = find(id);
    if (c && c->dropAfterFlush && tcp.getSendAsyncPendingBytes(id) == 0) drop(id);
}

// Main thread, from the update event
void Server::State::tick() {
    const auto now = Clock::now();
    if (now - lastTick < kTickInterval) return;
    lastTick = now;

    auto all = snapshot();
    if (all.empty()) return;
    // TcpServer removes a client without an event when a send to it timed out
    // half way, so look for the ones that are gone.
    const vector<int> ids = tcp.getClientIds();
    const float handshakeLimit = handshakeTimeout, interval = pingInterval;

    for (auto& c : all) {
        const bool gone = std::find(ids.begin(), ids.end(), c->id) == ids.end();
        const char* reason = nullptr;
        {
            lock_guard<mutex> lock(c->mutex);
            // The listener may be waiting for this thread; dropping the client
            // would wait for the listener. Next time.
            if (c->delivering) continue;
            if (gone) {
                reason = "Connection lost";
            } else if (c->phase == Phase::Handshake) {
                if (handshakeLimit > 0 && now - c->created > chrono::duration<float>(handshakeLimit)) reason = "Handshake timeout";
            } else if (c->phase == Phase::Open) {
                if (interval > 0) {
                    const chrono::duration<float> period(interval);
                    if (now - c->lastReceived() > period * 2) {
                        reason = "No answer to Ping";
                    } else if (now - c->lastPing > period) {
                        c->lastPing = now;
                        queue(c->id, makeFrame(0x9, nullptr, 0));
                    }
                }
            } else if (now > c->deadline) {
                reason = "No answer to Close";
            }
        }
        if (!reason) continue;
        finish(c, kAbnormal, reason, false);
        drop(c->id);
    }
}

// -----------------------------------------------------------------------------
// Opening handshake
// -----------------------------------------------------------------------------
// True once the connection is open and frames may follow in the buffer
bool Server::State::readHandshake(const ConnectionPtr& c) {
    static constexpr string_view kEnd = "\r\n\r\n";
    const string_view text(c->buffer.data(), c->buffer.size());
    const size_t end = text.find(kEnd, c->scanned > 3 ? c->scanned - 3 : 0);
    c->scanned = text.size();
    if (end == string_view::npos ? text.size() > kMaxHandshakeSize : end + 4 > kMaxHandshakeSize) {
        refuse(c, "431 Request Header Fields Too Large");
        return false;
    }
    if (end == string_view::npos) return false;

    if (text.substr(0, 4) != "GET ") { refuse(c, "405 Method Not Allowed"); return false; }
    UpgradeRequest request = parseUpgrade(text.substr(0, end));
    if (request.refusal.empty() && !request.origin.empty()) {
        lock_guard<mutex> lock(originsMutex);
        if (!origins.empty() && std::find(origins.begin(), origins.end(), toLowerAscii(request.origin)) == origins.end())
            request.refusal = "403 Forbidden";
    }
    if (request.refusal.empty() && stopping) request.refusal = "503 Service Unavailable";
    if (!request.refusal.empty()) { refuse(c, request.refusal); return false; }

    const auto digest = detail::sha1::calculate(request.key + kAcceptGuid);
    const string response =
        "HTTP/1.1 101 Switching Protocols\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Accept: " + toBase64(digest) + "\r\n\r\n";
    c->buffer.erase(c->buffer.begin(), c->buffer.begin() + end + 4);
    {
        lock_guard<mutex> lock(c->mutex);
        if (c->phase != Phase::Handshake) return false;  // timed out meanwhile
        if (!queue(c->id, vector<char>(response.begin(), response.end()))) return false;
        c->phase = Phase::Open;
        c->opened = true;
        c->delivering = true;
        c->lastPing = Clock::now();
    }
    ServerOpenEventArgs args{c->id, c->host, c->port, request.path, request.origin};
    onOpen.notifyExternal(args);
    endDelivery(c);
    return true;
}

void Server::State::refuse(const ConnectionPtr& c, const string& status) {
    const bool first = !refusalWarned.exchange(true);
    (first ? logWarning("WebSocketServer") : logVerbose("WebSocketServer"))
        << "Refused a connection from " << c->host << ": " << status
        << (first ? " (further refusals are logged as Verbose)" : "");
    c->discard = true;
    vector<char>().swap(c->buffer);
    const string body = status.substr(0, 3) == "426" ? "This is a WebSocket server.\n" : status.substr(4) + "\n";
    string response = "HTTP/1.1 " + status + "\r\n";
    if (status.substr(0, 3) == "426") response += "Upgrade: websocket\r\nSec-WebSocket-Version: 13\r\n";
    if (status.substr(0, 3) == "405") response += "Allow: GET\r\n";
    response += "Connection: close\r\nContent-Type: text/plain\r\nContent-Length: " + to_string(body.size()) + "\r\n\r\n" + body;
    {
        lock_guard<mutex> lock(c->mutex);
        if (c->phase != Phase::Handshake) return;
        c->phase = Phase::Closed;
        c->closeFired = true;  // onOpen never fired, so neither does onClose
        c->deadline = Clock::now() + kCloseTimeout;
        queue(c->id, vector<char>(response.begin(), response.end()));
    }
    dropWhenFlushed(c);
}

// -----------------------------------------------------------------------------
// Frames
// -----------------------------------------------------------------------------
// Handles the frame at `pos`, if all of it has arrived, and moves `pos` past
// it. False: wait for more bytes.
bool Server::State::readFrame(const ConnectionPtr& c, size_t& pos) {
    auto* bytes = reinterpret_cast<unsigned char*>(c->buffer.data()) + pos;
    const size_t available = c->buffer.size() - pos;
    if (available < 2) return false;

    const bool fin = bytes[0] & 0x80;
    const int opcode = bytes[0] & 0x0F;
    const bool control = opcode & 0x8;
    uint64_t size = bytes[1] & 0x7F;
    size_t header = 2;

    // The first two bytes are enough to refuse most violations
    if (bytes[0] & 0x70) { fail(c, 1002, "Reserved bits set"); return false; }
    if (opcode > 0xA || (opcode > 0x2 && opcode < 0x8)) { fail(c, 1002, "Unknown opcode"); return false; }
    if (!(bytes[1] & 0x80)) { fail(c, 1002, "Client frame is not masked"); return false; }
    if (control && !fin) { fail(c, 1002, "Fragmented control frame"); return false; }
    if (control && size > 125) { fail(c, 1002, "Control frame too long"); return false; }
    if (opcode == 0 && !c->messageOpcode) { fail(c, 1002, "Continuation without a message"); return false; }
    if (!control && opcode != 0 && c->messageOpcode) { fail(c, 1002, "New message inside a fragmented one"); return false; }

    if (size == 126) {
        if (available < 4) return false;
        size = ((uint64_t)bytes[2] << 8) | bytes[3];
        header = 4;
    } else if (size == 127) {
        if (available < 10) return false;
        size = 0;
        for (int i = 0; i < 8; ++i) size = (size << 8) | bytes[2 + i];
        header = 10;
        if (size >> 63) { fail(c, 1002, "Invalid frame length"); return false; }
    }
    // RFC 6455 5.2: the shortest form that fits
    if ((header == 4 && size < 126) || (header == 10 && size < 65536)) {
        fail(c, 1002, "Frame length is not minimal");
        return false;
    }
    if (!control && size > c->maxMessageSize - c->message.size()) {
        fail(c, 1009, "Message too big");
        return false;
    }
    header += 4;
    if (available < header || available - header < size) return false;

    const unsigned char* mask = bytes + header - 4;
    unsigned char* payload = bytes + header;
    for (size_t i = 0; i < size; ++i) payload[i] ^= mask[i & 3];
    const char* data = reinterpret_cast<const char*>(payload);
    const size_t length = (size_t)size;
    pos += header + length;

    if (opcode == 0x8) {
        readClose(c, data, length);
        return false;
    }
    if (opcode == 0x9) {
        lock_guard<mutex> lock(c->mutex);
        if (c->phase == Phase::Open) queue(c->id, makeFrame(0xA, data, length));
        return true;
    }
    if (opcode == 0xA) return true;

    if (fin && opcode != 0) {
        deliverMessage(c, opcode, vector<char>(data, data + length));
        return true;
    }
    if (opcode != 0) c->messageOpcode = opcode;
    c->message.insert(c->message.end(), data, data + length);
    if (fin) {
        vector<char> whole;
        whole.swap(c->message);
        const int first = c->messageOpcode;
        c->messageOpcode = 0;
        deliverMessage(c, first, std::move(whole));
    }
    return true;
}

void Server::State::deliverMessage(const ConnectionPtr& c, int opcode, vector<char>&& payload) {
    if (opcode == 0x1 && !isValidUtf8(payload.data(), payload.size())) {
        fail(c, 1007, "Text is not valid UTF-8");
        return;
    }
    {
        lock_guard<mutex> lock(c->mutex);
        if (c->phase != Phase::Open) return;  // disconnectClient() was called
        c->delivering = true;
    }
    ServerMessageEventArgs args;
    args.clientId = c->id;
    args.isBinary = opcode == 0x2;
    if (!args.isBinary) args.message.assign(payload.begin(), payload.end());
    args.data = std::move(payload);
    onMessage.notifyExternal(args);
    endDelivery(c);
}

void Server::State::readClose(const ConnectionPtr& c, const char* payload, size_t size) {
    uint16_t code = kNoStatus;
    string reason;
    if (size == 1) { fail(c, 1002, "Invalid Close payload"); return; }
    if (size >= 2) {
        code = (uint16_t)(((unsigned char)payload[0] << 8) | (unsigned char)payload[1]);
        reason.assign(payload + 2, size - 2);
        if (!isSendableCode(code)) { fail(c, 1002, "Invalid Close code"); return; }
        if (!isValidUtf8(reason.data(), reason.size())) { fail(c, 1007, "Close reason is not valid UTF-8"); return; }
    }
    c->discard = true;
    bool clean;
    {
        lock_guard<mutex> lock(c->mutex);
        if (c->phase == Phase::Open) queueClose(*c, code, "");  // else: this answers ours
        clean = c->closeQueued;
    }
    finish(c, code, reason, clean);
    dropWhenFlushed(c);
}

// -----------------------------------------------------------------------------
// Closing
// -----------------------------------------------------------------------------
// Call with c.mutex held
void Server::State::queueClose(Connection& c, uint16_t code, const string& reason) {
    string payload;
    if (code != kNoStatus) {
        payload.push_back((char)(code >> 8));
        payload.push_back((char)code);
        payload += reason;
    }
    c.closeQueued = (bool)queue(c.id, makeFrame(0x8, payload.data(), payload.size()));
    c.phase = Phase::Closing;
    c.deadline = Clock::now() + kCloseTimeout;
}

// The client broke the protocol. Receive thread.
void Server::State::fail(const ConnectionPtr& c, uint16_t code, const string& reason) {
    c->discard = true;
    bool report = false;
    {
        lock_guard<mutex> lock(c->mutex);
        if (c->phase == Phase::Open) {
            queueClose(*c, code, reason);
            report = true;
        }
        if (c->phase != Phase::Closed) c->deadline = Clock::now() + kFailLinger;
    }
    if (report) {
        TcpServerErrorEventArgs args;
        args.message = reason;
        args.clientId = c->id;
        onError.notifyExternal(args);
    }
    finish(c, code, reason, false);
}

// Fires onClose once, unless onOpen never fired. Any thread.
void Server::State::finish(const ConnectionPtr& c, uint16_t code, const string& reason, bool clean) {
    ServerCloseEventArgs args{c->id, code, reason, clean};
    {
        lock_guard<mutex> lock(c->mutex);
        if (c->phase != Phase::Closing && c->phase != Phase::Closed) c->deadline = Clock::now() + kCloseTimeout;
        c->phase = Phase::Closed;
        if (c->closeFired) return;
        c->closeFired = true;
        if (!c->opened) return;
        if (c->delivering) {
            c->closePending = true;
            c->closeArgs = args;
            return;
        }
        c->delivering = true;
    }
    onClose.notifyExternal(args);
    endDelivery(c);
}

void Server::State::endDelivery(const ConnectionPtr& c) {
    unique_lock<mutex> lock(c->mutex);
    if (c->closePending) {
        c->closePending = false;
        ServerCloseEventArgs args = c->closeArgs;
        lock.unlock();
        onClose.notifyExternal(args);
        lock.lock();
    }
    // The receive thread read nothing while the listener ran
    c->touch();
    c->delivering = false;
}

void Server::State::dropWhenFlushed(const ConnectionPtr& c) {
    // Set after the last frame was queued, then checked here as well: whichever
    // of this and handleSendComplete() comes last sees an empty queue.
    c->dropAfterFlush = true;
    if (tcp.getSendAsyncPendingBytes(c->id) == 0) drop(c->id);
}

void Server::State::drop(int id) {
    tcp.disconnectClient(id);
    lock_guard<mutex> lock(connectionsMutex);
    connections.erase(id);
}

void Server::State::stop() {
    if (tcp.isRunning()) {
        stopping = true;  // refuse handshakes that finish from here on
        for (auto& c : snapshot()) {
            lock_guard<mutex> lock(c->mutex);
            if (c->phase == Phase::Open) queueClose(*c, 1001, "Server stopped");
        }
        if (tlServerThreadOf != this) {
            const auto until = Clock::now() + kStopDrain;
            auto waiting = [&] {
                for (auto& c : snapshot()) {
                    lock_guard<mutex> lock(c->mutex);
                    if (c->phase == Phase::Closing) return true;
                }
                return false;
            };
            while (waiting() && Clock::now() < until) this_thread::sleep_for(chrono::milliseconds(2));
        }
    }
    tcp.stop();
    for (auto& c : snapshot()) finish(c, kAbnormal, "Server stopped", false);
    lock_guard<mutex> lock(connectionsMutex);
    connections.clear();
}

// -----------------------------------------------------------------------------
// Sending
// -----------------------------------------------------------------------------
SendResult Server::State::queue(int id, vector<char>&& bytes) {
    QueueingScope scope;
    return tcp.sendAsync(id, std::move(bytes));
}

SendResult Server::State::sendMessage(int id, uint8_t opcode, const char* data, size_t size) {
    if (!tcp.isRunning()) return {SendError::NotRunning, 0};
    auto c = find(id);
    if (!c) return {SendError::ClientNotFound, 0};
    try {
        auto frame = makeFrame(opcode, data, size);
        lock_guard<mutex> lock(c->mutex);
        if (c->phase == Phase::Handshake) return {SendError::ClientNotFound, 0};
        if (c->phase != Phase::Open) return {SendError::Disconnected, 0};
        return queue(id, std::move(frame));
    } catch (const bad_alloc&) {
        return {SendError::AllocationFailed, 0};
    } catch (const length_error&) {
        return {SendError::AllocationFailed, 0};
    }
}

int Server::State::broadcastMessage(uint8_t opcode, const char* data, size_t size) {
    int accepted = 0;
    try {
        const auto frame = makeFrame(opcode, data, size);
        for (auto& c : snapshot()) {
            vector<char> copy = frame;
            lock_guard<mutex> lock(c->mutex);
            if (c->phase == Phase::Open && queue(c->id, std::move(copy))) ++accepted;
        }
    } catch (const bad_alloc&) {
        logError("WebSocketServer") << "Out of memory in broadcastAsync()";
    } catch (const length_error&) {
        logError("WebSocketServer") << "Message too big in broadcastAsync()";
    }
    return accepted;
}

// =============================================================================
// Server
// =============================================================================
Server::Server() : state_(make_shared<State>()) {
    state_->init(*this);
    state_->tcp.setNoDelay(true);
}

Server::~Server() {
    // Events are part of this object, so none may fire from here on
    state_->gate->close();
    state_->updateL.disconnect();
    state_->stop();
}

void Server::setBindAddress(const string& address) { state_->tcp.setBindAddress(address); }

bool Server::start(int port, int maxClients) {
    auto state = state_;
    if (state->tcp.isRunning()) {
        logWarning("WebSocketServer") << "start() ignored: already running on port " << state->tcp.getPort();
        return false;
    }
    if (tlServerThreadOf == state.get()) {
        logError("WebSocketServer") << "start() cannot be called from a listener on one of the server's own threads";
        return false;
    }
    // Clears what an earlier stop() from a listener left behind
    state->stop();
    state->stopping = false;
    if (!state->updateL.isConnected()) {
        state->updateL = events().update.listen([weak = weak_ptr<State>(state)] {
            if (auto self = weak.lock()) self->tick();
        }, EventPriority::BeforeApp);
    }
    return state->tcp.start(port, maxClients);
}

void Server::stop() { auto state = state_; state->stop(); }
bool Server::isRunning() const { return state_->tcp.isRunning(); }
int Server::getPort() const { return state_->tcp.getPort(); }

vector<int> Server::getClientIds() const {
    vector<int> ids;
    for (auto& c : state_->snapshot()) {
        lock_guard<mutex> lock(c->mutex);
        if (c->phase == Phase::Open) ids.push_back(c->id);
    }
    return ids;
}

int Server::getClientCount() const { return (int)getClientIds().size(); }

void Server::disconnectClient(int clientId, uint16_t code, const string& reason) {
    auto state = state_;
    auto c = state->find(clientId);
    if (!c) return;
    if (!isSendableCode(code)) {
        logWarning("WebSocketServer") << "Close code " << code << " cannot be sent; using 1000";
        code = 1000;
    }
    // A control frame holds 125 bytes, two of them the code. Cut between
    // characters.
    string text = reason;
    if (text.size() > 123) {
        size_t cut = 123;
        while (cut > 0 && ((unsigned char)text[cut] & 0xC0) == 0x80) --cut;
        text.resize(cut);
    }
    lock_guard<mutex> lock(c->mutex);
    if (c->phase == Phase::Open) state->queueClose(*c, code, text);
}

SendResult Server::sendAsync(int clientId, const string& message) {
    auto state = state_;
    return state->sendMessage(clientId, 0x1, message.data(), message.size());
}
SendResult Server::sendAsync(int clientId, const vector<char>& data) {
    auto state = state_;
    return state->sendMessage(clientId, 0x2, data.data(), data.size());
}
int Server::broadcastAsync(const string& message) {
    auto state = state_;
    return state->broadcastMessage(0x1, message.data(), message.size());
}
int Server::broadcastAsync(const vector<char>& data) {
    auto state = state_;
    return state->broadcastMessage(0x2, data.data(), data.size());
}
size_t Server::getSendAsyncPendingBytes(int clientId) const { return state_->tcp.getSendAsyncPendingBytes(clientId); }
void Server::setSendAsyncBufferSize(size_t bytes) { state_->tcp.setSendAsyncBufferSize(bytes); }

void Server::setNoDelay(bool noDelay) { state_->tcp.setNoDelay(noDelay); }

void Server::setAllowedOrigins(const vector<string>& origins) {
    vector<string> lower;
    for (auto& origin : origins) lower.push_back(toLowerAscii(origin));
    lock_guard<mutex> lock(state_->originsMutex);
    state_->origins = std::move(lower);
}

bool Server::setMaxMessageSize(size_t bytes) {
    if (bytes == 0 || bytes > numeric_limits<size_t>::max() - 14) {
        logWarning("WebSocketServer") << "Invalid message limit; configuration unchanged";
        return false;
    }
    state_->maxMessageSize = bytes;
    return true;
}

void Server::setHandshakeTimeout(float seconds) { state_->handshakeTimeout = seconds; }
void Server::setPingInterval(float seconds) { state_->pingInterval = seconds; }

} // namespace tcx::websocket

#endif // __EMSCRIPTEN__
