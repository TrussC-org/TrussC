// =============================================================================
// core/tests/mcpHttpGuard — behavioral regression test for the MCP HTTP
// server's browser-facing checks (#238).
//
// Headless, console, exit code = pass/fail (build_all.py runs it in CI).
//
// Guards the invariant: a web page in the user's browser cannot drive the
// loopback MCP server. It can SEND requests without CORS, so the server itself
// must refuse them:
// - a Host that is not localhost / 127.0.0.1 / [::1] (DNS rebinding) -> 403
// - an Origin other than the server's own (another localhost port too) -> 403
// - a POST whose Content-Type is not application/json                  -> 415
// Native MCP clients (no Origin, JSON body, localhost Host) keep working.
//
// The server runs with a token, so /mcp also needs "Authorization: Bearer
// <token>": a missing, shorter, longer or different token -> 401. The token
// comparison helper (mcp::internal::constantTimeEquals) is also checked directly.
//
// The main thread pumps mcp::processHttpQueue() the way the frame loop does;
// the requests run on a worker with a deadline.
//
// Also guards the port line (#311, #414): once the server has bound its port it
// logs "[MCP] HTTP server listening on http://HOST:PORT/mcp" through the
// Logger at Notice, exactly once, with the actual (here OS-assigned) port, so
// the line reaches onLog listeners, stdout and the log file, with no raw
// stderr copy. A Warning console level hides it only on the console.
//
// Also checks that the MCP server reports a port that is already in use: on a
// fixed port another server listens on, it fails to bind, logs exactly one
// "Failed to bind" error, and the other server keeps answering.
//
// Also checks the default host: mcp::startHttpServer() with no host argument
// listens on 127.0.0.1 (the port line names it, and a client connecting to
// 127.0.0.1 gets an answer), the same on every OS.
// =============================================================================

#include <TrussC.h>
#ifndef __EMSCRIPTEN__
#include "impl/httplib.h"
static_assert(CPPHTTPLIB_LISTEN_BACKLOG == 128);
#endif
#include "../../common/tcCoreTest.h"
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

using namespace std;
using namespace tc;

namespace {

static int g_fail = 0;
static void check(const string& name, bool ok, const string& detail = "") {
    printf("%-64s %s%s\n", name.c_str(), ok ? "PASS" : "FAIL",
           ok || detail.empty() ? "" : ("  -- " + detail).c_str());
    fflush(stdout);
    if (!ok) ++g_fail;
}

// Compare both exposure lines with the actual tools/list reply, including order.
static void checkExposureLog(const LogEventArgs& e) {
    if (e.message.find("[MCP] ToolLevel ") != 0) return;
    const auto tools = json::parse(mcp::internal::Server::instance().processMessage(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"))["result"]["tools"];
    const string prefix = string("[MCP] ToolLevel ") +
        mcp::internal::toolLevelName(mcp::getToolLevel()) + ": ";
    string names;
    for (const auto& tool : tools) {
        if (!names.empty()) names += ", ";
        names += tool["name"].get<string>();
    }
    check("exposure level is Notice or Verbose",
          e.level == LogLevel::Notice || e.level == LogLevel::Verbose);
    check("exposure line matches tools/list",
          e.message == prefix + (e.level == LogLevel::Notice
              ? to_string(tools.size()) + " tools" : names));
}

// Exercise actual worker occupancy after complete HTTP requests, not just open sockets.
static void testKeepAliveWorkers(int port) {
    check("keep-alive test uses eight default workers", mcp::getAdmissionLimits().workers == 8);
    for (const int idleCount : {7, 8}) {
        vector<unique_ptr<httplib::Client>> idle;
        bool ready = true;
        for (int i = 0; i < idleCount; ++i) {
            auto client = make_unique<httplib::Client>("127.0.0.1", port);
            client->set_connection_timeout(2);
            client->set_read_timeout(2);
            client->set_keep_alive(true);
            const auto response = client->Get("/");
            ready = ready && response && response->status == 200 && client->is_socket_open();
            idle.push_back(std::move(client));
        }
        // Refresh every connection so all workers start with a fresh idle wait.
        for (const auto& client : idle) {
            const auto response = client->Get("/");
            ready = ready && response && response->status == 200;
        }
        check(to_string(idleCount) + " idle keep-alive connections established", ready &&
              mcp::internal::admittedConnections() == static_cast<size_t>(idleCount));
        httplib::Client next("127.0.0.1", port);
        next.set_connection_timeout(2);
        // Bound (test completion): allow CI scheduling slack, but distinguish a spare
        // worker (<750 ms) from expiry of a full pool (<1500 ms, formerly 5 s).
        const int budgetMs = idleCount == 7 ? 750 : 1500;
        next.set_read_timeout(budgetMs / 1000, (budgetMs % 1000) * 1000);
        const auto start = chrono::steady_clock::now();
        const auto response = next.Get("/");
        const auto elapsed = chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - start);
        check(to_string(idleCount) + " idle connections -> new request within " + to_string(budgetMs) + " ms",
              response && response->status == 200 && elapsed < chrono::milliseconds(budgetMs),
              to_string(elapsed.count()) + " ms");
        printf("keep-alive %d idle: %lld ms\n", idleCount, static_cast<long long>(elapsed.count()));
        idle.clear();
        const auto deadline = chrono::steady_clock::now() + chrono::seconds(3);
        while (mcp::internal::admittedConnections() && chrono::steady_clock::now() < deadline)
            this_thread::sleep_for(chrono::milliseconds(1));
        check("idle clients release admission", mcp::internal::admittedConnections() == 0);
    }
    httplib::Client persistent("127.0.0.1", port);
    persistent.set_keep_alive(true);
    persistent.set_read_timeout(2);
    const auto first = persistent.Get("/");
    string address;
    int originalPort = 0;
    if (persistent.is_socket_open())
        httplib::detail::get_local_ip_and_port(persistent.socket(), address, originalPort);
    bool reused = first && first->status == 200 && originalPort > 0;
    for (int i = 0; i < 4; ++i) {
        this_thread::sleep_for(chrono::milliseconds(100));
        const auto response = persistent.Get("/");
        int currentPort = 0;
        if (persistent.is_socket_open())
            httplib::detail::get_local_ip_and_port(persistent.socket(), address, currentPort);
        reused = reused && response && response->status == 200 && currentPort == originalPort;
    }
    check("polling within one second reuses the same TCP connection", reused);
}

// Large replies take httplib's separate header/body writes on an already-used socket.
static void testKeepAliveLargeReplies(int port, const string& token, int kib) {
    httplib::Client client("127.0.0.1", port);
    // Isolate server reply latency from the client's own separate request header/body writes.
    client.set_tcp_nodelay(true);
    client.set_keep_alive(true);
    client.set_connection_timeout(2);
    client.set_read_timeout(2);
    client.set_bearer_token_auth(token);
    const string request = json{{"jsonrpc", "2.0"}, {"id", 1}, {"method", "tools/call"},
        {"params", {{"name", "keep_alive_large_reply_" + to_string(kib)}, {"arguments", json::object()}}}}.dump();
    const auto warmup = client.Post("/mcp", request, "application/json");
    string address;
    int originalPort = 0;
    const auto originalSocket = client.socket();
    if (client.is_socket_open())
        httplib::detail::get_local_ip_and_port(originalSocket, address, originalPort);
    const string text(kib * 1024, 'x');
    auto complete = [&](const httplib::Result& response) {
        return response && response->status == 200 && response->body.size() > 16 * 1024 &&
            response->body.find(text) != string::npos;
    };
    bool valid = complete(warmup) && originalSocket != INVALID_SOCKET && originalPort > 0;
    const auto start = chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) {
#ifdef __linux__
        // Request delayed ACKs instead of relying on Linux loopback quick-ACK heuristics.
        const bool delayedAck = httplib::set_socket_opt(client.socket(), IPPROTO_TCP, TCP_QUICKACK, 0);
        valid = delayedAck && valid;
#endif
        const auto response = client.Post("/mcp", request, "application/json");
        int currentPort = 0;
        if (client.is_socket_open())
            httplib::detail::get_local_ip_and_port(client.socket(), address, currentPort);
        valid = complete(response) && client.socket() == originalSocket &&
            currentPort == originalPort && valid;
    }
    const auto elapsed = chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - start);
    printf("keep-alive 20 sequential %d KiB replies: %lld ms\n", kib, static_cast<long long>(elapsed.count()));
    check("20 complete large replies reuse one TCP connection", valid);
    // Bound (test completion): CI slack over normal loopback work, below 20 delayed ACKs of 20–40 ms.
    check("20 large keep-alive replies finish within 400 ms", elapsed < chrono::milliseconds(400),
          to_string(elapsed.count()) + " ms");
}

