// Server tests: tcx::websocket::Server against the real Client, and against a
// raw TCP client that writes handshakes and frames by hand.
#pragma once
#ifndef __EMSCRIPTEN__

#include "../../src/tcWebSocketSha1.h"

namespace {

using tcx::websocket::Server;
using tcx::websocket::ServerOpenEventArgs;
using tcx::websocket::ServerMessageEventArgs;
using tcx::websocket::ServerCloseEventArgs;

const char* const kSampleKey = "dGhlIHNhbXBsZSBub25jZQ==";  // RFC 6455 1.3

struct ServerRecorder {
    mutex m;
    vector<string> events;  // "open 1", "message 1", "error 1", "close 1"
    vector<ServerOpenEventArgs> opens;
    vector<ServerMessageEventArgs> messages;
    vector<ServerCloseEventArgs> closes;
    vector<string> errors;
    EventListener openL, messageL, closeL, errorL;

    explicit ServerRecorder(Server& s) {
        openL = s.onOpen.listen([this](ServerOpenEventArgs& e) { lock_guard<mutex> l(m); events.push_back("open " + to_string(e.clientId)); opens.push_back(e); });
        messageL = s.onMessage.listen([this](ServerMessageEventArgs& e) { lock_guard<mutex> l(m); events.push_back("message " + to_string(e.clientId)); messages.push_back(e); });
        closeL = s.onClose.listen([this](ServerCloseEventArgs& e) { lock_guard<mutex> l(m); events.push_back("close " + to_string(e.clientId)); closes.push_back(e); });
        errorL = s.onError.listen([this](TcpServerErrorEventArgs& e) { lock_guard<mutex> l(m); events.push_back("error " + to_string(e.clientId)); errors.push_back(e.message); });
    }
    size_t openCount() { lock_guard<mutex> l(m); return opens.size(); }
    size_t messageCount() { lock_guard<mutex> l(m); return messages.size(); }
    size_t closeCount() { lock_guard<mutex> l(m); return closes.size(); }
    size_t errorCount() { lock_guard<mutex> l(m); return errors.size(); }
    ServerCloseEventArgs lastClose() { lock_guard<mutex> l(m); return closes.empty() ? ServerCloseEventArgs{} : closes.back(); }
    ServerMessageEventArgs lastMessage() { lock_guard<mutex> l(m); return messages.empty() ? ServerMessageEventArgs{} : messages.back(); }
    int lastId() { lock_guard<mutex> l(m); return opens.empty() ? -1 : opens.back().clientId; }
};

bool startLocal(Server& s, int maxClients = 64) {
    s.setBindAddress("127.0.0.1");
    return s.start(0, maxClients);
}

string handshake(const string& extra = "", const string& path = "/") {
    return "GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\nUpgrade: websocket\r\nConnection: keep-alive, Upgrade\r\n"
           "Sec-WebSocket-Version: 13\r\nSec-WebSocket-Key: " + string(kSampleKey) + "\r\n" + extra + "\r\n";
}

// One masked client frame; `size` overrides the length written in the header
string clientFrame(uint8_t firstByte, const string& payload, bool masked = true) {
    vector<char> plain = frame(firstByte, payload);
    string out(plain.begin(), plain.end());
    if (!masked) return out;
    out[1] = (char)(out[1] | 0x80);
    const size_t header = out.size() - payload.size();
    const char mask[4] = {0x11, 0x22, (char)0x83, 0x44};
    for (size_t i = 0; i < payload.size(); ++i) out[header + i] = (char)(out[header + i] ^ mask[i % 4]);
    out.insert(header, mask, 4);
    return out;
}

string closePayload(uint16_t code, const string& reason = "") {
    return string{(char)(code >> 8), (char)code} + reason;
}

struct RawClient {
    TcpClient tcp;
    mutex m;
    string inbox;
    bool closed = false;
    atomic<bool> stalled{false};  // stop reading, so that the server's queue fills up
    EventListener receiveL, disconnectL;