// Check numeric peer families through the production socket path. IPv6 may be
// disabled by the host; the IPv4 pool checks above remain required everywhere.
static void testLoopbackPeerTimeouts() {
    for (const string host : {"127.0.0.1", "::1", "::ffff:127.0.0.1"}) {
        mcp::startHttpServer(0, host, "loopback-timeout-test");
        if (!mcp::internal::getHttpServer()) {
            if (host == "127.0.0.1") check("IPv4 loopback listener starts", false);
            else printf("SKIP loopback timeout for %s: listener unavailable\n", host.c_str());
            continue;
        }
        {
            httplib::Client client(host, mcp::getHttpPort());
            client.set_keep_alive(true);
            client.set_read_timeout(2);
#if defined(__linux__)
            // Exercise the whole 127/8 range, rather than only 127.0.0.1.
            // Only Linux routes all of 127/8 by default; macOS configures 127.0.0.1 alone.
            if (host == "127.0.0.1") client.set_interface("127.0.0.2");
#endif
            const auto response = client.Get("/");
            const auto sock = client.socket();
            check(host + " loopback connection established", response && response->status == 200 && sock != INVALID_SOCKET);
            if (response && sock != INVALID_SOCKET) {
                // Bound (test completion): EOF must arrive after the 1 s idle expiry,
                // with scheduling slack, rather than the configured 5 s timeout.
                const int readable = httplib::detail::select_read(sock, 1, 500000);
                char byte = 0;
                check(host + " idle loopback socket closes within 1.5 s",
                      readable > 0 && recv(sock, &byte, 1, 0) == 0);
            }
        }
        mcp::stopHttpServer();
    }
}

// A port that is already in use. The first server listens on a port the OS
// picked; mcp::startHttpServer() on that same port must fail to bind and log
// exactly one "Failed to bind" error, and the first server must keep
// answering every request. Both use 127.0.0.1.
static void testPortInUse() {
    httplib::Server first;
    first.Get("/", [](const httplib::Request&, httplib::Response& res) {
        res.set_content("first", "text/plain");
    });
    const int fixedPort = first.bind_to_any_port("127.0.0.1");
    check("first server bound to a port", fixedPort > 0);
    if (fixedPort <= 0) return;
    thread firstThread([&] { first.listen_after_bind(); });
    first.wait_until_ready();

    atomic<int> bindErrors{0};
    EventListener listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level == LogLevel::Error && e.message.find("Failed to bind") != string::npos) {
            ++bindErrors;
        }
    });

    mcp::startHttpServer(fixedPort, "127.0.0.1");
    for (int i = 0; i < 300 && bindErrors.load() == 0; i++) {
        this_thread::sleep_for(chrono::milliseconds(10));
    }
    check("port in use -> exactly one \"Failed to bind\" error", bindErrors.load() == 1,
          to_string(bindErrors.load()) + " errors");

    httplib::Client cli("127.0.0.1", fixedPort);
    cli.set_connection_timeout(5);
    cli.set_read_timeout(10);
    const int requests = 20;
    int answeredByFirst = 0;
    for (int i = 0; i < requests; i++) {
        auto r = cli.Get("/");
        if (r && r->status == 200 && r->body == "first") ++answeredByFirst;
    }
    check("port in use -> first server answers every request", answeredByFirst == requests,
          to_string(answeredByFirst) + " of " + to_string(requests));

    listener.disconnect();
    mcp::stopHttpServer();
    first.stop();
    firstThread.join();
}

// The default host. Started with no arguments, the server picks a port, logs
// "[MCP] HTTP server listening on http://127.0.0.1:PORT/mcp" and answers a
// client that connects to the 127.0.0.1 address.
static void testDefaultHost() {
    mutex logMutex;
    string portLine;
    EventListener listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.message.find("HTTP server listening on") == string::npos) return;
        lock_guard<mutex> lock(logMutex);
        if (portLine.empty()) portLine = e.message;
    });

    mcp::startHttpServer();
    string line;
    for (int i = 0; i < 500 && line.empty(); i++) {
        this_thread::sleep_for(chrono::milliseconds(10));
        lock_guard<mutex> lock(logMutex);
        line = portLine;
    }
    listener.disconnect();

    const string prefix = "[MCP] HTTP server listening on http://127.0.0.1:";
    const string suffix = "/mcp";
    int port = 0;
    if (line.size() > prefix.size() + suffix.size() &&
        line.compare(0, prefix.size(), prefix) == 0 &&
        line.compare(line.size() - suffix.size(), suffix.size(), suffix) == 0) {
        port = atoi(line.substr(prefix.size(), line.size() - prefix.size() - suffix.size()).c_str());
    }
    check("default host -> port line names http://127.0.0.1:PORT/mcp", port > 0, line);
    check("default host -> port line has the bound port", port > 0 && port == mcp::getHttpPort(),
          to_string(port) + " vs " + to_string(mcp::getHttpPort()));

    if (port > 0) {
        httplib::Client cli("127.0.0.1", port);
        cli.set_connection_timeout(5);
        cli.set_read_timeout(10);
        auto r = cli.Get("/");
        check("default host -> answers on 127.0.0.1", r && r->status == 200,
              r ? to_string(r->status) : httplib::to_string(r.error()));
        check("default host -> answer is the MCP server info",
              r && r->body.find("TrussC MCP Server") != string::npos, r ? r->body : "");
    }

    mcp::stopHttpServer();
}

// Port discovery uses the Logger outputs, including a file when the console
// filters out Notice. Capture only synchronous startup, before making checks.
static void testPortLogOutputs() {
    const auto consoleLevel = getLogger().getConsoleLogLevel();
    const auto fileLevel = getLogger().getFileLogLevel();
    const fs::path logPath = fs::temp_directory_path() /
        ("trussc_mcpPortOutputs_" +
         to_string(chrono::steady_clock::now().time_since_epoch().count()) + ".log");
    setFileLogLevel(LogLevel::Notice);
    for (auto level : {LogLevel::Notice, LogLevel::Warning}) {
        check("port discovery log file opened", setLogFile(logPath).ok());
        setConsoleLogLevel(level);
        ostringstream capturedOut, capturedErr;
        auto* savedOut = cout.rdbuf(capturedOut.rdbuf());
        auto* savedErr = cerr.rdbuf(capturedErr.rdbuf());
        mcp::startHttpServer();
        cout.rdbuf(savedOut);
        cerr.rdbuf(savedErr);

        const int port = mcp::getHttpPort();
        check("port discovery server bound", port > 0);
        const string portLine = "[NOTICE] [MCP] HTTP server listening on http://127.0.0.1:" +
            to_string(port) + "/mcp\n";
        const auto output = capturedOut.str();
        const auto position = output.find(portLine);
        if (level == LogLevel::Notice) {
            check("stdout contains the Logger port Notice exactly once", position != string::npos &&
                  output.find(portLine, position + portLine.size()) == string::npos);
        } else {
            check("Warning console level hides the port Notice",
                  output.find("HTTP server listening on") == string::npos);
        }
        check("startup has no raw stderr port copy", capturedErr.str().empty(), capturedErr.str());
        mcp::stopHttpServer();
        closeLogFile();
        ifstream in(logPath);
        stringstream text;
        text << in.rdbuf();
        in.close();
        check("log file exposes the port at either console level", text.str().find(portLine) != string::npos);
        error_code ec;
        fs::remove(logPath, ec);
    }
    setConsoleLogLevel(consoleLevel);
    setFileLogLevel(fileLevel);
}

static const string kListTools = R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})";
static const string kToken = "test-token-0123456789abcdef";

static void testConcurrentCompleteRefusals(int port, const string& name,
                                           const string& request, int expectedStatus) {
    struct SocketGroup {
        vector<socket_t> sockets;
        ~SocketGroup() { for (const auto sock : sockets) httplib::detail::close_socket(sock); }
    } group;
    // Bound (test admission): 28 refusals plus the valid request fit MCP's default
    // 32 outstanding slots, independently of httplib's 128-entry listen backlog.
    constexpr int refusalCount = 28;
    for (int i = 0; i < refusalCount; ++i) {
        const auto sock = socket(AF_INET, SOCK_STREAM, 0);
        if (sock == INVALID_SOCKET) break;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(static_cast<uint16_t>(port));
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
            httplib::detail::close_socket(sock);
            break;
        }
        group.sockets.push_back(sock);
    }
    check(name + " opens refusal sockets", group.sockets.size() == refusalCount);
    if (group.sockets.size() != refusalCount) return;
    const auto start = chrono::steady_clock::now();
    bool sent = true;
    for (const auto sock : group.sockets) {
        httplib::detail::SocketStream stream(sock, 5, 0, 5, 0);
        sent = httplib::detail::write_data(stream, request.data(), request.size()) && sent;
    }
    check(name + " sends complete refusals", sent);
    const auto sentAt = chrono::steady_clock::now();
    httplib::Client valid("127.0.0.1", port);
    valid.set_connection_timeout(5);
    valid.set_read_timeout(5);
    auto connectedAt = sentAt;
    valid.set_header_writer([&](httplib::Stream& stream, httplib::Headers& headers) {
        connectedAt = chrono::steady_clock::now();
        return httplib::detail::write_headers(stream, headers);
    });
    const auto response = valid.Get("/");
    const auto finishedAt = chrono::steady_clock::now();
    const auto elapsed = chrono::duration_cast<chrono::milliseconds>(finishedAt - start).count();
    const int status = response ? response->status : -1;
    check(name + " concurrent GET -> 200", status == 200, to_string(status));
    // Bound (test latency): allow 1 s on slow CI, 750 ms below seven serialized 250 ms drains (1.75 s).
    check(name + " GET avoids serialized drains", elapsed < 1000, to_string(elapsed) + " ms");
    printf("concurrent refusals (%s): %lld ms including sends\n", name.c_str(), static_cast<long long>(elapsed));
    printf("refusal phases (%s): sends=%lld us connect=%lld us response=%lld us total=%lld us\n",
        name.c_str(),
        static_cast<long long>(chrono::duration_cast<chrono::microseconds>(sentAt - start).count()),
        static_cast<long long>(chrono::duration_cast<chrono::microseconds>(connectedAt - sentAt).count()),
        static_cast<long long>(chrono::duration_cast<chrono::microseconds>(finishedAt - connectedAt).count()),
        static_cast<long long>(chrono::duration_cast<chrono::microseconds>(finishedAt - start).count()));
    bool complete = true;
    for (const auto sock : group.sockets) {
        // No client FIN: retirement must use the completed request rather than the peer's send-side close.
        httplib::detail::SocketStream stream(sock, 5, 0, 5, 0);
        string reply;
        char buffer[4096];
        ssize_t n;
        while ((n = stream.read(buffer, sizeof(buffer))) > 0) reply.append(buffer, static_cast<size_t>(n));
        int refusalStatus = -1;
        std::sscanf(reply.c_str(), "HTTP/1.1 %d", &refusalStatus);
        complete = complete && refusalStatus == expectedStatus && n == 0;
    }
    check(name + " refusals reach EOF while peers stay open", complete);
}

static void testCompleteRefusals(int port) {
    const string headers = "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\n";
    testConcurrentCompleteRefusals(port, "zero body", headers +
        "Content-Type: text/plain\r\nContent-Length: 0\r\n\r\n", 415);
    testConcurrentCompleteRefusals(port, "no body", "GET / HTTP/1.1\r\nHost: other.example\r\n\r\n", 403);
    testConcurrentCompleteRefusals(port, "header refusal", "GET / HTTP/1.1\r\nHost: 127.0.0.1\r\nRange: bytes=invalid\r\n\r\n", 416);
    testConcurrentCompleteRefusals(port, "read-ahead body", headers +
        "Content-Type: text/plain\r\nContent-Length: " + to_string(kListTools.size()) + "\r\n\r\n" + kListTools, 415);
    testConcurrentCompleteRefusals(port, "body read", headers +
        "Content-Type: application/json\r\nContent-Length: " + to_string(kListTools.size()) + "\r\n\r\n" + kListTools, 401);
    testConcurrentCompleteRefusals(port, "drained body", headers +
        "Content-Type: text/plain\r\nContent-Length: 65536\r\n\r\n" + string(65536, 'x'), 415);
}

static void testIncompleteRefusal(int port) {
    const auto sock = socket(AF_INET, SOCK_STREAM, 0);
    check("incomplete refusal socket opens", sock != INVALID_SOCKET);
    if (sock == INVALID_SOCKET) return;
    struct SocketScope {
        socket_t sock;
        ~SocketScope() { httplib::detail::close_socket(sock); }
    } socketScope{sock};
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool connected = connect(sock, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0;
    check("incomplete refusal connects", connected);
    if (!connected) return;
    httplib::detail::SocketStream stream(sock, 5, 0, 5, 0);
    // Keep the sending side open with most of the declared body still missing.
    const string request = "POST /mcp HTTP/1.1\r\nHost: 127.0.0.1\r\nContent-Type: text/plain\r\n"
        "Content-Length: 524288\r\n\r\n" + string(65536, 'x');
    check("incomplete refusal sends partial body", httplib::detail::write_data(stream, request.data(), request.size()));
    string response;
    char buffer[4096];
    ssize_t received = 0;
    while ((received = stream.read(buffer, sizeof(buffer))) > 0)
        response.append(buffer, static_cast<size_t>(received));
    int status = -1;
    std::sscanf(response.c_str(), "HTTP/1.1 %d", &status);
    check("incomplete body -> 415 with graceful EOF", status == 415 && received == 0, to_string(status));
    const string body = json{{"error", "unsupported Content-Type 'text/plain': send application/json"}}.dump();
    const auto separator = response.find("\r\n\r\n");
    check("incomplete body gets the complete refusal", separator != string::npos &&
          response.substr(separator + 4) == body, response);
    // Bound (test completion): a stalled sender must release its worker without waiting for the rest of the body.
    const auto deadline = chrono::steady_clock::now() + chrono::seconds(5);
    while (mcp::internal::admittedConnections() != 0 && chrono::steady_clock::now() < deadline)
        this_thread::yield();
    check("incomplete sender releases admission while still open", mcp::internal::admittedConnections() == 0);
}


void setEnv(const char* key, const char* value) {
#ifdef _WIN32
    _putenv_s(key, value ? value : "");
#else
    if (value) setenv(key, value, 1);
    else unsetenv(key);
#endif
}

// Each opener gets a fresh process: initializeMcp() is host-once state.
int firstOpenerCase(const string& mode) {
    const string token = mode == "first-explicit" ? kToken : "";
    if (mode == "first-grant") mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
    else if (mode == "first-explicit") mcp::startHttpServer(0, "127.0.0.1", token);
    else {
        if (mode == "first-environment") setEnv("TRUSSC_MCP", "1");
        mcp::internal::initializeMcp();
    }
    const int port = mcp::getHttpPort();
    check("first opener binds a listener", port > 0);
    if (port <= 0) return 1;
    const string opener = mode == "first-grant" ? "the grant" :
        mode == "first-explicit" ? "startHttpServer()" :
        mode == "first-environment" ? "the environment" : "the dev build";
    const string expected = "[MCP] already listening on 127.0.0.1:" + to_string(port) +
        ", opened by " + opener +
        "; call startHttpServer(port, host, token) before setToolLevel() to choose the address";
    vector<pair<LogLevel, string>> logs;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        logs.emplace_back(e.level, e.message);
    });
    auto* server = mcp::internal::getHttpServer().get();
    auto* serverThread = mcp::internal::getHttpThread().get();
    const bool healthOnly = mcp::internal::healthOnly();
    const bool explicitStart = mcp::internal::explicitlyOpened();
    const auto level = mcp::getToolLevel();
    auto reject = [&](int requestedPort, const string& host, const string& requestedToken) {
        logs.clear();
        mcp::startHttpServer(requestedPort, host, requestedToken);
        check("different listener parameters log exactly one Error naming first opener",
              logs.size() == 1 && logs[0].first == LogLevel::Error && logs[0].second == expected);
        check("rejected start preserves listener, policy and authentication",
              mcp::getHttpPort() == port && mcp::internal::getHttpServer().get() == server &&
              mcp::internal::getHttpThread().get() == serverThread &&
              mcp::internal::mcpAuthToken() == token && mcp::internal::mcpLoopbackOnly() &&
              mcp::internal::healthOnly() == healthOnly &&
              mcp::internal::explicitlyOpened() == explicitStart && mcp::getToolLevel() == level);
    };
    reject(0, "localhost", token);
    reject(port == 65535 ? port - 1 : port + 1, "127.0.0.1", token);
    reject(0, "127.0.0.1", token + "different");

    // Verify actual HTTP replies and auth, including health-only filtering.
    auto reply = async(launch::async, [&] {
        httplib::Client client("127.0.0.1", port);
        client.set_connection_timeout(5);
        client.set_read_timeout(5);
        client.set_bearer_token_auth(token);
        return client.Post("/mcp", kListTools, "application/json");
    });
    while (reply.wait_for(chrono::milliseconds(0)) != future_status::ready) {
        mcp::processHttpQueue();
        this_thread::yield();
    }
    auto response = reply.get();
    check("original listener still serves HTTP with original token", response && response->status == 200);
    if (response && response->status == 200) {
        auto listed = json::parse(response->body)["result"]["tools"];
        check("rejected explicit start leaves health endpoint restricted", !healthOnly ||
              (listed.size() == 1 && listed[0]["name"] == "tc_get_health"));
    }
    // An accepted explicit opt-in may widen health-only exposure, as before.
    // Once opted in, identical calls and the actual assigned port are no-ops.
    mcp::startHttpServer(0, "127.0.0.1", token);
    logs.clear();
    mcp::startHttpServer(0, "127.0.0.1", token);
    mcp::startHttpServer(port, "127.0.0.1", token);
    check("matching starts produce no logs and do not restart",
          logs.empty() && mcp::internal::getHttpServer().get() == server &&
          mcp::getHttpPort() == port && mcp::internal::getHttpThread().get() == serverThread);
    // A successful repeat must not replace the original opener in diagnostics.
    logs.clear();
    mcp::startHttpServer(0, "localhost", token);
    check("matching explicit opt-in preserves original opener",
          logs.size() == 1 && logs[0].second == expected);
    listener.disconnect();
    mcp::stopHttpServer();
    return g_fail ? 1 : 0;
}