    RawClient() {
        receiveL = tcp.onReceive.listen([this](TcpReceiveEventArgs& e) { while (stalled) this_thread::sleep_for(chrono::milliseconds(1)); lock_guard<mutex> l(m); inbox.append(e.data.begin(), e.data.end()); });
        disconnectL = tcp.onDisconnect.listen([this](TcpDisconnectEventArgs&) { lock_guard<mutex> l(m); closed = true; });
    }
    ~RawClient() { stalled = false; tcp.disconnect(); }
    bool connect(Server& s) { return tcp.connect("127.0.0.1", s.getPort()); }
    bool open(Server& s, const string& extra = "", const string& path = "/") {
        return connect(s) && tcp.send(handshake(extra, path)) && waitFor([&] { return head().find("101") != string::npos && head().size() > 20; });
    }
    string head() { lock_guard<mutex> l(m); auto end = inbox.find("\r\n\r\n"); return end == string::npos ? "" : inbox.substr(0, end + 4); }
    bool isClosed() { lock_guard<mutex> l(m); return closed; }

    struct Frame { int opcode; bool fin, masked; string payload; };
    vector<Frame> frames() {
        lock_guard<mutex> l(m);
        vector<Frame> out;
        size_t p = inbox.find("\r\n\r\n");
        if (p == string::npos) return out;
        p += 4;
        const auto* b = reinterpret_cast<const unsigned char*>(inbox.data());
        while (inbox.size() - p >= 2) {
            uint64_t len = b[p + 1] & 0x7F;
            size_t h = 2;
            if (len == 126) { if (inbox.size() - p < 4) break; len = (b[p + 2] << 8) | b[p + 3]; h = 4; }
            else if (len == 127) { if (inbox.size() - p < 10) break; len = 0; for (int i = 0; i < 8; ++i) len = (len << 8) | b[p + 2 + i]; h = 10; }
            if (inbox.size() - p < h + len) break;
            out.push_back({b[p] & 0xF, (b[p] & 0x80) != 0, (b[p + 1] & 0x80) != 0, inbox.substr(p + h, len)});
            p += h + len;
        }
        return out;
    }
    // The status in the Close frame: 0 = no Close arrived, 1005 = without one
    int closeStatus() {
        for (auto& f : frames()) if (f.opcode == 0x8) {
            if (f.payload.size() < 2) return 1005;
            return ((unsigned char)f.payload[0] << 8) | (unsigned char)f.payload[1];
        }
        return 0;
    }
};

void checkServerWithClient() {
    Server server;
    ServerRecorder rec(server);
    check("server: start", startLocal(server) && server.isRunning() && server.getPort() > 0);
    check("server: second start() is refused", !server.start(0));

    Client client;
    Recorder crec;
    crec.attach(client);
    client.connect("ws://127.0.0.1:" + to_string(server.getPort()) + "/room/1?name=foo");
    check("server: real client opens", waitFor([&] { return crec.count("open") == 1 && rec.openCount() == 1; }));
    {
        lock_guard<mutex> l(rec.m);
        check("server: onOpen has path, host and no origin", !rec.opens.empty() && rec.opens[0].path == "/room/1?name=foo" &&
              rec.opens[0].host == "127.0.0.1" && rec.opens[0].port > 0 && rec.opens[0].origin.empty());
    }
    const int id = rec.lastId();
    check("server: getClientIds", server.getClientIds() == vector<int>{id} && server.getClientCount() == 1);

    client.send(string("こんにちは"));
    check("server: text from client", waitFor([&] { return rec.messageCount() == 1; }) &&
          rec.lastMessage().message == "こんにちは" && !rec.lastMessage().isBinary && rec.lastMessage().clientId == id);
    const vector<char> bytes = {0, 1, (char)0xFF, 0, 'x'};
    client.send(bytes);
    check("server: vector<char> from client arrives as binary", waitFor([&] { return rec.messageCount() == 2; }) &&
          rec.lastMessage().isBinary && rec.lastMessage().data == bytes && rec.lastMessage().message.empty());
    client.send(string());
    check("server: empty text", waitFor([&] { return rec.messageCount() == 3; }) && !rec.lastMessage().isBinary && rec.lastMessage().data.empty());

    check("server: sendAsync text", (bool)server.sendAsync(id, string("hello")));
    check("server: sendAsync binary", (bool)server.sendAsync(id, bytes));
    check("server: both reach the client", waitFor([&] { return crec.count("message") == 2; }));
    {
        lock_guard<mutex> l(crec.m);
        check("server: text and binary keep their type", crec.messages.size() == 2 && crec.messages[0].message == "hello" &&
              !crec.messages[0].isBinary && crec.messages[1].isBinary && crec.messages[1].data == bytes);
    }

    // Every length form, both ways
    for (size_t size : {125u, 126u, 65535u, 65536u, 1024u * 1024u}) {
        const size_t before = rec.messageCount(), cbefore = crec.count("message");
        const string text(size, 'a');
        client.send(text);
        const bool up = waitFor([&] { return rec.messageCount() == before + 1; }) && rec.lastMessage().message == text;
        server.sendAsync(id, text);
        bool down = waitFor([&] { return crec.count("message") == cbefore + 1; });
        { lock_guard<mutex> l(crec.m); down = down && crec.messages.back().message == text; }
        check("server: " + to_string(size) + " bytes both ways", up && down);
    }

    const size_t before = crec.count("message");
    for (int i = 0; i < 1000; ++i) server.sendAsync(id, to_string(i));
    bool ordered = waitFor([&] { return crec.count("message") == before + 1000; });
    { lock_guard<mutex> l(crec.m); for (int i = 0; ordered && i < 1000; ++i) ordered = crec.messages[before + i].message == to_string(i); }
    check("server: 1000 messages arrive in order", ordered);

    server.disconnectClient(id, 4001, "bye");
    check("server: disconnectClient reaches the client", waitFor([&] { return crec.count("close") == 1; }));
    check("server: sends after disconnectClient are refused", server.sendAsync(id, string("x")).error != SendError::None && server.getClientCount() == 0);
    check("server: onClose once", waitFor([&] { return rec.closeCount() == 1; }) && rec.lastClose().clientId == id);
    check("server: unknown client", server.sendAsync(9999, string("x")).error == SendError::ClientNotFound);
    server.stop();
    check("server: no error, one close after stop()", rec.errorCount() == 0 && rec.closeCount() == 1 && !server.isRunning());
}

void checkServerHandshake() {
    auto digest = tcx::websocket::detail::sha1::calculate(string(kSampleKey) + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11");
    check("handshake: RFC 6455 sample accept key", toBase64(digest) == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");

    Server server;
    ServerRecorder rec(server);
    if (!startLocal(server)) { check("handshake: start", false); return; }
    {
        RawClient c;
        check("handshake: 101", c.open(server));
        check("handshake: Sec-WebSocket-Accept", c.head().find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n") != string::npos);
    }
    waitFor([&] { return rec.closeCount() == 1; });

    auto without = [](string text, const string& a, const string& b) { auto p = text.find(a); if (p != string::npos) text.replace(p, a.size(), b); return text; };
    const string good = handshake();
    const struct { const char* name; string request; const char* status; } cases[] = {
        {"plain HTTP GET", "GET / HTTP/1.1\r\nHost: x\r\n\r\n", "426"},
        {"POST", "POST / HTTP/1.1\r\nHost: x\r\n\r\n", "405"},
        {"garbage", "hello\r\n\r\n", "405"},
        {"version 8", without(good, "Version: 13", "Version: 8"), "426"},
        {"no Upgrade token in Connection", without(good, "keep-alive, Upgrade", "keep-alive"), "426"},
        {"no Host", without(good, "Host: 127.0.0.1\r\n", ""), "400"},
        {"short key", without(good, kSampleKey, "abcd"), "400"},
        {"key with a bad character", without(good, kSampleKey, "dGhlIHNhbXBsZSBub25j!Q=="), "400"},
        {"two keys", without(good, "\r\n\r\n", "\r\nSec-WebSocket-Key: " + string(kSampleKey) + "\r\n\r\n"), "400"},
        {"folded header", without(good, "\r\n\r\n", "\r\nX-A: b\r\n c\r\n\r\n"), "400"},
        {"space before colon", without(good, "Host:", "Host :"), "400"},
        {"HTTP/1.0", without(good, "HTTP/1.1", "HTTP/1.0"), "400"},
        {"escape in the path", handshake("", "/a\x1b[2J"), "400"},
        {"tab in the path", handshake("", "/a\tb"), "400"},
        {"DEL in the path", handshake("", "/a\x7f"), "400"},
        {"17 KB header", handshake("X-Pad: " + string(17 * 1024, 'a') + "\r\n"), "431"},
        {"17 KB without an end", string("GET /") + string(17 * 1024, 'a'), "431"},
    };
    for (auto& t : cases) {
        RawClient c;
        c.connect(server);
        c.tcp.send(t.request);
        const bool closed = waitFor([&] { return c.isClosed(); });
        const string head = c.head();
        check(string("handshake: ") + t.name + " -> " + t.status, closed && head.rfind(string("HTTP/1.1 ") + t.status, 0) == 0);
        if (string(t.status) == "426") check(string("handshake: ") + t.name + ": names version 13", head.find("Sec-WebSocket-Version: 13\r\n") != string::npos);
    }
    check("handshake: refusals fire no event", rec.openCount() == 1 && rec.closeCount() == 1 && rec.errorCount() == 0);

    {
        RawClient c;
        c.connect(server);
        c.tcp.setNoDelay(true);
        for (char b : handshake() + clientFrame(0x81, "split")) { c.tcp.send(string(1, b)); this_thread::sleep_for(chrono::microseconds(200)); }
        check("handshake: one byte at a time", waitFor([&] { return rec.messageCount() == 1; }) && rec.lastMessage().message == "split");
    }
    {
        RawClient c;
        c.connect(server);
        c.tcp.send(handshake() + clientFrame(0x81, "a") + clientFrame(0x81, "b"));
        check("handshake: frames in the same packet", waitFor([&] { return rec.messageCount() == 3; }) && rec.lastMessage().message == "b");
    }

    server.setAllowedOrigins({"https://Example.com"});
    auto origin = [&](const string& value) {
        RawClient c;
        c.connect(server);
        c.tcp.send(handshake(value.empty() ? "" : "Origin: " + value + "\r\n"));
        waitFor([&] { return !c.head().empty(); });
        return c.head().substr(9, 3);
    };
    check("origin: listed", origin("https://example.com") == "101");
    check("origin: other", origin("https://evil.example") == "403");
    check("origin: listed as a prefix only", origin("https://example.com.evil.example") == "403");
    check("origin: null", origin("null") == "403");
    check("origin: none (native client)", origin("") == "101");

    server.setHandshakeTimeout(0.3f);
    RawClient silent;
    silent.connect(server);
    silent.tcp.send(string("GET / HTTP/1.1\r\n"));
    const size_t opens = rec.openCount();
    this_thread::sleep_for(chrono::milliseconds(50));
    check("handshake: unfinished one is not a client", server.sendAsync(9999, string("x")).error == SendError::ClientNotFound);
    check("handshake: timeout disconnects", pumpUntil([&] { return silent.isClosed(); }, 3000) && rec.openCount() == opens);
}

void checkServerFrames() {
    Server server;
    server.setMaxMessageSize(1000);
    ServerRecorder rec(server);
    if (!startLocal(server)) { check("frames: start", false); return; }
    {
        RawClient c;
        c.open(server);
        c.tcp.send(clientFrame(0x01, "Hel") + clientFrame(0x89, "ping") + clientFrame(0x00, "lo, ") + clientFrame(0x80, "world"));
        check("frames: fragments become one message", waitFor([&] { return rec.messageCount() == 1; }) && rec.lastMessage().message == "Hello, world" && !rec.lastMessage().isBinary);
        check("frames: Ping is answered, unmasked", waitFor([&] { auto f = c.frames(); return f.size() == 1 && f[0].opcode == 0xA && f[0].payload == "ping" && !f[0].masked; }));
        c.tcp.send(clientFrame(0x02, "ab") + clientFrame(0x80, "c") + clientFrame(0x82, string(1000, 'z')) + clientFrame(0x8A, ""));
        check("frames: binary, and a message of exactly the limit", waitFor([&] { return rec.messageCount() == 3; }) && rec.lastMessage().isBinary && rec.lastMessage().data.size() == 1000);
        // A character split between fragments is fine
        c.tcp.send(clientFrame(0x01, "\xE6\x97") + clientFrame(0x80, "\xA5"));
        check("frames: UTF-8 split between fragments", waitFor([&] { return rec.messageCount() == 4; }) && rec.lastMessage().message == "日");
        c.tcp.send(clientFrame(0x88, closePayload(4000, "done")));
        check("frames: client Close is echoed", waitFor([&] { return c.isClosed(); }) && c.closeStatus() == 4000);
        check("frames: onClose has code and reason", waitFor([&] { return rec.closeCount() == 1; }) && rec.lastClose().code == 4000 && rec.lastClose().reason == "done" && rec.lastClose().wasClean);
    }
    {
        RawClient c;
        c.open(server);
        c.tcp.send(clientFrame(0x88, ""));
        check("frames: Close without a code -> 1005", waitFor([&] { return rec.closeCount() == 2; }) && rec.lastClose().code == 1005 && rec.lastClose().wasClean &&
              waitFor([&] { return c.closeStatus() == 1005; }));
    }
    {
        RawClient c;
        c.open(server);
        c.tcp.disconnect();
        check("frames: lost connection -> 1006", waitFor([&] { return rec.closeCount() == 3; }) && rec.lastClose().code == 1006 && !rec.lastClose().wasClean);
    }

    string badOpcode = clientFrame(0x83, "x");
    vector<char> huge = header64(0x82, 1ull << 62), negative = header64(0x82, 1ull << 63);
    auto mask = [](vector<char> v) { v[1] = (char)(v[1] | 0x80); return string(v.begin(), v.end()) + "abcd"; };
    const struct { const char* name; string bytes; int code; } cases[] = {
        {"unmasked frame", clientFrame(0x81, "x", false), 1002},
        {"RSV1", clientFrame(0xC1, "x"), 1002},
        {"reserved opcode", badOpcode, 1002},
        {"reserved control opcode", clientFrame(0x8B, ""), 1002},
        {"fragmented Ping", clientFrame(0x09, "x"), 1002},
        {"126-byte Ping", clientFrame(0x89, string(126, 'x')), 1002},
        {"continuation alone", clientFrame(0x80, "x"), 1002},
        {"text inside a fragmented message", clientFrame(0x01, "a") + clientFrame(0x81, "b"), 1002},
        {"length with the top bit set", mask(negative), 1002},
        {"1 byte with a 16-bit length", string("\x81\xFE\x00\x01", 4) + "abcdx", 1002},
        {"125 bytes with a 16-bit length", string("\x82\xFE\x00\x7D", 4) + "abcd" + string(125, 'x'), 1002},
        {"126 bytes with a 64-bit length", string("\x82\xFF\0\0\0\0\0\0\0\x7E", 10) + "abcd" + string(126, 'x'), 1002},
        {"length over the limit", mask(huge), 1009},
        {"1001 bytes", clientFrame(0x82, string(1001, 'x')), 1009},
        {"fragments over the limit", clientFrame(0x02, string(600, 'x')) + clientFrame(0x80, string(600, 'x')), 1009},
        {"invalid UTF-8", clientFrame(0x81, "\xC0\x80"), 1007},
        {"UTF-8 surrogate", clientFrame(0x81, "\xED\xA0\x80"), 1007},
        {"UTF-8 cut short", clientFrame(0x81, "\xE6\x97"), 1007},
        {"UTF-8 above U+10FFFF", clientFrame(0x81, "\xF4\x90\x80\x80"), 1007},
        {"1-byte Close", clientFrame(0x88, "x"), 1002},
        {"Close with 1005", clientFrame(0x88, closePayload(1005)), 1002},
        {"Close with an invalid UTF-8 reason", clientFrame(0x88, closePayload(1000, "\xFF")), 1007},
    };
    for (auto& t : cases) {
        const size_t closes = rec.closeCount(), errors = rec.errorCount(), messages = rec.messageCount();
        RawClient c;
        c.open(server);
        // What follows a violation is ignored
        c.tcp.send(t.bytes + clientFrame(0x81, "after"));
        const bool ok = waitFor([&] { return c.closeStatus() != 0 && rec.closeCount() == closes + 1; });
        check(string("violation: ") + t.name + " -> " + to_string(t.code), ok && c.closeStatus() == t.code && rec.lastClose().code == t.code &&
              !rec.lastClose().wasClean && rec.errorCount() == errors + 1 && rec.messageCount() == messages);
    }
    {
        RawClient c;
        c.open(server);
        c.tcp.send(clientFrame(0x81, "x", false));
        waitFor([&] { return c.closeStatus() != 0; });
        check("violation: a client that stays is cut", pumpUntil([&] { return c.isClosed(); }, 3000));
    }
}

// The client sends Close while its own messages wait in a full queue
void checkServerFullQueue() {
    Server server;
    server.setSendAsyncBufferSize(1024);
    ServerRecorder rec(server);
    if (!startLocal(server)) { check("full queue: start", false); return; }
    RawClient c;
    c.open(server);
    c.stalled = true;
    const int id = rec.lastId();
    // The OS takes some of it before it stalls, Windows a whole send at a time:
    // the queue counts as full once it stays so.
    const vector<char> big(4 * 1024 * 1024);
    auto accepted = chrono::steady_clock::now();
    const auto giveUp = accepted + chrono::seconds(10);
    for (auto now = accepted; now < giveUp && now - accepted < chrono::milliseconds(300); now = chrono::steady_clock::now()) {
        if (server.sendAsync(id, big)) accepted = now;
        else this_thread::sleep_for(chrono::milliseconds(5));
    }
    check("full queue: reached", server.sendAsync(id, string("x")).error == SendError::QueueFull);
    c.tcp.send(clientFrame(0x88, closePayload(1000)));
    check("full queue: a Close that could not be answered is not clean", waitFor([&] { return rec.closeCount() == 1; }) &&
          rec.lastClose().code == 1000 && !rec.lastClose().wasClean);
    c.stalled = false;
    check("full queue: the connection still ends", waitFor([&] { return c.isClosed(); }) && c.closeStatus() == 0);
}

void checkServerDeadlines() {
    Server server;
    server.setPingInterval(0.2f);
    ServerRecorder rec(server);
    if (!startLocal(server)) { check("deadlines: start", false); return; }
    Client alive;
    Recorder crec;
    crec.attach(alive);
    alive.connect("ws://127.0.0.1:" + to_string(server.getPort()) + "/");
    waitFor([&] { return rec.openCount() == 1; });
    RawClient silent;
    silent.open(server);
    check("ping: a client that never answers is dropped with 1006", pumpUntil([&] { return silent.isClosed(); }, 3000) &&
          waitFor([&] { return rec.closeCount() == 1; }) && rec.lastClose().code == 1006);
    bool pinged = false;
    for (auto& f : silent.frames()) pinged |= f.opcode == 0x9;
    check("ping: it was pinged", pinged);
    const auto until = chrono::steady_clock::now() + chrono::milliseconds(1000);
    pumpUntil([&] { return chrono::steady_clock::now() > until; }, 1500);
    check("ping: a client that answers stays", rec.closeCount() == 1 && server.getClientCount() == 1 && alive.isConnected());

    server.setPingInterval(0);
    RawClient stubborn;
    stubborn.open(server);
    const int id = rec.lastId();
    server.disconnectClient(id, 1000, string(200, 'a') + "日");
    check("close: reason is cut to 123 bytes", waitFor([&] { auto f = stubborn.frames(); return !f.empty() && f.back().opcode == 0x8 && f.back().payload.size() == 125; }));
    const auto start = chrono::steady_clock::now();
    const bool cut = pumpUntil([&] { return stubborn.isClosed(); }, 8000);
    const double waited = chrono::duration<double>(chrono::steady_clock::now() - start).count();
    check("close: no answer -> cut after about 5 s, 1006", cut && waited > 4 && waited < 7 && waitFor([&] { return rec.closeCount() == 2; }) && rec.lastClose().code == 1006);
}

void checkServerStop() {
    Server server;
    ServerRecorder rec(server);
    if (!startLocal(server)) { check("stop: start", false); return; }
    const int port = server.getPort();
    Client a, b;
    Recorder ra, rb;
    ra.attach(a); rb.attach(b);
    a.connect("ws://127.0.0.1:" + to_string(port) + "/");
    b.connect("ws://127.0.0.1:" + to_string(port) + "/");
    waitFor([&] { return rec.openCount() == 2 && ra.count("open") == 1 && rb.count("open") == 1; });
    check("broadcast: returns 2", server.broadcastAsync(string("all")) == 2);
    check("broadcast: both receive it", waitFor([&] { return ra.count("message") == 1 && rb.count("message") == 1; }));
    RawClient raw;
    raw.open(server);
    waitFor([&] { return rec.openCount() == 3; });
    const auto start = chrono::steady_clock::now();
    server.stop();
    const double took = chrono::duration<double>(chrono::steady_clock::now() - start).count();
    check("stop: onClose for all three before it returns", rec.closeCount() == 3 && server.getClientCount() == 0);
    check("stop: client got Close 1001", raw.closeStatus() == 1001);
    check("stop: does not hang on a silent client", took < 2.0);
    server.stop();
    check("stop: twice is harmless", rec.closeCount() == 3);

    check("stop: starts again", server.start(port));
    Client again;
    Recorder rc;
    rc.attach(again);
    again.connect("ws://127.0.0.1:" + to_string(port) + "/");
    check("stop: clients connect again", waitFor([&] { return rc.count("open") == 1 && rec.openCount() == 4; }));
}

// disconnectClient(), stop() and the destructor, called from onMessage on the
// client's own receive thread
void checkServerFromListener() {
    {
        Server server;
        ServerRecorder rec(server);
        atomic<bool> closedInside{false};
        EventListener l = server.onMessage.listen([&](ServerMessageEventArgs& e) {
            server.disconnectClient(e.clientId, 4002, "kick");
            this_thread::sleep_for(chrono::milliseconds(50));
            closedInside = rec.closeCount() > 0;
        });
        startLocal(server);
        RawClient c;
        c.open(server);
        c.tcp.send(clientFrame(0x81, "1") + clientFrame(0x81, "2") + clientFrame(0x88, closePayload(4002)));
        check("listener: disconnectClient() of its own client", waitFor([&] { return rec.closeCount() == 1; }) && c.closeStatus() == 4002 && rec.lastClose().wasClean);
        check("listener: no message after it, onClose after the listener", rec.messageCount() == 1 && !closedInside);
    }
    {
        Server server;
        ServerRecorder rec(server);
        atomic<int> closesInside{-1};
        EventListener l = server.onMessage.listen([&](ServerMessageEventArgs&) {
            server.stop();
            lock_guard<mutex> lock(rec.m);
            int own = 0;
            for (auto& e : rec.closes) own += e.clientId == rec.messages[0].clientId;
            closesInside = own;
        });
        startLocal(server);
        RawClient c, other;
        c.open(server);
        other.open(server);
        waitFor([&] { return rec.openCount() == 2; });
        c.tcp.send(clientFrame(0x81, "stop"));
        check("listener: stop() closes every client once", waitFor([&] { return rec.closeCount() == 2 && closesInside >= 0; }) && !server.isRunning());
        check("listener: its own onClose comes after it returns", closesInside == 0);
        l.disconnect();
        check("listener: start() afterwards", startLocal(server));
        RawClient next;
        check("listener: and it accepts clients", next.open(server));
    }
    {
        auto server = make_unique<Server>();
        atomic<bool> destroyed{false};
        atomic<int> closes{0};
        EventListener c1 = server->onClose.listen([&](ServerCloseEventArgs&) { ++closes; });
        EventListener l = server->onMessage.listen([&](ServerMessageEventArgs&) { server.reset(); destroyed = true; });
        startLocal(*server);
        RawClient c;
        c.open(*server);
        c.tcp.send(clientFrame(0x81, "1") + clientFrame(0x81, "2"));
        check("listener: destroying the server", waitFor([&] { return destroyed && c.isClosed(); }) && closes == 0);
    }
    {
        Server server;
        startLocal(server);
        atomic<int> mainMessages{0};
        atomic<bool> onMain{true};
        const auto self = this_thread::get_id();
        EventListener l = server.onMessage.listen([&](ServerMessageEventArgs& e) { onMain = onMain && this_thread::get_id() == self; mainMessages += e.message == "m"; }, Deliver::Main);
        RawClient c;
        c.open(server);
        c.tcp.send(clientFrame(0x81, "m"));
        this_thread::sleep_for(chrono::milliseconds(50));
        const bool notYet = mainMessages == 0;
        tc::internal::drainMainThreadQueue();
        check("listener: Deliver::Main", notYet && mainMessages == 1 && onMain);
    }
}

// Clients come and go while three threads broadcast and disconnect
void checkServerStress() {
    Server server;
    startLocal(server, 100);
    mutex m;
    map<int, vector<char>> seen;  // o, m, c per client
    auto note = [&](int id, char what) { lock_guard<mutex> l(m); seen[id].push_back(what); };
    EventListener a = server.onOpen.listen([&](ServerOpenEventArgs& e) { note(e.clientId, 'o'); });
    EventListener b = server.onMessage.listen([&](ServerMessageEventArgs& e) { note(e.clientId, 'm'); server.sendAsync(e.clientId, e.message); });
    EventListener c = server.onClose.listen([&](ServerCloseEventArgs& e) { note(e.clientId, 'c'); });
    atomic<bool> run{true};
    vector<thread> threads;
    for (int t = 0; t < 2; ++t) threads.emplace_back([&] { while (run) { server.broadcastAsync(string(300, 'b')); this_thread::sleep_for(chrono::microseconds(200)); } });
    threads.emplace_back([&] { int n = 0; while (run) { for (int id : server.getClientIds()) if (++n % 7 == 0) server.disconnectClient(id, 1000); this_thread::sleep_for(chrono::milliseconds(3)); } });
    for (int t = 0; t < 4; ++t) threads.emplace_back([&, t] {
        for (int i = 0; i < 40; ++i) {
            RawClient raw;
            if (!raw.connect(server)) continue;
            raw.tcp.send(handshake());
            for (int k = 0; k < 5; ++k) raw.tcp.send(clientFrame(0x81, "hey"));
            if ((i + t) % 3 == 0) raw.tcp.send(clientFrame(0x88, closePayload(1000)));
            this_thread::sleep_for(chrono::milliseconds(i % 5));
        }
    });
    for (int i = 0; i < 100; ++i) { events().update.notify(); this_thread::sleep_for(chrono::milliseconds(3)); }
    for (size_t i = 3; i < threads.size(); ++i) threads[i].join();
    server.stop();
    run = false;
    for (size_t i = 0; i < 3; ++i) threads[i].join();
    lock_guard<mutex> l(m);
    bool ok = seen.size() > 50;
    for (auto& [id, s] : seen) {
        ok = ok && s.front() == 'o' && s.back() == 'c' && count(s.begin(), s.end(), 'o') == 1 && count(s.begin(), s.end(), 'c') == 1;
    }
    check("stress: " + to_string(seen.size()) + " clients, each open ... close once", ok);
}

void runServerTests() {
    checkServerWithClient();
    checkServerHandshake();
    checkServerFrames();
    checkServerFullQueue();
    checkServerDeadlines();
    checkServerStop();
    checkServerFromListener();
    checkServerStress();
}

// Manual check with a browser: echoes on 127.0.0.1:<port> for 60 seconds.
// The text "close" makes the server close with 4001.
int runEchoServer(int port) {
    tcCoreTest::WindowFixture loopWindow;
    Server server;
    server.setBindAddress("127.0.0.1");
    server.setPingInterval(1);
    ServerRecorder rec(server);
    EventListener l = server.onMessage.listen([&](ServerMessageEventArgs& e) {
        if (e.isBinary) server.sendAsync(e.clientId, e.data);
        else if (e.message == "close") server.disconnectClient(e.clientId, 4001, "さようなら");
        else server.sendAsync(e.clientId, e.message);
    });
    if (!server.start(port)) return 1;
    size_t shown = 0;
    pumpUntil([&] {
        lock_guard<mutex> lock(rec.m);
        for (; shown < rec.events.size(); ++shown) { printf("%s\n", rec.events[shown].c_str()); fflush(stdout); }
        return false;
    }, 60000);
    for (auto& o : rec.opens) printf("origin %s path %s\n", o.origin.c_str(), o.path.c_str());
    for (auto& c : rec.closes) printf("close code %d clean %d reason %s\n", c.code, c.wasClean, c.reason.c_str());
    return 0;
}

} // namespace

#endif // __EMSCRIPTEN__