// POST one JSON-RPC request while pumping the queue like the frame loop.
json postMcp(const string& method, const json& params = json::object()) {
    auto result = async(launch::async, [=] {
        httplib::Client client("127.0.0.1", mcp::getHttpPort());
        client.set_connection_timeout(5);
        client.set_read_timeout(5);
        client.set_bearer_token_auth(mcp::internal::mcpAuthToken());
        return client.Post("/mcp", json{{"jsonrpc", "2.0"}, {"id", 1},
            {"method", method}, {"params", params}}.dump(), "application/json");
    });
    const auto deadline = chrono::steady_clock::now() + chrono::seconds(10);
    while (result.wait_for(chrono::milliseconds(0)) != future_status::ready &&
           chrono::steady_clock::now() < deadline) {
        mcp::processHttpQueue();
        this_thread::yield();
    }
    auto reply = result.get();
    check("native HTTP request succeeds", reply && reply->status == 200);
    return reply ? json::parse(reply->body) : json::object();
}

// The deprecated register*Tools() aliases keep the v0.7 rule until v1.0.0:
// they set the level but never open the server themselves. The environment,
// startHttpServer(), a dev build or a later setToolLevel() still open it.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#elif defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
int aliasCase(const string& mode) {
    const bool dev = mcp::internal::isDevBuild();
    const bool envAsk = mode == "alias-env" || mode == "alias-health";
    if (envAsk) setEnv("TRUSSC_MCP", "1");
    mcp::tool("public_probe", "").bind([]() -> json { return "public"; });
    mcp::tool("control_probe", "").level(mcp::ToolLevel::Control).bind([]() -> json { return "control"; });
    if (mode == "alias-health") {
        mcp::internal::initializeMcp();
        check("environment opens health only before the alias",
              mcp::getHttpPort() > 0 && mcp::internal::healthOnly() == !dev);
    }
    const int portBefore = mcp::getHttpPort();
    auto expected = mcp::ToolLevel::Control;
    if (mode == "alias-inspection") {
        mcp::registerInspectionTools();
        expected = dev ? mcp::ToolLevel::Control : mcp::ToolLevel::ReadOnly;
    } else if (mode == "alias-debugger") {
        mcp::registerDebuggerTools();
    } else {
        mcp::registerControlTools();
    }
    check("alias grants its level", mcp::getToolLevel() == expected);
    check("alias does not open or rebind the server", mcp::getHttpPort() == portBefore &&
          bool(mcp::internal::getHttpServer()) == (portBefore > 0));
    check("alias leaves no health-only restriction", !mcp::internal::healthOnly());
    if (mode == "alias-explicit") mcp::startHttpServer();
    mcp::internal::initializeMcp();
    const bool listening = dev || envAsk || mode == "alias-explicit";
    check("startup after alias follows environment/explicit/build", (mcp::getHttpPort() > 0) == listening);
    check("alias keeps an environment listener on its port", mode != "alias-health" ||
          mcp::getHttpPort() == portBefore);
    if (listening) {
        const auto tools = postMcp("tools/list")["result"]["tools"];
        auto has = [&](const string& name) {
            return any_of(tools.begin(), tools.end(), [&](const json& tool) { return tool["name"] == name; });
        };
        const bool control = expected == mcp::ToolLevel::Control;
        check("endpoint after alias is full, not health only",
              has("public_probe") && has("tc_get_status") && has("control_probe") == control);
        auto call = [&](const string& name) {
            return postMcp("tools/call", {{"name", name}, {"arguments", json::object()}});
        };
        check("endpoint after alias serves app tools", !call("public_probe")["result"].value("isError", false));
        check("endpoint after alias follows the alias level",
              call("control_probe")["result"].value("isError", false) == !control);
        mcp::stopHttpServer();
    } else {
        // A real grant still opens the server with no environment request.
        mcp::setToolLevel(mcp::ToolLevel::Control);
        check("setToolLevel(Control) still opens without the environment", mcp::getHttpPort() > 0);
        mcp::stopHttpServer();
    }
    return g_fail ? 1 : 0;
}
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

bool headlessGrantInSetup = false;
bool headlessSetupDone = false;
struct HeadlessMcpApp : App {
    future<vector<json>> replies;
    void setup() override {
        check("headless setup precedes automatic MCP startup", !mcp::internal::getHttpServer());
        if (headlessGrantInSetup) mcp::setToolLevel(mcp::ToolLevel::Control);
        mcp::tool("headless_public", "").bind([]() -> json { return "public"; });
        mcp::tool("headless_control", "").level(mcp::ToolLevel::Control)
            .bind([]() -> json { return "control"; });
        headlessSetupDone = true;
    }
    void update() override {
        const bool dev = mcp::internal::isDevBuild();
        const bool closed = mcp::internal::environmentClosesMcp();
        if (!replies.valid()) {
            check("headless startup listener follows environment/build", (mcp::getHttpPort() > 0) == !closed);
            if (closed || mcp::getHttpPort() <= 0) {
                exitApp();
                return;
            }
            check("headless endpoint uses loopback", mcp::internal::mcpLoopbackOnly());
            replies = async(launch::async, [] {
                httplib::Client client("127.0.0.1", mcp::getHttpPort());
                client.set_connection_timeout(5);
                client.set_read_timeout(5);
                vector<json> results;
                auto exchange = [&](const string& method, const json& params) {
                    const auto result = client.Post("/mcp", json{{"jsonrpc", "2.0"}, {"id", 1},
                        {"method", method}, {"params", params}}.dump(), "application/json");
                    results.push_back(result && result->status == 200
                        ? json::parse(result->body) : json::object());
                };
                exchange("tools/list", json::object());
                for (const char* name : {"tc_get_health", "headless_public", "headless_control"})
                    exchange("tools/call", {{"name", name}, {"arguments", json::object()}});
                return results;
            });
        }
        if (replies.wait_for(chrono::milliseconds(0)) == future_status::ready) {
            const auto results = replies.get();
            const bool full = dev || headlessGrantInSetup;
            const auto listed = results[0].value("result", json::object()).value("tools", json::array());
            check("headless loop services HTTP", !listed.empty());
            check("headless environment lists health only", full ||
                  (listed.size() == 1 && listed[0]["name"] == "tc_get_health"));
            auto has = [&](const string& name) {
                return any_of(listed.begin(), listed.end(), [&](const json& tool) { return tool["name"] == name; });
            };
            check("headless full endpoint exposes Public, ReadOnly and Control tools",
                  has("headless_public") == full && has("tc_get_status") == full &&
                  has("headless_control") == full && has("tc_mouse_click") == full);
            const auto healthResult = results[1].value("result", json::object());
            check("headless health call succeeds", healthResult.contains("content"));
            if (healthResult.contains("content")) {
                const auto health = json::parse(healthResult["content"][0]["text"].get<string>());
                check("headless health reports build and grant", health["buildKind"] == (dev ? "dev" : "default") &&
                      health["toolLevel"] == (full ? "Control" : "Public"));
            }
            for (size_t i : {2u, 3u}) {
                check("headless app tool call follows code/dev grant", results[i].contains("result") &&
                      results[i]["result"].value("isError", false) == !full);
            }
            exitApp();
        }
    }
};

int environmentCase(const string& mode) {
    for (const char* key : {"TRUSSC_MCP", "TRUSSC_MCP_PORT", "TRUSSC_MCP_HOST", "TRUSSC_MCP_TOKEN"})
        setEnv(key, nullptr);
    if (mode.rfind("first-", 0) == 0) return firstOpenerCase(mode);
    if (mode.rfind("alias-", 0) == 0) return aliasCase(mode);
    if (mode.rfind("headless", 0) == 0) {
        const bool dev = mcp::internal::isDevBuild();
        const bool closed = mode == "headless-closed";
        headlessGrantInSetup = mode == "headless-grant";
        headlessSetupDone = false;
        if (mode == "headless-port") setEnv("TRUSSC_MCP_PORT", "0");
        else if (mode != "headless-dev") setEnv("TRUSSC_MCP", closed ? "0" : "1");
        int healthNotices = 0, devWarnings = 0, exposureNotices = 0, exposureVerbose = 0;
        auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
            const bool notice = e.level == LogLevel::Notice && e.message ==
                "[MCP] MCP: health only (ToolLevel Public). The supervisor gets logs, restart and hang detection; for screenshots and status add mcp::setToolLevel(mcp::ToolLevel::ReadOnly) in setup().";
            const bool warning = e.level == LogLevel::Warning && e.message.find("MCP development build:") != string::npos;
            if (notice) ++healthNotices;
            if (warning) ++devWarnings;
            const bool exposure = e.level == LogLevel::Notice && e.message.find("[MCP] ToolLevel ") == 0;
            if (exposure) {
                ++exposureNotices;
            }
            const bool verbose = e.level == LogLevel::Verbose && e.message.find("[MCP] ToolLevel ") == 0;
            if (verbose) {
                ++exposureVerbose;
                check("exposure Verbose includes tool registered after setup grant",
                      e.message.find("headless_control") != string::npos);
            }
            checkExposureLog(e);
            if (notice || warning || exposure || verbose) check("headless startup log follows setup", headlessSetupDone);
        });
        check("headless runner succeeds", runHeadlessApp<HeadlessMcpApp>() == 0);
        check("headless health-only Notice occurs exactly once", healthNotices == (!dev && !headlessGrantInSetup && !closed ? 1 : 0));
        check("headless exposure Notice occurs exactly once when full",
              exposureNotices == (!closed && (dev || headlessGrantInSetup) ? 1 : 0));
        check("each headless exposure Notice has a Verbose list", exposureVerbose == exposureNotices);
        check("headless dev warning occurs exactly once, even when disabled", devWarnings == (dev ? 1 : 0));
        check("headless cleanup stops HTTP", !mcp::internal::getHttpServer() && mcp::getHttpPort() == 0);
        return g_fail ? 1 : 0;
    }
    const bool dev = mcp::internal::isDevBuild();
    const bool closed = mode == "closed" || mode == "closed-grant" || mode == "closed-explicit";
    const bool downgrade = mode.rfind("downgrade-", 0) == 0;
    const bool grant = downgrade || mode == "grant" || mode == "grant-port" || mode == "exit-cleanup" || mode == "closed-grant";
    const bool explicitStart = mode == "explicit" || mode == "closed-explicit" || mode == "downgrade-explicit" || mode == "explicit-token";
    const bool envAsk = mode == "env" || mode == "port" || mode == "upgrade" || mode == "upgrade-grant" || mode == "port-no-token" || mode == "port-empty-token" || closed;
    if (closed) setEnv("TRUSSC_MCP", "0");
    else if (mode == "env" || mode == "upgrade" || mode == "upgrade-grant" || mode == "downgrade-env") setEnv("TRUSSC_MCP", "1");
    if (mode == "port" || mode == "downgrade-port" || mode == "port-no-token" || mode == "port-empty-token" || closed) setEnv("TRUSSC_MCP_PORT", "0");
    int configuredPort = 0;
    if (mode == "port" || mode == "grant-port") {
        httplib::Server probe;
        configuredPort = probe.bind_to_any_port("127.0.0.1");
        if (configuredPort <= 0) return 1;
        thread probeThread([&] { probe.listen_after_bind(); });
        probe.wait_until_ready();
        probe.stop();
        probeThread.join();
        setEnv("TRUSSC_MCP_PORT", to_string(configuredPort).c_str());
    }
    // HOST stays dev-only; TOKEN configures every native build.
    if (mode != "none") {
        setEnv("TRUSSC_MCP_HOST", mode == "port-no-token" || mode == "port-empty-token" ? "127.0.0.1" : "0.0.0.0");
        setEnv("TRUSSC_MCP_TOKEN", mode == "port-no-token" ? nullptr :
               mode == "port-empty-token" ? "" : "environment-token");
    }

    int healthNotices = 0, devWarnings = 0;
    vector<string> exposureNotices, exposureVerbose;
    auto listener = getLogger().onLog.listen([&](LogEventArgs& e) {
        if (e.level == LogLevel::Notice && e.message ==
            "[MCP] MCP: health only (ToolLevel Public). The supervisor gets logs, restart and hang detection; for screenshots and status add mcp::setToolLevel(mcp::ToolLevel::ReadOnly) in setup().") ++healthNotices;
        if (e.level == LogLevel::Warning && e.message.find("MCP development build:") != string::npos) ++devWarnings;
        if (e.level == LogLevel::Notice && e.message.find("[MCP] ToolLevel ") == 0)
            exposureNotices.push_back(e.message);
        if (e.level == LogLevel::Verbose && e.message.find("[MCP] ToolLevel ") == 0)
            exposureVerbose.push_back(e.message);
        checkExposureLog(e);
        if (e.level == LogLevel::Verbose)
            check("each exposure Notice has a Verbose list", exposureNotices.size() == exposureVerbose.size());
    });
    mcp::resource("test://public", "public resource").bind([] { return std::string("resource"); });
    mcp::tool("public_probe", "").bind([]() -> json { return "public"; });
    mcp::tool("control_probe", "").level(mcp::ToolLevel::Control).bind([]() -> json { return "control"; });
    check("registration alone never starts HTTP", !mcp::internal::getHttpServer());
    if (explicitStart) mcp::startHttpServer(0, "127.0.0.1", mode == "explicit-token" ? "code-token" : "");
    if (grant) mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
    check("code opt-in opens immediately unless disabled",
          bool(mcp::internal::getHttpServer()) == ((grant || explicitStart) && !closed));
    check("no exposure Notice before initialization", exposureNotices.empty());
    mcp::internal::initializeMcp();
    mcp::internal::initializeMcp(); // Host initialization is idempotent.
    const bool listening = !closed && (dev || grant || explicitStart || envAsk);
    check("startup listener matches environment/code/build", (mcp::getHttpPort() > 0) == listening);
    const bool healthOnly = listening && !dev && !grant && !explicitStart;
    check("initialization logs full exposure once", exposureNotices.size() == (listening && !healthOnly ? 1u : 0u));
    check("health-only Notice occurs exactly once", healthNotices == (healthOnly ? 1 : 0));
    check("dev warning follows build even when disabled", devWarnings == (dev ? 1 : 0));
    check("main title marks dev builds", (mcp::internal::markedWindowTitle("Test") == (dev ? "Test [MCP]" : "Test")));
    check("main title does not duplicate marker", mcp::internal::markedWindowTitle("Test [MCP]") == "Test [MCP]");
    if (!listening) return g_fail ? 1 : 0;
    check("PORT selects the requested listener", !configuredPort || mcp::getHttpPort() == configuredPort);
    const bool devEnvironment = dev && !explicitStart && mode != "none" &&
        mode != "port-no-token" && mode != "port-empty-token";
    const string expectedToken = mode == "explicit-token" ? "code-token" :
        mode == "none" || mode == "port-no-token" || mode == "port-empty-token" ? "" : "environment-token";
    check("HOST honored only for dev auto-start", mcp::internal::mcpLoopbackOnly() == !devEnvironment);
    check("code token wins, else environment token applies", mcp::internal::mcpAuthToken() == expectedToken);
    if (explicitStart) {
        int errors = 0;
        auto errorListener = getLogger().onLog.listen([&](LogEventArgs& e) {
            if (e.level == LogLevel::Error) ++errors;
        });
        mcp::startHttpServer(0, "127.0.0.1", mode == "explicit-token" ? "code-token" : "");
        check("matching effective token reuses explicit listener", errors == 0);
    }

    // Refusals happen before queueing, so these need no main-thread pump.
    httplib::Client unauthenticated("127.0.0.1", mcp::getHttpPort());
    unauthenticated.set_connection_timeout(5);
    unauthenticated.set_read_timeout(5);
    const string request = R"({"jsonrpc":"2.0","id":1,"method":"initialize"})";
    if (!expectedToken.empty()) {
        const auto missing = unauthenticated.Post("/mcp", request, "application/json");
        check("environment/code token requires Authorization", missing && missing->status == 401);
        unauthenticated.set_bearer_token_auth(mode == "explicit-token" ? "environment-token" : "wrong-token");
        const auto wrong = unauthenticated.Post("/mcp", request, "application/json");
        check("incorrect token is refused", wrong && wrong->status == 401);
    }

    auto exchange = [](const string& method, const json& params = json::object()) {
        auto result = async(launch::async, [=] {
            httplib::Client client("127.0.0.1", mcp::getHttpPort());
            client.set_connection_timeout(5);
            client.set_read_timeout(5);
            if (!mcp::internal::mcpAuthToken().empty())
                client.set_bearer_token_auth(mcp::internal::mcpAuthToken());
            return client.Post("/mcp", json{{"jsonrpc", "2.0"}, {"id", 1},
                {"method", method}, {"params", params}}.dump(), "application/json");
        });
        const auto deadline = chrono::steady_clock::now() + chrono::seconds(10);
        while (result.wait_for(chrono::milliseconds(0)) != future_status::ready &&
               chrono::steady_clock::now() < deadline) {
            mcp::processHttpQueue();
            this_thread::yield();
        }
        auto reply = result.get();
        check("native HTTP request succeeds", reply && reply->status == 200);
        return reply ? json::parse(reply->body) : json::object();
    };
    const auto initialized = exchange("initialize")["result"];
    check("HTTP initialize returns serverInfo", initialized.contains("serverInfo") && !initialized.contains("server"));
    check("HTTP default instructions follow standard tool exposure",
          initialized.contains("instructions") == (mcp::getToolLevel() >= mcp::ToolLevel::ReadOnly));
    mcp::addInstructions("App guidance after start.");
    mcp::addInstructions("");
    const auto nextInstructions = exchange("initialize")["result"]["instructions"].get<string>();
    check("instructions registered after start apply on next initialize",
          nextInstructions == (initialized.contains("instructions")
              ? initialized["instructions"].get<string>() + "\n\nApp guidance after start."
              : "App guidance after start."));
    const auto listed = exchange("tools/list")["result"]["tools"];
    check("health endpoint lists exactly one tool", !healthOnly ||
          (listed.size() == 1 && listed[0]["name"] == "tc_get_health"));
    check("health endpoint hides app resources", exchange("resources/list")["result"]["resources"].empty() == healthOnly);
    check("health endpoint refuses app resource reads", exchange("resources/read", {{"uri", "test://public"}}).contains("error") == healthOnly);
    auto call = [&](const string& name) { return exchange("tools/call", {{"name", name}, {"arguments", json::object()}}); };
    const auto health = json::parse(call("tc_get_health")["result"]["content"][0]["text"].get<string>());
    check("health reports actual build kind", health["buildKind"] == (dev ? "dev" : "default"));
    check("health reports actual grant", health["toolLevel"] == mcp::internal::toolLevelName(mcp::getToolLevel()));
    check("Public app tools require code or dev opt-in", call("public_probe")["result"].value("isError", false) == healthOnly);
    check("ReadOnly tools require a grant", call("tc_get_status")["result"].value("isError", false) == (!dev && !grant));
    check("Control tools require Control", call("control_probe")["result"].value("isError", false) == !dev);
    if (mode == "upgrade" || mode == "upgrade-grant") {
        const int port = mcp::getHttpPort();
        const auto noticesBefore = exposureNotices.size();
        if (mode == "upgrade") mcp::startHttpServer(0, dev ? "0.0.0.0" : "127.0.0.1",
                                                   dev ? "environment-token" : "");
        else mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
        check("health-only to full logs exposure once", exposureNotices.size() == noticesBefore + (dev ? 0u : 1u));
        check("exposure Verbose lists app tool", !exposureVerbose.empty() &&
              exposureVerbose.back().find("public_probe") != string::npos);
        check("upgrade opens app tools without rebinding", mcp::getHttpPort() == port &&
              !call("public_probe")["result"].value("isError", false));
        const auto afterUpgrade = exposureNotices.size();
        if (mode == "upgrade") mcp::startHttpServer(0, dev ? "0.0.0.0" : "127.0.0.1",
                                                   dev ? "environment-token" : "");
        else mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
        check("repeated opt-in does not duplicate exposure Notice", exposureNotices.size() == afterUpgrade);
        mcp::setToolLevel(mcp::ToolLevel::Control);
        check("widening grant logs once", exposureNotices.size() == afterUpgrade + (dev ? 0u : 1u));
        check("widened exposure Verbose lists Control app tool", exposureVerbose.back().find("control_probe") != string::npos);
        const auto afterWidening = exposureNotices.size();
        mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
        check("narrowing grant does not log exposure", exposureNotices.size() == afterWidening);
    }
    if (downgrade) {
        const int port = mcp::getHttpPort();
        const auto noticesBefore = exposureNotices.size();
        mcp::setToolLevel(mcp::ToolLevel::Public);
        check("dev grant stays Control on Public downgrade", mcp::getToolLevel() ==
              (dev ? mcp::ToolLevel::Control : mcp::ToolLevel::Public));
        check("Public downgrade does not log exposure", exposureNotices.size() == noticesBefore);
        const bool remainsOpen = dev || mode != "downgrade-none";
        const bool narrowsToHealth = !dev && (mode == "downgrade-env" || mode == "downgrade-port");
        check("Public downgrade preserves or stops listener as requested", mcp::getHttpPort() == (remainsOpen ? port : 0) &&
              bool(mcp::internal::getHttpServer()) == remainsOpen);
        check("Public downgrade narrows only grant-opened environment listeners", mcp::internal::healthOnly() == narrowsToHealth);
        if (remainsOpen) {
            const auto tools = exchange("tools/list")["result"]["tools"];
            check("downgraded health listener lists only health", !narrowsToHealth ||
                  (tools.size() == 1 && tools[0]["name"] == "tc_get_health"));
            check("downgraded Public tool call follows listener policy",
                  call("public_probe")["result"].value("isError", false) == narrowsToHealth);
            check("downgraded resources follow listener policy",
                  exchange("resources/list")["result"]["resources"].empty() == narrowsToHealth);
        } else {
            httplib::Client client("127.0.0.1", port);
            client.set_connection_timeout(1);
            check("stopped listener refuses connections", !client.Get("/"));
        }
        mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
        check("renewed grant logs reopened or widened exposure", exposureNotices.size() == noticesBefore + (dev ? 0u : 1u));
        check("renewed grant serves HTTP again", !call("public_probe")["result"].value("isError", false));
    }
    if (mode == "exit-cleanup") return g_fail ? 1 : 0; // exercise host exit hook
    mcp::stopHttpServer();
    check("stop clears reported listener port", mcp::getHttpPort() == 0);
    if (mode == "downgrade-explicit") {
        mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
        mcp::setToolLevel(mcp::ToolLevel::Public);
        check("explicit-start flag does not survive stop", bool(mcp::internal::getHttpServer()) == dev);
        mcp::stopHttpServer();
    }
    if (mode == "explicit") {
        const auto noticesBefore = exposureNotices.size();
        mcp::startHttpServer();
        check("explicit reopening after initialization logs exposure once", exposureNotices.size() == noticesBefore + 1);
        check("explicit reopening serves HTTP", !call("public_probe")["result"].value("isError", false));
        mcp::stopHttpServer();
    }
    return g_fail ? 1 : 0;
}

#if !defined(__APPLE__) || !TARGET_OS_IPHONE
string quoteArgument(const string& value) {
#ifdef _WIN32
    // Executable paths cannot contain a quote on Windows.
    return "\"" + value + "\"";
#else
    string quoted = "'";
    for (char c : value) quoted += c == '\'' ? "'\\''" : string(1, c);
    return quoted + "'";
#endif
}

#endif
} // namespace

TC_CORE_TEST_MAIN(int argc, char** argv) {
#ifndef __EMSCRIPTEN__
    // Focused sweep for refusal teardown; keep the normal suite unchanged.
    if (argc == 2 && string(argv[1]) == "--refusals-only") {
        mcp::startHttpServer(0, "127.0.0.1", kToken);
        const int port = mcp::getHttpPort();
        check("refusal sweep server bound", port > 0);
        if (port > 0) {
            testCompleteRefusals(port);
            testIncompleteRefusal(port);
        }
        mcp::stopHttpServer();
        return g_fail ? 1 : 0;
    }
#endif
    if (argc == 3 && string(argv[1]) == "--environment") return environmentCase(argv[2]);
#if defined(__APPLE__) && TARGET_OS_IPHONE
    printf("SKIP environment subprocess cases: system() unavailable on iOS\n");
#else
    string command = quoteArgument(fs::absolute(argv[0]).string());
#ifdef TC_CORE_TEST_NAME
    command += " " TC_CORE_TEST_NAME;
#endif
    for (const char* mode : {"first-grant", "first-explicit", "first-environment", "headless", "headless-port", "headless-grant", "headless-closed", "none", "host-only", "env", "port", "port-no-token", "port-empty-token", "explicit-token", "grant", "grant-port", "exit-cleanup", "explicit", "upgrade", "upgrade-grant", "downgrade-explicit", "downgrade-env", "downgrade-port", "downgrade-none", "closed", "closed-grant", "closed-explicit", "alias-none", "alias-inspection", "alias-debugger", "alias-env", "alias-explicit", "alias-health"})
        check(string("environment case: ") + mode,
              std::system((command + " --environment " + mode).c_str()) == 0);

    if (mcp::internal::isDevBuild())
        check("environment case: first-dev",
              std::system((command + " --environment first-dev").c_str()) == 0);

    if (mcp::internal::isDevBuild())
        check("environment case: headless-dev",
              std::system((command + " --environment headless-dev").c_str()) == 0);

#endif
    // Token comparison helper, no server needed.
    {
        using mcp::internal::constantTimeEquals;
        using mcp::internal::bearerTokenMatches;
        check("equal strings -> equal", constantTimeEquals("abc123", "abc123"));
        check("both empty -> equal", constantTimeEquals("", ""));
        check("same length, last byte differs -> not equal", !constantTimeEquals("abc123", "abc124"));
        check("same length, first byte differs -> not equal", !constantTimeEquals("abc123", "xbc123"));
        check("shorter first -> not equal", !constantTimeEquals("abc", "abc123"));
        check("longer first -> not equal", !constantTimeEquals("abc123", "abc"));
        check("empty vs non-empty -> not equal", !constantTimeEquals("", "a"));
        check("non-empty vs empty -> not equal", !constantTimeEquals("a", ""));
        check("trailing NUL is not padding -> not equal",
              !constantTimeEquals(string_view("abc\0", 4), "abc"));
        check("embedded NUL, equal -> equal",
              constantTimeEquals(string_view("a\0b", 3), string_view("a\0b", 3)));
        check("Bearer <token> -> match", bearerTokenMatches("Bearer " + kToken, kToken));
        check("token without scheme -> no match", !bearerTokenMatches(kToken, kToken));
        check("scheme only -> no match", !bearerTokenMatches("Bearer ", kToken));
        check("scheme without space -> no match", !bearerTokenMatches("Bearer" + kToken, kToken));
        check("empty header -> no match", !bearerTokenMatches("", kToken));
    }

    // Capture the caller-thread startup logs and send them to a log file too.
    const auto callerThread = this_thread::get_id();
    atomic<bool> startupOnCaller{true};
    mutex logMutex;
    vector<pair<LogLevel, string>> logLines;
    EventListener logListener = getLogger().onLog.listen([&](LogEventArgs& e) {
        lock_guard<mutex> lock(logMutex);
        logLines.emplace_back(e.level, e.message);
        if (this_thread::get_id() != callerThread) startupOnCaller = false;
    });
    const fs::path logPath = fs::temp_directory_path() /
        ("trussc_mcpHttpGuard_" +
         to_string(chrono::steady_clock::now().time_since_epoch().count()) + ".log");
    check("log file opened", setLogFile(logPath).ok());

    // 24 KiB also exercises a body below loopback's large MSS, where Nagle can hold the whole body.
    for (const int kib : {64, 24}) {
        mcp::tool("keep_alive_large_reply_" + to_string(kib), "Keep-alive large response regression")
            .bind([kib]() -> json { return string(kib * 1024, 'x'); });
    }
    mcp::startHttpServer(0, "127.0.0.1", kToken);
    mcp::setToolLevel(mcp::ToolLevel::ReadOnly);
    check("startup logs run on the calling thread", startupOnCaller.load());
    int port = 0;
    for (int i = 0; i < 500 && port <= 0; i++) {
        this_thread::sleep_for(chrono::milliseconds(10));
        port = mcp::getHttpPort();
    }
    check("server bound to a port", port > 0);
    if (port <= 0) return 1;
    logError("LogLifecycle") << "captured while running";
    check("running MCP server captures existing logger events",
          mcp::internal::recentLogs({{"module", "LogLifecycle"}})["entries"].size() == 1);
    const string p = to_string(port);

    // The port line is delivered synchronously before startHttpServer returns.
    {
        const string portLine = "[MCP] HTTP server listening on http://127.0.0.1:" + p + "/mcp";
        vector<pair<LogLevel, string>> found;
        {
            lock_guard<mutex> lock(logMutex);
            for (auto& line : logLines) {
                if (line.second.find("HTTP server listening on") != string::npos) {
                    found.push_back(line);
                }
            }
        }
        check("port line goes through the Logger, once", found.size() == 1,
              to_string(found.size()) + " line(s)");
        check("port line text is \"" + portLine + "\"",
              !found.empty() && found[0].second == portLine,
              found.empty() ? "" : found[0].second);
        check("port line is a Notice",
              !found.empty() && found[0].first == LogLevel::Notice);

        closeLogFile();
        ifstream in(logPath);
        stringstream text;
        text << in.rdbuf();
        in.close();
        check("port line lands in the log file",
              text.str().find("[NOTICE] " + portLine + "\n") != string::npos, text.str());
        error_code ec;
        fs::remove(logPath, ec);
    }

    atomic<bool> done{false};
    thread worker([&] {
        // Connect to the listener's actual address. "localhost" tries ::1 first
        // on Windows, adding a fallback delay for an IPv4 listener.
        httplib::Client cli("127.0.0.1", port);
        cli.set_connection_timeout(5);
        cli.set_read_timeout(10);
        cli.set_bearer_token_auth(kToken);

        auto post = [&](const httplib::Headers& h, const string& contentType) {
            return cli.Post("/mcp", h, kListTools, contentType);
        };
        auto status = [](const httplib::Result& r) { return r ? r->status : -1; };

        // Native client: JSON, no Origin, Host filled in by the client.
        auto r = post({}, "application/json");
        check("native client (no Origin, application/json) -> 200", status(r) == 200, to_string(status(r)));
        check("native client gets a JSON-RPC reply", r && r->body.find("\"result\"") != string::npos, r ? r->body : "");
        check("Content-Type with charset -> 200", status(post({}, "application/json; charset=utf-8")) == 200);

        auto expectStatus = [&](const string& name, const httplib::Result& response, int expected) {
            check(name, status(response) == expected, to_string(status(response)));
        };

        auto notification = cli.Post("/mcp", R"({"jsonrpc":"2.0","method":"notifications/initialized"})", "application/json");
        check("notification -> 202 without body", notification && notification->status == 202 && notification->body.empty());
        expectStatus("GET /mcp -> 405", cli.Get("/mcp"), 405);
        expectStatus("DELETE /mcp -> 405", cli.Delete("/mcp"), 405);
        expectStatus("GET /mcp rebinding Host -> 403", cli.Get("/mcp", httplib::Headers{{"Host", "evil.example"}}), 403);
        expectStatus("DELETE /mcp foreign Origin -> 403", cli.Delete("/mcp", httplib::Headers{{"Origin", "http://evil.example"}}), 403);
        const httplib::Headers emptyBody{{"Content-Length", "0"}};
        expectStatus("GET /mcp Content-Length: 0 -> 405", cli.Get("/mcp", emptyBody), 405);
        expectStatus("DELETE /mcp Content-Length: 0 -> 405", cli.Delete("/mcp", emptyBody), 405);
        for (const auto& method : {"GET", "DELETE"}) {
            httplib::Request request;
            request.method = method;
            request.path = "/mcp";
            request.headers = emptyBody;
            request.set_header("Host", "evil.example");
            expectStatus(string(method) + " /mcp Content-Length: 0 bad Host -> 403", cli.send(request), 403);
            request.headers = emptyBody;
            request.set_header("Origin", "http://evil.example");
            expectStatus(string(method) + " /mcp Content-Length: 0 bad Origin -> 403", cli.send(request), 403);
        }

        // Content-Type
        expectStatus("Content-Type text/plain -> 415", post({}, "text/plain"), 415);
        expectStatus("Content-Type form-urlencoded -> 415", post({}, "application/x-www-form-urlencoded"), 415);

        // Refusal occurs before the body reader. This exceeds httplib's read-ahead
        // buffer, leaving input on the socket when the response is sent.
        const string unreadBody(512 * 1024, 'x');
        auto expectFullRefusal = [&](const string& name, const httplib::Headers& headers,
                                     const string& contentType, int expected) {
            const auto reference = post(headers, contentType);
            const auto response = cli.Post("/mcp", headers, unreadBody, contentType);
            expectStatus(name, response, expected);
            check(name + " has the complete JSON response", reference && response &&
                  reference->status == expected && response->body == reference->body &&
                  !response->body.empty() && response->get_header_value("Content-Type") == "application/json",
                  "status " + to_string(status(response)));
        };
        expectFullRefusal("unread body Content-Type -> 415", {}, "text/plain", 415);
        expectFullRefusal("unread body Origin -> 403", {{"Origin", "http://other.example"}}, "application/json", 403);
        expectFullRefusal("unread body Host -> 403", {{"Host", "other.example"}}, "application/json", 403);

        // Origin
        expectStatus("foreign Origin -> 403", post({{"Origin", "http://evil.example"}}, "application/json"), 403);
        expectStatus("Origin null -> 403", post({{"Origin", "null"}}, "application/json"), 403);
        check("own origin localhost -> 200", status(post({{"Origin", "http://localhost:" + p}}, "application/json")) == 200);
        check("own origin 127.0.0.1 -> 200", status(post({{"Origin", "http://127.0.0.1:" + p}}, "application/json")) == 200);
        expectStatus("localhost on another port -> 403", post({{"Origin", "http://localhost:" + to_string(port == 65535 ? 65534 : port + 1)}}, "application/json"), 403);

        // Host (DNS rebinding: the page's own name, resolving to 127.0.0.1)
        expectStatus("rebinding Host -> 403", post({{"Host", "evil.example:" + p}}, "application/json"), 403);
        check("Host localhost:port -> 200", status(post({{"Host", "localhost:" + p}}, "application/json")) == 200);
        check("Host 127.0.0.1 -> 200", status(post({{"Host", "127.0.0.1"}}, "application/json")) == 200);
        check("Host [::1]:port -> 200", status(post({{"Host", "[::1]:" + p}}, "application/json")) == 200);
        expectStatus("Host localhost.evil.example -> 403", post({{"Host", "localhost.evil.example"}}, "application/json"), 403);

        // Bearer token on /mcp. `raw` sends only the headers given here.
        {
            httplib::Client raw("127.0.0.1", port);
            raw.set_connection_timeout(5);
            raw.set_read_timeout(10);
            auto postAuth = [&](const string& value) {
                return raw.Post("/mcp", {{"Authorization", value}}, kListTools, "application/json");
            };
            string sameLength = kToken;
            sameLength.back() = (sameLength.back() == 'x') ? 'y' : 'x';
            check("correct token -> 200", status(postAuth("Bearer " + kToken)) == 200);
            expectStatus("no Authorization header -> 401",
                         raw.Post("/mcp", kListTools, "application/json"), 401);
            expectStatus("same-length wrong token -> 401", postAuth("Bearer " + sameLength), 401);
            expectStatus("token prefix -> 401", postAuth("Bearer " + kToken.substr(0, kToken.size() - 1)), 401);
            expectStatus("token plus a byte -> 401", postAuth("Bearer " + kToken + "x"), 401);
            // httplib clients refuse a trailing space in a field value, and servers trim it,
            // so "Bearer " arrives as "Bearer"; bearerTokenMatches("Bearer ") is checked above.
            expectStatus("scheme only -> 401", postAuth("Bearer"), 401);
            expectStatus("token without scheme -> 401", postAuth(kToken), 401);
            check("GET / needs no token -> 200", status(raw.Get("/")) == 200);
        }

        // GET / (server info) takes the Host / Origin checks too
        check("GET / -> 200", status(cli.Get("/")) == 200);
        expectStatus("GET / rebinding Host -> 403", cli.Get("/", httplib::Headers{{"Host", "evil.example"}}), 403);
        expectStatus("GET / foreign Origin -> 403", cli.Get("/", httplib::Headers{{"Origin", "http://evil.example"}}), 403);

        {
            httplib::Client persistent("127.0.0.1", port);
            persistent.set_read_timeout(5);
            persistent.set_keep_alive(true);
            const auto first = persistent.Get("/");
            const auto originalSocket = persistent.socket();
            const auto second = persistent.Get("/");
            check("200 responses preserve keep-alive", status(first) == 200 && status(second) == 200 &&
                  originalSocket != INVALID_SOCKET && persistent.socket() == originalSocket);
        }
        for (const int kib : {64, 24}) testKeepAliveLargeReplies(port, kToken, kib);
        testKeepAliveWorkers(port);
        testCompleteRefusals(port);
        testIncompleteRefusal(port);
        done = true;
    });

    // The frame loop's part: answer queued requests on this thread.
    auto deadline = chrono::steady_clock::now() + chrono::seconds(30);
    while (!done && chrono::steady_clock::now() < deadline) {
        mcp::processHttpQueue();
        this_thread::sleep_for(chrono::milliseconds(1));
    }
    check("finished before the deadline", done.load());
    if (!done) {
        worker.detach();
        return 1;
    }
    worker.join();
    mcp::stopHttpServer();
    logError("LogLifecycle") << "not captured after stop";
    check("stopping MCP server releases log capture",
          mcp::internal::recentLogs(json::object())["entries"].empty());
    logListener.disconnect();

    testPortInUse();
    testDefaultHost();
    testPortLogOutputs();
    testLoopbackPeerTimeouts();

    printf("\n%s (%d failure%s)\n", g_fail ? "FAILED" : "OK", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
