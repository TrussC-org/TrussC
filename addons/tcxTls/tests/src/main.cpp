// =============================================================================
// tcxTls tests - headless behavioral test for tcx::tls::Client (no window).
//
// Built and run by the daily CI workflow (daily.yml) on macOS / Windows /
// Linux, via examples/build_all.py --addon-tests-only --include-daily (exit
// 0 = pass, non-zero = fail). It is not part of the per-PR lane: the
// daily-only marker in this directory keeps it out, since it builds mbedTLS.
// Locally: examples/build_all.py --addon-tests-only --include-daily.
//
// The TLS peer is this process's own: an mbedTLS server on 127.0.0.1 with a
// key and a self-signed certificate made at startup, so nothing leaves the
// machine and no key is committed. The client uses setVerifyNone(). The
// Lifetime scenarios use TLS 1.2; --tls13-tickets exercises TLS 1.3 tickets
// followed by application data, including wss://. Both sides use the shared,
// thread-safe PSA RNG.
//
// Guards the invariants (#254):
//   - connect() after the peer ended the connection reconnects, whether the
//     peer closed it cleanly (close_notify) or a TLS error ended it, and 10
//     such reconnects leak no descriptors (counted on Linux). Both paths used
//     to leave the old socket open, and connect() created the new one over it.
//   - With an auto-reconnect onDisconnect listener attached (reconnect unless
//     the reason is "Disconnected by client"), disconnect() from another
//     thread reports exactly one onDisconnect, "Disconnected by client", and
//     leaves no connection. The receive thread used to report the EOF of
//     disconnect()'s own shutdown() as a remote close, and the listener
//     reconnected from it while disconnect() was joining that thread.
//   - A listener that reconnects on "Disconnected by client" ends up
//     connected: disconnect() resets the SSL context before it notifies.
//   - A reconnect from onConnect(true) leaves one receive thread (counted on
//     Linux): the old thread uses the generation it was started with, not
//     the one current after onConnect returned.
//   - connect() to another peer while connected, with a listener that
//     reconnects on every onDisconnect: the listener's reconnect (to the old
//     peer, from inside connect()'s own disconnect) is closed again without
//     another notification or error, connect() reaches the new peer, and
//     nothing leaks (counted on Linux).
//   - The destructor fires no onDisconnect: destroying a client whose
//     listener reconnects on every onDisconnect finishes, reports nothing and
//     does not reconnect.
//   - A plain onError listener that reconnects after a failed handshake ends
//     up connected. The failed connection used to be torn down after the
//     listener returned, taking the new connection with it.
//   - A TLS setup failure reports onError then onConnect(false) once, closes
//     the socket and permits a new connection, with or without threads (#384).
//   - An onError listener that reconnects after a refused connect() keeps
//     its connection: connect() closes the failed socket before notifying.
//   - A connection attempt that a newer attempt replaced (an onError
//     listener reconnected after a failed handshake, or after a refused
//     connectAsync()) reports no onConnect(false); the newer attempt reports
//     onConnect(true) once. A failed handshake with no reconnect still
//     reports onConnect(false) exactly once (#393).
//   - The "bye" pattern without threads: an onReceive listener calls
//     disconnect() and the main thread reconnects with setUseThread(false).
//     The old receive thread stops (counted on Linux) and does not drive the
//     new connection's handshake (onConnect fires once, not on it). The
//     reconnect used to leave the generation unchanged.
//   - Destroying a client while its onError listener runs for a failed
//     handshake waits for that listener: the receive thread stays owned.
//   - Handshake deadline (#262): a peer that accepts TCP and never speaks
//     TLS, with setHandshakeTimeout(1) -> onError, then onConnect(false),
//     both "TLS handshake timeout", after disconnecting; with
//     threads and without (update event pumped). With 0 (no deadline)
//     nothing fires for 1.5 s and disconnect() still returns at once.
//   - A client destroyed by a listener on its own receive thread (#262): an
//     owner replaces the unique_ptr holding the client from an inline
//     onDisconnect listener (the peer sent close_notify), and from an inline
//     onError listener after a failed handshake (the client verifies the
//     peer's self-signed certificate), 20 times each.
//   - A receive thread that a listener's disconnect() let go of (it cannot
//     join itself) is joined later: the next connect() and disconnect() on
//     another thread, and the destructor, return only once that listener
//     has returned (#543).
//
//   - No thread is left when main() returns (counted on Linux), although the
//     clients whose listeners called connect() / disconnect() on the receive
//     thread are kept until main() checks the final thread count.
//
// The scenario runs on a worker with a deadline, so a hang reports FAIL
// instead of eating the CI job timeout. A crash prints what the test was
// doing and a backtrace.
// =============================================================================

#include <TrussC.h>
#include "../../../../core/tests/common/tcWindowTest.h"
#ifdef _WIN32
#include <windows.h>
#endif
#include <tcxWebSocket.h>
#include "tcxTls.h"

#include <mbedtls/net_sockets.h>
#include <mbedtls/pk.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ticket.h>
#include <mbedtls/x509_crt.h>
#include "../../src/tcTlsCaInternal.h"
#include "../../src/tcTlsCryptoInternal.h"
#include <psa/crypto.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
    #define TC_CLOSE closesocket
    using rawsocket_t = SOCKET;
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <arpa/inet.h>
    #include <unistd.h>
    #include <poll.h>
    #include <errno.h>
    #include <sys/time.h>
    #define TC_CLOSE ::close
    using rawsocket_t = int;
#endif

#ifdef __linux__
    #include <dirent.h>
#endif

#if (defined(__linux__) || defined(__APPLE__)) && !defined(__ANDROID__)
    #define TC_TEST_CRASH_REPORT 1
    #include <csignal>
    #include <execinfo.h>
#endif

#if defined(MSG_NOSIGNAL)
    #define PEER_SEND_FLAGS MSG_NOSIGNAL
#else
    #define PEER_SEND_FLAGS 0
#endif

using namespace std;
using namespace tc;
using tcx::tls::Client;

static const rawsocket_t kNoSocket = static_cast<rawsocket_t>(-1);

static atomic<int> g_fail{0};

// Set on the thread that ran a listener's "bye" disconnect(). A thread id
// cannot tell that thread apart: once it exits, the next thread may get the
// same id.
static thread_local bool t_byeThread = false;
// What the test is doing, for the fatal-signal report below
static const char* volatile g_phase = "starting";

#ifdef TC_TEST_CRASH_REPORT
// A crash prints what the test was doing and a backtrace, then dies of the
// same signal. macOS CI once died of SIGSEGV here after the last check, which
// no run on Linux reproduces; this says where the next one happens.
static void onFatalSignal(int sig) {
    char line[160];
    const int n = snprintf(line, sizeof(line), "\nFATAL: signal %d during %s\n",
                           sig, g_phase);
    if (n > 0) (void)!write(2, line, static_cast<size_t>(n));
    void* frames[64];
    backtrace_symbols_fd(frames, backtrace(frames, 64), 2);
    signal(sig, SIG_DFL);
    raise(sig);
}
#endif

static void check(const char* name, bool ok) {
    printf("%-60s %s\n", name, ok ? "PASS" : "FAIL");
    fflush(stdout);   // flush per line so CI logs survive a later abort
    if (!ok) ++g_fail;
}

// Run fn on a worker and report failure if it does not finish in time. A
// worker that finished is joined, so it is not still exiting when main()
// returns and the process tears down its statics; one that hangs is
// detached, and every caller then bails out with _Exit.
template <typename F>
static bool completesWithin(int ms, F fn) {
    auto done = make_shared<atomic<bool>>(false);
    thread worker([done, fn = std::move(fn)]() mutable { fn(); done->store(true); });
    const auto deadline = chrono::steady_clock::now() + chrono::milliseconds(ms);
    while (!done->load() && chrono::steady_clock::now() < deadline) {
        this_thread::sleep_for(chrono::milliseconds(5));
    }
    if (done->load()) {
        worker.join();
        return true;
    }
    worker.detach();
    return false;
}

// Poll pred until it holds or ms pass
template <typename P>
static bool waitFor(int ms, P pred) {
    const auto deadline = chrono::steady_clock::now() + chrono::milliseconds(ms);
    while (chrono::steady_clock::now() < deadline) {
        if (pred()) return true;
        this_thread::sleep_for(chrono::milliseconds(2));
    }
    return pred();
}

// Leave without running destructors: a client left in a broken state may
// hang in its destructor, and the result is already decided.
[[noreturn]] static void bail() {
    printf("\nFAILED\n");
    fflush(stdout);
    _Exit(1);
}

// -----------------------------------------------------------------------------
// Raw loopback sockets
// -----------------------------------------------------------------------------

// A listening TCP socket on 127.0.0.1 with a port the OS picks
static rawsocket_t listenLoopback(int& port, int backlog = 8) {
    rawsocket_t s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kNoSocket) return kNoSocket;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = 0;
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    socklen_t len = sizeof(addr);
    if (::bind(s, (sockaddr*)&addr, sizeof(addr)) != 0 ||
        ::getsockname(s, (sockaddr*)&addr, &len) != 0 ||
        ::listen(s, backlog) != 0) {
        TC_CLOSE(s);
        return kNoSocket;
    }
    port = ntohs(addr.sin_port);
    return s;
}

// A port on 127.0.0.1 that refuses a connect(): one nothing is bound to,
// below every platform's ephemeral range (Linux 32768+, macOS and Windows
// 49152+), so a client's own ephemeral port cannot be it (on Linux a connect()
// to a free ephemeral port can connect to itself). Linux refuses at once;
// Windows after its SYN retries (about 2 s on loopback; measured 2.02-2.06 s).
// Not a socket bound without listen(): with that, macOS drops the SYN, so the
// connect() fails only once it gives up, about 8 s later on the CI runner.
// Returns 0 if no port in the range is free.
static int refusingPort() {
    const int base = 21000, span = 8000;
    const int start = static_cast<int>(
        chrono::steady_clock::now().time_since_epoch().count() % span);
    for (int i = 0; i < span; ++i) {
        const int port = base + (start + i) % span;
        rawsocket_t s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == kNoSocket) return 0;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(static_cast<uint16_t>(port));
        inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        const bool free = ::bind(s, (sockaddr*)&addr, sizeof(addr)) == 0;
        TC_CLOSE(s);
        if (free) return port;
    }
    return 0;
}

static rawsocket_t acceptWithin(rawsocket_t listener, int ms) {
#ifdef _WIN32
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(listener, &fds);
    timeval tv{ms / 1000, (ms % 1000) * 1000};
    if (::select(0, &fds, nullptr, nullptr, &tv) <= 0) return kNoSocket;
#else
    pollfd pfd{listener, POLLIN, 0};
    if (::poll(&pfd, 1, ms) <= 0) return kNoSocket;
#endif
    return ::accept(listener, nullptr, nullptr);
}

static void setRecvTimeout(rawsocket_t s, int ms) {
#ifdef _WIN32
    DWORD tv = static_cast<DWORD>(ms);
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof(tv));
#else
    timeval tv;
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    ::setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
}

// Writing to a client that already closed must not raise SIGPIPE
static void setNoSigpipe(rawsocket_t s) {
#ifdef SO_NOSIGPIPE
    int on = 1;
    ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#else
    (void)s;
#endif
}

#ifdef __linux__
// Entries in a /proc directory: open descriptors of this process
static int countEntries(const char* path) {
    DIR* d = opendir(path);
    if (!d) return -1;
    int n = 0;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] != '.') ++n;
    }
    closedir(d);
    return n;
}
#endif

// -----------------------------------------------------------------------------
// The TLS peer (server side)
// -----------------------------------------------------------------------------

// One key, one self-signed certificate, one server config for every peer
struct TlsServer {
    mbedtls_pk_context key;
    mbedtls_x509_crt cert;
    mbedtls_ssl_config conf;
    mbedtls_ssl_ticket_context tickets;
    atomic<int> ticketsWritten{0};

    TlsServer() {
        mbedtls_pk_init(&key);
        mbedtls_x509_crt_init(&cert);
        mbedtls_ssl_config_init(&conf);
        mbedtls_ssl_ticket_init(&tickets);
    }
    ~TlsServer() {
        mbedtls_ssl_config_free(&conf);
        mbedtls_ssl_ticket_free(&tickets);
        mbedtls_x509_crt_free(&cert);
        mbedtls_pk_free(&key);
    }
    TlsServer(const TlsServer&) = delete;
    TlsServer& operator=(const TlsServer&) = delete;

    static int writeTicket(void* ctx, const mbedtls_ssl_session* session,
                           unsigned char* start, const unsigned char* end,
                           size_t* length, uint32_t* lifetime) {
        auto& server = *static_cast<TlsServer*>(ctx);
        int ret = mbedtls_ssl_ticket_write(&server.tickets, session, start, end, length, lifetime);
        if (ret == 0 && *length > 0) ++server.ticketsWritten;
        return ret;
    }

    static int parseTicket(void* ctx, mbedtls_ssl_session* session,
                           unsigned char* buf, size_t length) {
        return mbedtls_ssl_ticket_parse(&static_cast<TlsServer*>(ctx)->tickets, session, buf, length);
    }

    bool setup(bool tls13Tickets = false) {
        psa_key_attributes_t attributes = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attributes, PSA_KEY_TYPE_ECC_KEY_PAIR(PSA_ECC_FAMILY_SECP_R1));
        psa_set_key_bits(&attributes, 256);
        psa_set_key_usage_flags(&attributes, PSA_KEY_USAGE_EXPORT | PSA_KEY_USAGE_SIGN_HASH);
        psa_set_key_algorithm(&attributes, PSA_ALG_ECDSA(PSA_ALG_SHA_256));
        mbedtls_svc_key_id_t generatedKey = MBEDTLS_SVC_KEY_ID_INIT;
        const auto status = psa_generate_key(&attributes, &generatedKey);
        psa_reset_key_attributes(&attributes);
        if (status != PSA_SUCCESS) return false;
        const int copied = mbedtls_pk_copy_from_psa(generatedKey, &key);
        psa_destroy_key(generatedKey);
        if (copied != 0) return false;

        // Self-signed certificate for it
        mbedtls_x509write_cert crt;
        mbedtls_x509write_crt_init(&crt);
        mbedtls_x509write_crt_set_version(&crt, MBEDTLS_X509_CRT_VERSION_3);
        mbedtls_x509write_crt_set_md_alg(&crt, MBEDTLS_MD_SHA256);
        mbedtls_x509write_crt_set_subject_key(&crt, &key);
        mbedtls_x509write_crt_set_issuer_key(&crt, &key);
        unsigned char serial[] = {1};
        unsigned char der[2048];
        int len = -1;
        if (mbedtls_x509write_crt_set_subject_name(&crt, "CN=localhost") == 0 &&
            mbedtls_x509write_crt_set_issuer_name(&crt, "CN=localhost") == 0 &&
            mbedtls_x509write_crt_set_serial_raw(&crt, serial, sizeof(serial)) == 0 &&
            mbedtls_x509write_crt_set_validity(&crt, "20240101000000", "20991231235959") == 0) {
            // Written at the end of the buffer
            len = mbedtls_x509write_crt_der(&crt, der, sizeof(der));
        }
        mbedtls_x509write_crt_free(&crt);
        if (len <= 0) return false;
        if (mbedtls_x509_crt_parse_der(&cert, der + sizeof(der) - len, len) != 0) return false;

        if (mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER,
                                        MBEDTLS_SSL_TRANSPORT_STREAM,
                                        MBEDTLS_SSL_PRESET_DEFAULT) != 0) return false;
        if (tls13Tickets) {
            mbedtls_ssl_conf_min_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
            mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_3);
            if (mbedtls_ssl_ticket_setup(&tickets, PSA_ALG_GCM, PSA_KEY_TYPE_AES, 256, 3600) != 0)
                return false;
            mbedtls_ssl_conf_session_tickets_cb(&conf, writeTicket, parseTicket, this);
            mbedtls_ssl_conf_new_session_tickets(&conf, 2);
        } else {
            mbedtls_ssl_conf_max_tls_version(&conf, MBEDTLS_SSL_VERSION_TLS1_2);
        }
        return mbedtls_ssl_conf_own_cert(&conf, &cert, &key) == 0;
    }
};

// The same loader used by Windows, with an injected DER list: no OS store or
// network needed. Run on every platform so Linux also exercises the union.
static void testDefaultCaUnion() {
    using namespace tcx::tls::tls_internal;
    TlsServer dummy;
    check("default CA union: self-signed OS certificate", dummy.setup());
    if (g_fail) return;
    const vector<unsigned char> der(dummy.cert.raw.p,
                                   dummy.cert.raw.p + dummy.cert.raw.len);
    mbedtls_x509_crt bundle;
    mbedtls_x509_crt_init(&bundle);
    check("default CA union: initialized chain counts as empty", countCerts(&bundle) == 0);
    const char* pem = bundledCaPem();
    check("default CA union: bundle parses completely",
          mbedtls_x509_crt_parse(&bundle, reinterpret_cast<const unsigned char*>(pem),
                                 strlen(pem) + 1) == 0);
    const size_t bundledCount = countCerts(&bundle);
    check("default CA union: bundle is nonempty", bundledCount > 0);
    if (g_fail) {
        mbedtls_x509_crt_free(&bundle);
        return;
    }

    mbedtls_x509_crt anchors;
    mbedtls_x509_crt_init(&anchors);
    const auto counts = loadWindowsDefaultCAs(&anchors, {der});
    check("default CA union: one OS anchor loaded", counts.windowsRoot == 1);
    check("default CA union: all bundled anchors appended", counts.bundled == bundledCount);
    check("default CA union: OS + bundled count", countCerts(&anchors) == 1 + bundledCount);
    bool hasDummy = false, hasIsrg = false;
    for (auto* cert = &anchors; cert != nullptr; cert = cert->next) {
        if (cert->raw.len == der.size() && memcmp(cert->raw.p, der.data(), der.size()) == 0) {
            hasDummy = true;
        }
        char subject[512]{};
        mbedtls_x509_dn_gets(subject, sizeof(subject), &cert->subject);
        if (string(subject).find("CN=ISRG Root X1") != string::npos) hasIsrg = true;
    }
    check("default CA union: OS-only anchor retained", hasDummy);
    check("default CA union: bundle-only ISRG Root X1 retained", hasIsrg);
    mbedtls_x509_crt_free(&anchors);

    for (const vector<vector<unsigned char>>& os :
         {vector<vector<unsigned char>>{}, vector<vector<unsigned char>>{{0x00}}}) {
        mbedtls_x509_crt_init(&anchors);
        const auto fallback = loadWindowsDefaultCAs(&anchors, os);
        check("default CA union: absent/invalid OS anchors load zero", fallback.windowsRoot == 0);
        check("default CA union: absent/invalid OS store still gets bundle",
              fallback.bundled == bundledCount && countCerts(&anchors) == bundledCount);
        mbedtls_x509_crt_free(&anchors);
    }
    mbedtls_x509_crt_init(&anchors);
    const vector<unsigned char> duplicate(bundle.raw.p, bundle.raw.p + bundle.raw.len);
    const auto duplicates = loadWindowsDefaultCAs(&anchors, {duplicate});
    check("default CA union: duplicate OS/bundled root is harmless",
          duplicates.windowsRoot == 1 && duplicates.bundled == bundledCount &&
          countCerts(&anchors) == 1 + bundledCount);
    mbedtls_x509_crt_free(&anchors);
    mbedtls_x509_crt_free(&bundle);
}

static int peerSend(void* ctx, const unsigned char* buf, size_t len) {
    rawsocket_t fd = *static_cast<rawsocket_t*>(ctx);
    int n = static_cast<int>(::send(fd, reinterpret_cast<const char*>(buf),
                                    static_cast<int>(len), PEER_SEND_FLAGS));
    return n < 0 ? MBEDTLS_ERR_NET_SEND_FAILED : n;
}

static int peerRecv(void* ctx, unsigned char* buf, size_t len) {
    rawsocket_t fd = *static_cast<rawsocket_t*>(ctx);
    int n = static_cast<int>(::recv(fd, reinterpret_cast<char*>(buf),
                                    static_cast<int>(len), 0));
    if (n >= 0) return n;   // 0 = EOF
#ifdef _WIN32
    int err = WSAGetLastError();
    if (err == WSAETIMEDOUT || err == WSAEWOULDBLOCK) return MBEDTLS_ERR_SSL_WANT_READ;
#else
    if (errno == EAGAIN || errno == EWOULDBLOCK) return MBEDTLS_ERR_SSL_WANT_READ;
#endif
    return MBEDTLS_ERR_NET_RECV_FAILED;
}

// One accepted connection. Reads time out every 50 ms and are retried until
// the caller's deadline.
struct TlsPeer {
    rawsocket_t fd = kNoSocket;
    mbedtls_ssl_context ssl;

    TlsPeer() { mbedtls_ssl_init(&ssl); }
    ~TlsPeer() { reset(); mbedtls_ssl_free(&ssl); }
    TlsPeer(const TlsPeer&) = delete;
    TlsPeer& operator=(const TlsPeer&) = delete;

    void reset() {
        if (fd != kNoSocket) {
            TC_CLOSE(fd);
            fd = kNoSocket;
        }
        mbedtls_ssl_free(&ssl);
        mbedtls_ssl_init(&ssl);
    }

    // Accept the next connection and complete the server side of the handshake
    bool accept(rawsocket_t listener, mbedtls_ssl_config& conf, int ms) {
        reset();
        fd = acceptWithin(listener, ms);
        if (fd == kNoSocket) return false;
        setNoSigpipe(fd);
        setRecvTimeout(fd, 50);
        if (mbedtls_ssl_setup(&ssl, &conf) != 0) return false;
        mbedtls_ssl_set_bio(&ssl, &fd, peerSend, peerRecv, nullptr);
        const auto deadline = chrono::steady_clock::now() + chrono::milliseconds(ms);
        int ret;
        while ((ret = mbedtls_ssl_handshake(&ssl)) != 0) {
            if (ret != MBEDTLS_ERR_SSL_WANT_READ && ret != MBEDTLS_ERR_SSL_WANT_WRITE) return false;
            if (chrono::steady_clock::now() >= deadline) return false;
        }
        return true;
    }

    bool write(const string& msg) {
        size_t off = 0;
        while (off < msg.size()) {
            int n = mbedtls_ssl_write(&ssl, reinterpret_cast<const unsigned char*>(msg.data()) + off,
                                      msg.size() - off);
            if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) continue;
            if (n <= 0) return false;
            off += static_cast<size_t>(n);
        }
        return true;
    }

    // The client sent msg: read until exactly that arrived, or ms pass
    bool expect(const string& msg, int ms) {
        const auto deadline = chrono::steady_clock::now() + chrono::milliseconds(ms);
        string got;
        unsigned char buf[256];
        while (got.size() < msg.size() && chrono::steady_clock::now() < deadline) {
            int n = mbedtls_ssl_read(&ssl, buf, sizeof(buf));
            if (n > 0) {
                got.append(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
            } else if (n != MBEDTLS_ERR_SSL_WANT_READ && n != MBEDTLS_ERR_SSL_WANT_WRITE) {
                break;
            }
        }
        return got == msg;
    }

    // A clean close: close_notify, then the socket. The client sees a remote close.
    void closeNotify() {
        mbedtls_ssl_close_notify(&ssl);
        reset();
    }

    // Bytes that are not a TLS record, then close: the client's read fails
    // with a TLS error.
    void sendJunkAndClose() {
        const char junk[] = "this is not a TLS record";
        ::send(fd, junk, static_cast<int>(sizeof(junk) - 1), PEER_SEND_FLAGS);
        reset();
    }
};

// Each server finishes sending two NewSessionTickets before it writes any
// application data. Counting successful ticket callbacks and checking the
// negotiated version prevents a silent TLS 1.2 / ticket-free false positive.
// Reverting the client's ticket handling makes these receive checks fail:
// the first ticket is reported as a fatal read error before the payload.
static void testTls13Tickets() {
    g_phase = "TLS 1.3 session tickets";
    Client winsock;
    TlsServer server;
    const bool configured = server.setup(true);
    check("TLS 1.3 tickets: server configuration", configured);
    if (!configured) return;
    int port = 0;
    rawsocket_t listener = listenLoopback(port);
    check("TLS 1.3 tickets: loopback listener", listener != kNoSocket);
    if (listener == kNoSocket) return;

    const string payload = "application data after two session tickets";
    for (bool threads : {true, false}) {
        const string name = threads ? "TLS 1.3 tickets, threaded" : "TLS 1.3 tickets, polled";
        Client client;
        client.setVerifyNone();
        client.setUseThread(threads);
        atomic<int> errors{0}, lastError{0};
        mutex receivedMutex;
        string received;
        EventListener err = client.onError.listen([&](TcpErrorEventArgs& args) {
            lastError = args.errorCode;
            ++errors;
        });
        EventListener recv = client.onReceive.listen([&](TcpReceiveEventArgs& args) {
            lock_guard<mutex> lock(receivedMutex);
            received.append(args.data.begin(), args.data.end());
        });
        const int ticketsBefore = server.ticketsWritten;
        atomic<bool> stop{false}, serverOk{false};
        thread peerThread([&] {
            TlsPeer peer;
            serverOk = peer.accept(listener, server.conf, 5000) &&
                       string(mbedtls_ssl_get_version(&peer.ssl)) == "TLSv1.3" &&
                       server.ticketsWritten == ticketsBefore + 2 && peer.write(payload);
            waitFor(6000, [&] { return stop.load(); });
        });
        const bool started = client.connect("127.0.0.1", port);
        const bool delivered = waitFor(5000, [&] {
            if (!threads) client.processNetwork();
            lock_guard<mutex> lock(receivedMutex);
            return received == payload;
        });
        check((name + ": application data received").c_str(), started && delivered);
        check((name + ": TLS 1.3 stays connected without errors").c_str(),
              client.isConnected() && client.getTlsVersion() == "TLSv1.3" && errors == 0);
        client.disconnect();
        stop = true;
        peerThread.join();
        check((name + ": peer sent two tickets before data").c_str(), serverOk);
        if (errors) printf("  %s: TLS error code %d\n", name.c_str(), lastError.load());
    }

    // tcxWebSocket's own FakeServer is plaintext-only. Exercise its real wss
    // transport here, using the TLS-capable peer shared with the TLS tests.
    {
        tcx::websocket::Client ws;
        ws.setTlsVerifyNone();
        atomic<int> opens{0}, errors{0}, lastError{0};
        mutex receivedMutex;
        string received;
        EventListener open = ws.onOpen.listen([&] { ++opens; });
        EventListener err = ws.onError.listen([&](TcpErrorEventArgs& args) {
            lastError = args.errorCode;
            ++errors;
        });
        EventListener msg = ws.onMessage.listen([&](tcx::websocket::EventArgs& args) {
            lock_guard<mutex> lock(receivedMutex);
            received += args.message;
        });
        const int ticketsBefore = server.ticketsWritten;
        atomic<bool> stop{false}, serverOk{false};
        thread peerThread([&] {
            TlsPeer peer;
            string frame;
            frame.push_back(static_cast<char>(0x81)); // FIN, text, unmasked server frame
            frame.push_back(static_cast<char>(payload.size()));
            frame += payload;
            serverOk = peer.accept(listener, server.conf, 5000) &&
                       string(mbedtls_ssl_get_version(&peer.ssl)) == "TLSv1.3" &&
                       server.ticketsWritten == ticketsBefore + 2 &&
                       peer.write("HTTP/1.1 101 Switching Protocols\r\n\r\n") && peer.write(frame);
            waitFor(6000, [&] { return stop.load(); });
        });
        const bool started = ws.connect("wss://127.0.0.1:" + to_string(port) + "/");
        const bool delivered = waitFor(5000, [&] {
            lock_guard<mutex> lock(receivedMutex);
            return opens == 1 && received == payload;
        });
        check("wss TLS 1.3 tickets: upgrade and message received", started && delivered);
        check("wss TLS 1.3 tickets: stays open without errors", ws.isConnected() && errors == 0);
        ws.disconnect();
        stop = true;
        peerThread.join();
        check("wss TLS 1.3 tickets: peer sent two tickets before upgrade/data", serverOk);
        if (errors) printf("  wss TLS error code %d\n", lastError.load());
    }
    TC_CLOSE(listener);
}

// -----------------------------------------------------------------------------
// Scenario
// -----------------------------------------------------------------------------

static void scenario(vector<unique_ptr<tcx::tls::Client>>& keptClients) {
    // Constructed first: it also starts Winsock. Kept until the final thread
    // count in main(): the old receive threads that the onError and onConnect
    // reconnects below let go of must be joined by the client's later
    // connect() and disconnect() calls, not only by a destructor (#543).
    tcx::tls::Client& client = *keptClients.emplace_back(make_unique<tcx::tls::Client>());
    client.setVerifyNone();

    TlsServer server;
    check("TLS peer: key and certificate are set up", server.setup());
    int port = 0;
    rawsocket_t listener = listenLoopback(port);
    check("loopback listener is up", listener != kNoSocket);
    if (g_fail) bail();

    // --- setup failure before the handshake (#384) ---------------------------
    for (bool threads : {true, false}) {
        g_phase = "the TLS setup failure";
        const string name = threads ? "setup failure" : "setup failure, no threads";
        tcx::tls::Client setup;
        setup.setVerifyNone();
        setup.setUseThread(threads);
        setup.setHostname(std::string(300, 'a'));
        mutex evMutex;
        vector<string> evs;
        bool stoppedBeforeError = false;
        bool hostnameError = false;
        EventListener errSub = setup.onError.listen([&](TcpErrorEventArgs& e) {
            lock_guard<mutex> lock(evMutex);
            stoppedBeforeError = !setup.isConnected() && !setup.isConnecting();
            hostnameError = e.message.find("TLS hostname set failed: ") == 0 &&
                            e.errorCode == MBEDTLS_ERR_SSL_BAD_INPUT_DATA;
            evs.push_back("error");
        });
        EventListener conSub = setup.onConnect.listen([&](TcpConnectEventArgs& e) {
            lock_guard<mutex> lock(evMutex);
            evs.push_back(e.success ? "connected" : "failed");
        });
        check((name + ": connect() with an invalid hostname").c_str(),
              setup.connect("127.0.0.1", port));
        rawsocket_t failedPeer = acceptWithin(listener, 2000);
        check((name + ": the peer accepted TCP").c_str(), failedPeer != kNoSocket);
        if (g_fail) bail();
        check((name + ": failure reported").c_str(), waitFor(5000, [&] {
            if (!threads) events().update.notify();
            lock_guard<mutex> lock(evMutex);
            return evs.size() >= 2;
        }));
        if (g_fail) bail();
        {
            lock_guard<mutex> lock(evMutex);
            check((name + ": stopped before hostname error").c_str(),
                  stoppedBeforeError && hostnameError);
            check((name + ": onError then onConnect(false) once").c_str(),
                  evs == vector<string>{"error", "failed"});
        }
        check((name + ": disconnected without disconnect()").c_str(),
              !setup.isConnected() && !setup.isConnecting());
        setRecvTimeout(failedPeer, 2000);
        char byte;
        check((name + ": peer observes the closed socket").c_str(),
              ::recv(failedPeer, &byte, 1, 0) == 0);
        TC_CLOSE(failedPeer);
        if (g_fail) bail();

        // connect() joins the previous receive thread itself. No explicit
        // disconnect() hides a setup failure that left work pending.
        setup.setHostname("localhost");
        check((name + ": reconnect() with a valid hostname").c_str(),
              setup.connect("127.0.0.1", port));
        if (g_fail) bail();
        TlsPeer recovered;
        bool handshook = false;
        thread acceptThread([&] { handshook = recovered.accept(listener, server.conf, 5000); });
        const bool connected = waitFor(5000, [&] {
            if (!threads) events().update.notify();
            lock_guard<mutex> lock(evMutex);
            return evs.size() >= 3;
        });
        acceptThread.join();
        check((name + ": valid hostname completes TLS").c_str(),
              connected && handshook && setup.isConnected());
        setup.disconnect(); // join before checking the complete event sequence
        {
            lock_guard<mutex> lock(evMutex);
            check((name + ": no duplicate failure after reconnect").c_str(),
                  evs == vector<string>{"error", "failed", "connected"});
        }
        if (g_fail) bail();
    }

    // Everything the client receives, from its receive thread
    mutex rxMutex;
    string received;
    EventListener rxSub = client.onReceive.listen([&](TcpReceiveEventArgs& e) {
        lock_guard<mutex> lock(rxMutex);
        received.append(e.data.begin(), e.data.end());
    });

    // The peer sends msg; the client must receive exactly that
    auto peerToClient = [&](TlsPeer& p, const string& msg) {
        {
            lock_guard<mutex> lock(rxMutex);
            received.clear();
        }
        if (!p.write(msg)) return false;
        return waitFor(3000, [&] {
            lock_guard<mutex> lock(rxMutex);
            return received == msg;
        });
    };
    auto isConnected = [&] { return client.isConnected(); };

    // --- first connection ---------------------------------------------------
    TlsPeer peer;
    check("initial connect()", client.connect("127.0.0.1", port));
    check("TLS peer completes the handshake", peer.accept(listener, server.conf, 5000));
    check("client is connected", waitFor(3000, isConnected));
    if (g_fail) bail();
    check("data reaches the peer", client.send("hello") && peer.expect("hello", 3000));
    check("the client receives the peer's data", peerToClient(peer, "hello back"));
    if (g_fail) bail();

    // --- reconnect after the peer ended the connection, repeatedly -----------
    // Even rounds: close_notify (the remote-close branch). Odd rounds: junk
    // (the TLS-error branch).
    const int rounds = 10;
    bool noticed = true, reconnected = true, handshook = true, connectedAgain = true,
         delivered = true;
#ifdef __linux__
    int fdsAfterFirst = -1, fdsAfterLast = -1;
#endif
    for (int i = 0; i < rounds; ++i) {
        if (i % 2 == 0) {
            peer.closeNotify();
        } else {
            peer.sendJunkAndClose();
        }
        if (!waitFor(3000, [&] { return !client.isConnected(); })) { noticed = false; break; }

        if (!client.connect("127.0.0.1", port)) { reconnected = false; break; }
        if (!peer.accept(listener, server.conf, 5000)) { handshook = false; break; }
        if (!waitFor(3000, isConnected)) { connectedAgain = false; break; }
        const string msg = "ping " + to_string(i);
        if (!client.send(msg) || !peer.expect(msg, 3000)) { delivered = false; break; }

#ifdef __linux__
        const int fds = countEntries("/proc/self/fd");
        if (i == 0) fdsAfterFirst = fds;
        fdsAfterLast = fds;
#endif
    }
    check("client notices each close_notify / TLS error", noticed);
    check("connect() after the peer ended it succeeds (10 rounds)", reconnected);
    check("TLS peer completes every new handshake", handshook);
    check("client is connected after every reconnect", connectedAgain);
    check("data reaches the peer after every reconnect", delivered);
    if (g_fail) bail();

#ifdef __linux__
    printf("  (open descriptors: %d after the first reconnect, %d after the last)\n",
           fdsAfterFirst, fdsAfterLast);
    check("reconnecting leaks no descriptors", fdsAfterLast <= fdsAfterFirst);
#else
    printf("%-60s %s\n", "reconnecting leaks no descriptors", "SKIP (counted on Linux)");
#endif
    check("the client receives the peer's data", peerToClient(peer, "after the reconnects"));
    if (g_fail) bail();

    // --- disconnect() with an auto-reconnect listener attached ---------------
    // The usual auto-reconnect: an inline onDisconnect listener that reconnects
    // unless the app itself disconnected. disconnect()'s shutdown() wakes the
    // receive thread with EOF, which it must not report as a remote close.
    mutex reasonsMutex;
    vector<string> reasons;
    atomic<int> autoReconnects{0};
    auto autoReconnect = [&](tcx::tls::Client* c) {
        return c->onDisconnect.listen([&, c](TcpDisconnectEventArgs& e) {
            {
                lock_guard<mutex> lock(reasonsMutex);
                reasons.push_back(e.reason);
            }
            if (e.reason != "Disconnected by client") {
                ++autoReconnects;
                c->connect("127.0.0.1", port);
            }
        });
    };
    // A connection the client should not have made. Waiting for it is also
    // the grace period for a late onDisconnect from a stray receive thread.
    auto strayConnection = [&] {
        rawsocket_t stray = acceptWithin(listener, 300);
        if (stray == kNoSocket) return false;
        TC_CLOSE(stray);
        return true;
    };

    EventListener autoSub = autoReconnect(&client);
    thread([&] { client.disconnect(); }).join();   // not the receive thread
    const bool strayAfterDisconnect = strayConnection();
    {
        lock_guard<mutex> lock(reasonsMutex);
        check("auto-reconnect: disconnect() reports one onDisconnect",
              reasons.size() == 1);
        check("auto-reconnect: it says \"Disconnected by client\"",
              reasons.size() == 1 && reasons[0] == "Disconnected by client");
    }
    check("auto-reconnect: disconnect() does not reconnect",
          autoReconnects == 0 && !strayAfterDisconnect);
    check("auto-reconnect: the client is left disconnected", !client.isConnected());
    autoSub.disconnect();
    peer.reset();
    if (g_fail) bail();

    // --- a reconnect from the "Disconnected by client" onDisconnect ----------
    // disconnect() fires onDisconnect inline on the calling thread, and this
    // listener reconnects even then: its connect() starts a new handshake on
    // the SSL context. disconnect() used to reset that context after the
    // notification, freeing it under the new receive thread. The listener
    // waits a little after its connect(), as one that goes on with other work
    // would: by then the new handshake is under way (its ClientHello sent).
    check("by-client reconnect: connect()", client.connect("127.0.0.1", port));
    check("by-client reconnect: TLS peer completes the handshake",
          peer.accept(listener, server.conf, 5000));
    check("by-client reconnect: client is connected", waitFor(3000, isConnected));
    if (g_fail) bail();
    atomic<bool> byClientArmed{true};
    atomic<int> byClientReconnect{-1};   // -1 not run, 0 connect() failed, 1 ok
    EventListener byClientSub = client.onDisconnect.listen([&](TcpDisconnectEventArgs&) {
        if (byClientArmed.exchange(false)) {
            byClientReconnect = client.connect("127.0.0.1", port) ? 1 : 0;
            this_thread::sleep_for(chrono::milliseconds(200));
        }
    });
    client.disconnect();
    byClientSub.disconnect();
    check("by-client reconnect: the listener's connect() returned true",
          byClientReconnect == 1);
    check("by-client reconnect: TLS peer completes the new handshake",
          peer.accept(listener, server.conf, 5000));
    check("by-client reconnect: client is connected again", waitFor(3000, isConnected));
    if (g_fail) bail();
    check("by-client reconnect: data reaches the peer",
          client.send("reconnected") && peer.expect("reconnected", 3000));
    check("by-client reconnect: the client receives the peer's data",
          peerToClient(peer, "welcome again"));
    client.disconnect();
    peer.reset();
    if (g_fail) bail();

    // --- a reconnect from onConnect(true) ------------------------------------
    // onConnect fires on the receive thread right after the handshake, before
    // its receive loop. This listener reconnects and then waits until the new
    // connection's handshake is done. The old thread took its generation only
    // after onConnect returned, so it took the new one and went on reading
    // the new connection next to the new receive thread. It also has to stop
    // before the receive section at all: that resizes the receive buffer when
    // the size changed, which reallocates the buffer the new thread is blocked
    // reading into (its data then lands in freed memory, and it reports the
    // new, empty buffer). So the listener changes the size before returning.
#ifdef __linux__
    const int threadsBeforeOnConnect = countEntries("/proc/self/task");
#endif
    atomic<bool> onConnectArmed{true}, onConnectListenerDone{false};
    atomic<int> onConnectReconnect{-1};   // -1 not run, 0 connect() failed, 1 ok
    EventListener onConnectSub = client.onConnect.listen([&](TcpConnectEventArgs& e) {
        if (e.success && onConnectArmed.exchange(false)) {
            onConnectReconnect = client.connect("127.0.0.1", port) ? 1 : 0;
            waitFor(3000, [&] { return client.isConnected(); });
            // Let the new receive thread block in its read, then change the size
            this_thread::sleep_for(chrono::milliseconds(300));
            client.setReceiveBufferSize(4 * 65536);   // growing reallocates
            onConnectListenerDone = true;
        }
    });
    check("onConnect reconnect: connect()", client.connect("127.0.0.1", port));
    check("onConnect reconnect: TLS peer completes the handshake",
          peer.accept(listener, server.conf, 5000));
    check("onConnect reconnect: TLS peer completes the new handshake",
          peer.accept(listener, server.conf, 5000));
    check("onConnect reconnect: the listener's connect() returned true",
          waitFor(3000, [&] { return onConnectReconnect.load() == 1; }));
    check("onConnect reconnect: the listener returned",
          waitFor(5000, [&] { return onConnectListenerDone.load(); }));
    onConnectSub.disconnect();
    check("onConnect reconnect: client is connected", waitFor(3000, isConnected));
    if (g_fail) bail();
    check("onConnect reconnect: data reaches the peer",
          client.send("after onConnect") && peer.expect("after onConnect", 3000));
    check("onConnect reconnect: the client receives the peer's data",
          peerToClient(peer, "onConnect pong"));
#ifdef __linux__
    int threadsAfterOnConnect = -1;
    waitFor(1000, [&] {
        threadsAfterOnConnect = countEntries("/proc/self/task");
        return threadsAfterOnConnect <= threadsBeforeOnConnect + 2;
    });
    printf("  (threads: %d before connect(), %d after; one receive and one writer thread expected)\n",
           threadsBeforeOnConnect, threadsAfterOnConnect);
    check("onConnect reconnect: the old receive thread stopped",
          threadsAfterOnConnect <= threadsBeforeOnConnect + 2);
#else
    printf("%-60s %s\n", "onConnect reconnect: the old receive thread stopped",
           "SKIP (counted on Linux)");
#endif
    client.disconnect();
    client.setReceiveBufferSize(65536);   // back to the default
    peer.reset();
    if (g_fail) bail();

    // --- connect() elsewhere while connected, with a listener that reconnects -
    // connect() on a connected client first disconnects, and this listener,
    // which reconnects on every onDisconnect, reconnects to the old peer from
    // inside that call; its receive thread starts a handshake there, which no
    // one answers. connect() then closes that connection again, silently, and
    // must not wait for that handshake: it used to join the thread before
    // shutting the socket down, which hung, and a thread left running there
    // raced connect() on the same std::thread (join against detach).
    int portB = 0;
    rawsocket_t listenerB = listenLoopback(portB);
    check("connect(B): second TLS listener is up", listenerB != kNoSocket);
    check("connect(B): connect() to the first peer", client.connect("127.0.0.1", port));
    check("connect(B): TLS peer completes the handshake", peer.accept(listener, server.conf, 5000));
    check("connect(B): client is connected", waitFor(3000, isConnected));
    if (g_fail) bail();
    mutex everyMutex;
    vector<string> everyReasons;
    EventListener everySub = client.onDisconnect.listen([&](TcpDisconnectEventArgs& e) {
        {
            lock_guard<mutex> lock(everyMutex);
            everyReasons.push_back(e.reason);
        }
        client.connect("127.0.0.1", port);
        // As a listener that goes on with other work would: by then the
        // new receive thread is blocked in its handshake
        this_thread::sleep_for(chrono::milliseconds(200));
    });
    atomic<int> errorsDuringSwitch{0};
    EventListener switchErrSub = client.onError.listen([&](TcpErrorEventArgs&) {
        ++errorsDuringSwitch;
    });
#ifdef __linux__
    const int fdsBeforeSwitch = countEntries("/proc/self/fd");
    const int threadsBeforeSwitch = countEntries("/proc/self/task");
#endif
    bool switchOk = false;
    check("connect(B): connect() finishes within 10 s",
          completesWithin(10000, [&] { switchOk = client.connect("127.0.0.1", portB); }));
    if (g_fail) bail();
    everySub.disconnect();
    check("connect(B): connect() returns true", switchOk);
    {
        lock_guard<mutex> lock(everyMutex);
        check("connect(B): one onDisconnect, \"Disconnected by client\"",
              everyReasons.size() == 1 && everyReasons[0] == "Disconnected by client");
    }
    TlsPeer peerB;
    check("connect(B): the new TLS peer completes the handshake",
          peerB.accept(listenerB, server.conf, 5000));
    check("connect(B): client is connected to the new peer", waitFor(3000, isConnected));
    if (g_fail) bail();
    check("connect(B): data reaches the new peer",
          client.send("moved") && peerB.expect("moved", 3000));
    check("connect(B): the client receives the new peer's data", peerToClient(peerB, "hello from B"));
    check("connect(B): no onError while switching", errorsDuringSwitch == 0);
    switchErrSub.disconnect();

    // The listener's connection reached the first listener (its handshake
    // unanswered), and the client has closed it again
    rawsocket_t overruled = acceptWithin(listener, 2000);
    bool overruledClosed = false;
    if (overruled != kNoSocket) {
        setRecvTimeout(overruled, 2000);
        char buf[512];
        int n;
        while ((n = static_cast<int>(::recv(overruled, buf, sizeof(buf), 0))) > 0) {}
        overruledClosed = n == 0;   // EOF after its ClientHello, not a timeout
        TC_CLOSE(overruled);
    }
    check("connect(B): the listener's connection is closed again",
          overruled != kNoSocket && overruledClosed);
    rawsocket_t extra = acceptWithin(listener, 300);
    check("connect(B): no further reconnect to the first peer", extra == kNoSocket);
    if (extra != kNoSocket) TC_CLOSE(extra);
    peer.reset();   // the first connection, which the client closed
    if (g_fail) bail();
#ifdef __linux__
    int fdsAfterSwitch = -1, threadsAfterSwitch = -1;
    waitFor(1000, [&] {
        fdsAfterSwitch = countEntries("/proc/self/fd");
        threadsAfterSwitch = countEntries("/proc/self/task");
        return fdsAfterSwitch <= fdsBeforeSwitch && threadsAfterSwitch <= threadsBeforeSwitch;
    });
    printf("  (descriptors: %d before, %d after; threads: %d before, %d after)\n",
           fdsBeforeSwitch, fdsAfterSwitch, threadsBeforeSwitch, threadsAfterSwitch);
    check("connect(B): no descriptor or thread left over",
          fdsAfterSwitch <= fdsBeforeSwitch && threadsAfterSwitch <= threadsBeforeSwitch);
#else
    printf("%-60s %s\n", "connect(B): no descriptor or thread left over", "SKIP (counted on Linux)");
#endif
    client.disconnect();
    peerB.reset();
    TC_CLOSE(listenerB);
    if (g_fail) bail();

    // --- destroying a client with a reconnecting listener attached ----------
    // The destructor disconnects without onDisconnect. This listener reconnects
    // on every onDisconnect, "Disconnected by client" included: told by the
    // destructor, it would reconnect a client that is going away. Nor may the
    // receive thread report the EOF of the destructor's own shutdown().
    auto doomed = make_unique<tcx::tls::Client>();
    doomed->setVerifyNone();
    check("destroyed client: connect()", doomed->connect("127.0.0.1", port));
    check("destroyed client: TLS peer completes the handshake",
          peer.accept(listener, server.conf, 5000));
    check("destroyed client: client is connected",
          waitFor(3000, [&] { return doomed->isConnected(); }));
    if (g_fail) bail();
    // Data from the peer puts the receive thread in its receive loop, blocked
    // in a read by the time the destructor runs, as it is in a live app
    atomic<bool> doomedReceived{false};
    EventListener doomedRx = doomed->onReceive.listen([&](TcpReceiveEventArgs&) {
        doomedReceived = true;
    });
    check("destroyed client: the client receives the peer's data",
          peer.write("hi") && waitFor(3000, [&] { return doomedReceived.load(); }));
    if (g_fail) bail();
    atomic<int> doomedDisconnects{0};
    tcx::tls::Client* doomedPtr = doomed.get();
    EventListener doomedSub = doomed->onDisconnect.listen([&, doomedPtr](TcpDisconnectEventArgs&) {
        ++doomedDisconnects;
        doomedPtr->connect("127.0.0.1", port);
    });
    check("destroyed client: the destructor finishes within 5 s",
          completesWithin(5000, [&] { doomed.reset(); }));
    if (g_fail) bail();
    const bool strayAfterDestroy = strayConnection();
    check("destroyed client: no onDisconnect from the destructor", doomedDisconnects == 0);
    check("destroyed client: no reconnect after destruction", !strayAfterDestroy);
    // doomedSub and doomedRx outlive their Events: disconnecting them is a no-op
    peer.reset();
    if (g_fail) bail();

    // --- a failed handshake, then a reconnect from onError -------------------
    // The first peer accepts TCP but is not TLS: it closes at once, and the
    // client's handshake fails. A plain onError listener then reconnects to
    // the TLS peer from the receive thread. The failed connection has to be
    // gone before onError fires; tearing it down afterwards took the new
    // connection with it.
    int plainPort = 0;
    rawsocket_t plainListener = listenLoopback(plainPort);
    check("plain (not TLS) listener is up", plainListener != kNoSocket);
    if (g_fail) bail();

    atomic<bool> errArmed{true};
    atomic<int> errReconnect{-1};   // -1 not run, 0 connect() failed, 1 ok
    EventListener errSub = client.onError.listen([&](TcpErrorEventArgs& e) {
        if (e.message.find("handshake") != string::npos && errArmed.exchange(false)) {
            errReconnect = client.connect("127.0.0.1", port) ? 1 : 0;
        }
    });
    atomic<int> connectFailures{0};
    EventListener failSub = client.onConnect.listen([&](TcpConnectEventArgs& e) {
        if (!e.success) ++connectFailures;
    });

    check("handshake failure: connect() to the plain peer", client.connect("127.0.0.1", plainPort));
    rawsocket_t plainPeer = acceptWithin(plainListener, 2000);
    check("handshake failure: the plain peer accepted", plainPeer != kNoSocket);
    if (plainPeer != kNoSocket) TC_CLOSE(plainPeer);   // the handshake fails
    if (g_fail) bail();
    check("handshake failure: onError reconnected (connect() true)",
          waitFor(5000, [&] { return errReconnect.load() == 1; }));
    check("handshake failure: TLS peer completes the new handshake",
          peer.accept(listener, server.conf, 5000));
    check("handshake failure: client is connected", waitFor(3000, isConnected));
    // The failed attempt was replaced by the listener's: it reports no
    // onConnect(false), which would have fired right after onError returned
    this_thread::sleep_for(chrono::milliseconds(300));
    check("handshake failure: no onConnect(false) for the replaced attempt",
          connectFailures.load() == 0);
    errSub.disconnect();
    failSub.disconnect();
    if (g_fail) bail();
    check("handshake failure: data reaches the peer afterwards",
          client.send("after the failed handshake") &&
          peer.expect("after the failed handshake", 3000));
    check("handshake failure: the client receives the peer's data",
          peerToClient(peer, "welcome"));
    if (g_fail) bail();

    // --- a refused connect(), then a reconnect from onError ------------------
    // connect() notified onError and only then closed the failed socket. An
    // onError listener that reconnects has replaced the socket by then: the
    // close after it returned shut the listener's new connection, in the
    // middle of its handshake.
    const int refusedPort = refusingPort();
    check("refused connect(): a refusing port is free", refusedPort != 0);
    if (g_fail) bail();
    atomic<bool> refusedArmed{true};
    atomic<int> refusedReconnect{-1};   // -1 not run, 0 connect() failed, 1 ok
    EventListener refusedErrSub = client.onError.listen([&](TcpErrorEventArgs&) {
        if (refusedArmed.exchange(false)) {
            refusedReconnect = client.connect("127.0.0.1", port) ? 1 : 0;
        }
    });
    check("refused connect(): returns false", !client.connect("127.0.0.1", refusedPort));
    refusedErrSub.disconnect();
    check("refused connect(): onError's connect() returned true",
          refusedReconnect == 1);
    check("refused connect(): TLS peer completes the new handshake",
          peer.accept(listener, server.conf, 5000));
    check("refused connect(): client is connected", waitFor(3000, isConnected));
    if (g_fail) bail();
    check("refused connect(): data reaches the peer",
          client.send("still here") && peer.expect("still here", 3000));
    check("refused connect(): the client receives the peer's data",
          peerToClient(peer, "so am I"));
    client.disconnect();
    peer.reset();
    if (g_fail) bail();

    // --- a failed handshake with no reconnect --------------------------------
    // Nothing replaces the failed attempt: it reports onConnect(false) once.
    {
        tcx::tls::Client hc;
        hc.setVerifyNone();
        atomic<int> hcFailures{0}, hcSuccesses{0};
        EventListener hcSub = hc.onConnect.listen([&](TcpConnectEventArgs& e) {
            if (e.success) ++hcSuccesses; else ++hcFailures;
        });
        check("handshake failure, no reconnect: connect() to the plain peer",
              hc.connect("127.0.0.1", plainPort));
        rawsocket_t hcPeer = acceptWithin(plainListener, 2000);
        check("handshake failure, no reconnect: the plain peer accepted", hcPeer != kNoSocket);
        if (hcPeer != kNoSocket) TC_CLOSE(hcPeer);   // the handshake fails
        if (g_fail) bail();
        check("handshake failure, no reconnect: onConnect(false) is reported",
              waitFor(5000, [&] { return hcFailures.load() > 0; }));
        this_thread::sleep_for(chrono::milliseconds(100));
        check("handshake failure, no reconnect: exactly one onConnect(false)",
              hcFailures.load() == 1 && hcSuccesses.load() == 0);
        check("handshake failure, no reconnect: client is not connected", !hc.isConnected());
        if (g_fail) bail();
    }

    // --- connectAsync(): a refused attempt, then a reconnect from onError ----
    // The refused attempt runs on the connect thread; its onError listener
    // connects to the TLS peer, whose handshake fires onConnect(true). The
    // replaced attempt reports no onConnect(false), before or after that.
    {
        tcx::tls::Client ac;
        ac.setVerifyNone();
        mutex acMutex;
        string acEvents;   // "T" / "F" per onConnect, in the order they fired
        EventListener acConnSub = ac.onConnect.listen([&](TcpConnectEventArgs& e) {
            lock_guard<mutex> lock(acMutex);
            acEvents += e.success ? "T" : "F";
        });
        auto acSnapshot = [&] {
            lock_guard<mutex> lock(acMutex);
            return acEvents;
        };
        atomic<bool> acArmed{true}, acListenerDone{false};
        atomic<int> acReconnect{-1};   // -1 not run, 0 connect() failed, 1 ok
        EventListener acErrSub = ac.onError.listen([&](TcpErrorEventArgs&) {
            if (acArmed.exchange(false)) {
                acReconnect = ac.connect("127.0.0.1", port) ? 1 : 0;
                acListenerDone = true;
            }
        });
        ac.connectAsync("127.0.0.1", refusedPort);
        check("connectAsync() onError reconnect: listener's connect() is true",
              waitFor(5000, [&] { return acListenerDone.load(); }) && acReconnect == 1);
        check("connectAsync() onError reconnect: TLS peer completes the handshake",
              peer.accept(listener, server.conf, 5000));
        check("connectAsync() onError reconnect: client is connected",
              waitFor(3000, [&] { return ac.isConnected(); }));
        this_thread::sleep_for(chrono::milliseconds(300));
        const string seen = acSnapshot();
        printf("  (onConnect: \"%s\", T = true, F = false)\n", seen.c_str());
        check("connectAsync() onError reconnect: onConnect(true) only, once", seen == "T");
        if (g_fail) bail();
        check("connectAsync() onError reconnect: data reaches the peer",
              ac.send("async rescued") && peer.expect("async rescued", 3000));
        acErrSub.disconnect();
        ac.disconnect();
        peer.reset();
        if (g_fail) bail();
    }

    // --- onReceive disconnects, the main thread reconnects without threads ---
    // An onReceive listener calls disconnect(), which lets go of its receive
    // thread, and the main thread reconnects with setUseThread(false). That
    // reconnect did not bump the generation, so the old thread, back from its
    // listener, went on driving the new connection next to the update event:
    // the pending connect and the handshake on the same SSL context from two
    // threads, for as long as the client lived.
    {
        // Kept until main() checks the final thread count: the old receive thread that the
        // listener's disconnect() lets go of must be joined by the client's
        // later connect() (#543). That connect() waits for the listener
        // first, so the listener's wait below runs out (3 s).
        tcx::tls::Client& bn = *keptClients.emplace_back(make_unique<tcx::tls::Client>());
        bn.setVerifyNone();
#ifdef __linux__
        const int threadsBaseline = countEntries("/proc/self/task");
#endif
        atomic<bool> byeArmed{true}, byeDisconnected{false}, mainReconnected{false};
        mutex bnMutex;
        string bnReceived;
        EventListener bnRxSub = bn.onReceive.listen([&](TcpReceiveEventArgs& e) {
            const string d(e.data.begin(), e.data.end());
            if (d == "bye" && byeArmed.exchange(false)) {
                t_byeThread = true;
                bn.disconnect();
                byeDisconnected = true;
                waitFor(3000, [&] { return mainReconnected.load(); });
                return;
            }
            lock_guard<mutex> lock(bnMutex);
            bnReceived += d;
        });
        check("bye, no threads: connect()", bn.connect("127.0.0.1", port));
        check("bye, no threads: TLS peer completes the handshake",
              peer.accept(listener, server.conf, 5000));
        check("bye, no threads: client is connected",
              waitFor(3000, [&] { return bn.isConnected(); }));
        if (g_fail) bail();
        check("bye, no threads: the onReceive listener disconnected",
              peer.write("bye") && waitFor(3000, [&] { return byeDisconnected.load(); }));
        peer.reset();
        if (g_fail) bail();

        atomic<int> connects{0}, connectsOnOldThread{0};
        EventListener bnConnSub = bn.onConnect.listen([&](TcpConnectEventArgs& e) {
            if (e.success) {
                ++connects;
                if (t_byeThread) ++connectsOnOldThread;
            }
        });
        bn.setUseThread(false);
        const bool pendingOrDone = bn.connect("127.0.0.1", port);
        mainReconnected = true;
        check("bye, no threads: the main thread's connect()", pendingOrDone);
        // The peer's handshake runs on a helper thread while this thread
        // pumps the update event, as the app's frame loop would
        atomic<bool> serverDone{false}, serverOk{false};
        thread handshaker([&] {
            serverOk = peer.accept(listener, server.conf, 5000);
            serverDone = true;
        });
        const bool pumped = waitFor(6000, [&] {
            events().update.notify();
            return serverDone.load() && bn.isConnected();
        });
        handshaker.join();
        check("bye, no threads: TLS peer completes the new handshake", serverOk.load());
        check("bye, no threads: connected, driven by the update event", pumped);
        check("bye, no threads: onConnect once, not on the old thread",
              connects == 1 && connectsOnOldThread == 0);
        if (g_fail) bail();
        check("bye, no threads: data reaches the peer",
              bn.send("pumped") && peer.expect("pumped", 3000));
        peer.write("pong");
        check("bye, no threads: the client receives the peer's data",
              waitFor(3000, [&] {
                  events().update.notify();
                  lock_guard<mutex> lock(bnMutex);
                  return bnReceived == "pong";
              }));
#ifdef __linux__
        int threadsAfterBye = -1;
        waitFor(1000, [&] {
            events().update.notify();
            threadsAfterBye = countEntries("/proc/self/task");
            return threadsAfterBye <= threadsBaseline;
        });
        printf("  (threads: %d before connect(), %d after; no receive thread expected)\n",
               threadsBaseline, threadsAfterBye);
        check("bye, no threads: the old receive thread stopped", threadsAfterBye <= threadsBaseline);
#else
        printf("%-60s %s\n", "bye, no threads: the old receive thread stopped", "SKIP (counted on Linux)");
#endif
        bn.disconnect();
        peer.reset();
        if (g_fail) bail();
    }

    // --- destroying a client while it reports a failed handshake -------------
    // onError runs on the receive thread. That thread used to detach itself
    // (through disconnect()) before notifying, so the destructor did not wait
    // for it and freed the client under the listener. The listener here does
    // not reconnect; it only takes a while, and the client is destroyed
    // meanwhile. The destructor has to wait for it.
    auto victim = make_unique<tcx::tls::Client>();
    victim->setVerifyNone();
    atomic<bool> inError{false}, errorListenerDone{false};
    EventListener victimErr = victim->onError.listen([&](TcpErrorEventArgs&) {
        inError = true;
        this_thread::sleep_for(chrono::milliseconds(300));
        errorListenerDone = true;
    });
    check("destroyed mid-onError: connect() to the plain peer",
          victim->connect("127.0.0.1", plainPort));
    rawsocket_t victimPeer = acceptWithin(plainListener, 2000);
    check("destroyed mid-onError: the plain peer accepted", victimPeer != kNoSocket);
    if (victimPeer != kNoSocket) TC_CLOSE(victimPeer);   // the handshake fails
    check("destroyed mid-onError: onError runs",
          waitFor(3000, [&] { return inError.load(); }));
    if (g_fail) bail();
    bool doneWhenDestroyed = false;
    check("destroyed mid-onError: the destructor finishes in 5 s",
          completesWithin(5000, [&] {
              victim.reset();
              doneWhenDestroyed = errorListenerDone.load();
          }));
    check("destroyed mid-onError: the destructor waited for onError",
          doneWhenDestroyed);
    if (g_fail) bail();
    // victimErr outlives its Event: disconnecting it is a no-op

    // A failed TCP connect reports on its connect worker. The base must keep
    // the TLS transport alive after the derived handle is destroyed there.
    {
        int refusedPort = 0;
        rawsocket_t reserved = listenLoopback(refusedPort);
        check("async TLS self-destroy: reserve loopback port", reserved != kNoSocket);
        if (g_fail) bail();
        TC_CLOSE(reserved);
        auto pending = make_unique<tcx::tls::Client>();
        pending->setVerifyNone();
        atomic<bool> destroyed{false};
        atomic<int> staleResults{0};
        EventListener connected = pending->onConnect.listen([&](TcpConnectEventArgs&) { ++staleResults; });
        EventListener failed = pending->onError.listen([&](TcpErrorEventArgs&) {
            pending.reset();
            destroyed = true;
        });
        pending->connectAsync("127.0.0.1", refusedPort);
        check("async TLS self-destroy: connect worker returns after handle destruction",
              waitFor(5000, [&] { return destroyed.load(); }));
        check("async TLS self-destroy: no result after destruction", staleResults == 0);
        if (g_fail) bail();
    }

    // #261: cancellation must precede resetting/freeing the TLS state.
    for (int i = 0; i < 20; ++i) {
        auto pending = make_unique<tcx::tls::Client>();
        pending->setVerifyNone();
        pending->setHandshakeTimeout(0);
        pending->connectAsync("127.0.0.1", plainPort);
        rawsocket_t accepted = acceptWithin(plainListener, 5000);
        check("async TLS: silent peer accepted", accepted != kNoSocket);
        check("async TLS: handshake is connecting", pending->isConnecting());
        if (i % 2 == 0) {
            pending.reset();
        } else {
            pending->disconnect();
            check("async TLS disconnect leaves no attempt", !pending->isConnected() && !pending->isConnecting());
            pending.reset();
        }
        if (accepted != kNoSocket) TC_CLOSE(accepted);
    }
    for (int i = 0; i < 100; ++i) {
        auto pending = make_unique<tcx::tls::Client>();
        pending->setVerifyNone();
        pending->connectAsync("127.0.0.1", plainPort);
        pending.reset();
    }
    // Drain any TCP attempts that completed just before their cancellation.
    for (;;) {
#ifdef _WIN32
        fd_set ready;
        FD_ZERO(&ready); FD_SET(plainListener, &ready);
        timeval tv{};
        if (select(0, &ready, nullptr, nullptr, &tv) <= 0) break;
#else
        pollfd ready{plainListener, POLLIN, 0};
        if (poll(&ready, 1, 0) <= 0) break;
#endif
        rawsocket_t accepted = ::accept(plainListener, nullptr, nullptr);
        if (accepted == kNoSocket) break;
        TC_CLOSE(accepted);
    }
    check("async TLS immediate destruction completes", true);

#ifdef __linux__
    // As in core's tcpClientConnect fixture, a full accept queue leaves TCP
    // pending. Exercise tcx::tls::Client's inherited deadline before TLS can start.
    {
        int fullPort = 0;
        rawsocket_t full = listenLoopback(fullPort, 0);
        check("TLS TCP timeout: listener created", full != kNoSocket);
        if (g_fail) bail();
        rawsocket_t filler = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        address.sin_port = htons(static_cast<uint16_t>(fullPort));
        check("TLS TCP timeout: fill accept queue",
              ::connect(filler, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
        if (g_fail) bail();
        for (bool threads : {true, false}) {
            tcx::tls::Client pending;
            pending.setUseThread(threads);
            pending.setConnectTimeout(0.5f);
            pending.setHandshakeTimeout(0);
            atomic<int> errors{0}, failures{0};
            auto error = pending.onError.listen([&](TcpErrorEventArgs&) { ++errors; });
            auto connected = pending.onConnect.listen([&](TcpConnectEventArgs& e) {
                if (!e.success) ++failures;
            });
            pending.connectAsync("127.0.0.1", fullPort);
            check("TLS TCP timeout: failure delivered", waitFor(5000, [&] {
                if (!threads) pending.processNetwork();
                return failures == 1;
            }));
            pending.disconnect();
            check("TLS TCP timeout: one error and no connection",
                  errors == 1 && failures == 1 && !pending.isConnected() && !pending.isConnecting());
            if (g_fail) bail();
        }
        TC_CLOSE(filler);
        TC_CLOSE(full);
    }
#endif

    // #261: one send path, including TLS WANT_READ/WANT_WRITE and idle timeout.
    for (bool threads : {true, false}) {
        tcx::tls::Client sender;
        sender.setVerifyNone();
        sender.setUseThread(threads);
        sender.setSendTimeout(0.5f);
        atomic<int> sendErrors{0}, sendCompletions{0};
        atomic<bool> sendTimedOut{false};
        atomic<SendError> result{SendError::None};
        auto err = sender.onError.listen([&](TcpErrorEventArgs& e) {
            sendTimedOut = e.message.find("timed out") != string::npos;
            ++sendErrors;
        });
        auto completion = sender.onSendComplete.listen([&](TcpSendCompleteEventArgs& e) {
            result = e.error;
            ++sendCompletions;
        });
        check("TLS send timeout: connect", sender.connect("127.0.0.1", port));
        TlsPeer nonReader;
        atomic<bool> serverDone{false}, serverOk{false};
        thread handshaker([&] {
            serverOk = nonReader.accept(listener, server.conf, 5000);
            serverDone = true;
        });
        check("TLS send timeout: handshake completes", waitFor(10000, [&] {
            if (!threads) sender.processNetwork();
            return serverDone.load() && sender.isConnected();
        }));
        handshaker.join();
        check("TLS send timeout: peer handshakes", serverOk);
        if (g_fail) bail();
        check("TLS send timeout: send fails", !sender.send(vector<char>(64 * 1024 * 1024, 'x')));
        check("TLS send timeout: completion arrives", waitFor(5000, [&] { return sendCompletions == 1; }));
        check("TLS send timeout: one error, timeout and disconnect", sendErrors == 1 && sendTimedOut && result == SendError::Disconnected && !sender.isConnected());
        sender.disconnect();
        if (g_fail) bail();
    }

    {
        // A WebSocket-style owner replaces its TLS client from a send error.
        auto doomed = make_unique<tcx::tls::Client>();
        doomed->setVerifyNone();
        doomed->setSendTimeout(0.5f);
        atomic<bool> armed{false}, destroyed{false};
        auto error = doomed->onError.listen([&](TcpErrorEventArgs&) {
            if (armed) { doomed.reset(); destroyed = true; }
        });
        TlsPeer nonReader;
        check("TLS send listener destruction: connect", doomed->connect("127.0.0.1", port));
        check("TLS send listener destruction: handshake", nonReader.accept(listener, server.conf, 5000));
        check("TLS send listener destruction: connected", waitFor(5000, [&] { return doomed->isConnected(); }));
        if (g_fail) bail();
        tcx::tls::Client* sender = doomed.get();
        armed = true;
        check("TLS send listener destruction wakes the sender", !sender->send(vector<char>(64 * 1024 * 1024, 'x')));
        check("TLS send listener destroyed the client", waitFor(5000, [&] { return destroyed.load(); }));
    }

    // --- handshake deadline (#262) -------------------------------------------
    // The plain peer accepts TCP and then says nothing
    for (bool threads : {true, false}) {
        g_phase = "the handshake deadline";
        const string name = threads ? "handshake timeout" : "handshake timeout, no threads";
        tcx::tls::Client silent;
        silent.setVerifyNone();
        silent.setUseThread(threads);
        silent.setHandshakeTimeout(1);
        silent.setConnectTimeout(2);
        mutex evMutex;
        vector<string> evs;
        EventListener errSub = silent.onError.listen([&](TcpErrorEventArgs& e) {
            lock_guard<mutex> lock(evMutex);
            evs.push_back("error: " + e.message);
        });
        EventListener conSub = silent.onConnect.listen([&](TcpConnectEventArgs& e) {
            lock_guard<mutex> lock(evMutex);
            evs.push_back(e.success ? string("connected") : "failed: " + e.message);
        });
        check((name + ": connect() to a silent peer").c_str(),
              silent.connect("127.0.0.1", plainPort));
        rawsocket_t silentPeer = acceptWithin(plainListener, 2000);
        check((name + ": the peer accepted").c_str(), silentPeer != kNoSocket);
        const bool reported = waitFor(5000, [&] {
            if (!threads) events().update.notify();
            lock_guard<mutex> lock(evMutex);
            return evs.size() >= 2;
        });
        check((name + ": failure reported").c_str(), reported);
        silent.disconnect(); // join before checking the complete event sequence
        {
            lock_guard<mutex> lock(evMutex);
            check((name + ": onError, then onConnect(false), \"TLS handshake timeout\"").c_str(),
                  evs == vector<string>{"error: TLS handshake timeout",
                                        "failed: TLS handshake timeout"});
        }
        check((name + ": not connected").c_str(), !silent.isConnected());
        if (silentPeer != kNoSocket) TC_CLOSE(silentPeer);
        if (g_fail) bail();
    }
    {
        // 0 = no deadline: nothing fires, and disconnect() ends the wait
        tcx::tls::Client patient;
        patient.setVerifyNone();
        patient.setHandshakeTimeout(0);
        atomic<int> fired{0};
        EventListener errSub = patient.onError.listen([&](TcpErrorEventArgs&) { ++fired; });
        EventListener conSub = patient.onConnect.listen([&](TcpConnectEventArgs&) { ++fired; });
        check("no handshake deadline: connect() to a silent peer",
              patient.connect("127.0.0.1", plainPort));
        rawsocket_t silentPeer = acceptWithin(plainListener, 2000);
        check("no handshake deadline: the peer accepted", silentPeer != kNoSocket);
        this_thread::sleep_for(chrono::milliseconds(1500));
        check("no handshake deadline: nothing fires in 1.5 s", fired == 0);
        check("no handshake deadline: disconnect() returns within 2 s",
              completesWithin(2000, [&] { patient.disconnect(); }));
        if (silentPeer != kNoSocket) TC_CLOSE(silentPeer);
        if (g_fail) bail();
    }

    // Complete TLS, then leave the HTTP upgrade unanswered. The shared
    // handshake deadline must also cover this second stage of wss://.
    {
        tcx::websocket::Client ws;
        ws.setTlsVerifyNone();
        ws.setConnectTimeout(2);
        ws.setHandshakeTimeout(1);
        string notifications;
        mutex notificationMutex;
        atomic<bool> disconnected{false};
        EventListener err = ws.onError.listen([&](TcpErrorEventArgs&) {
            disconnected = ws.getState() == tcx::websocket::Client::State::Disconnected;
            lock_guard<mutex> lock(notificationMutex);
            notifications += "error ";
        });
        EventListener close = ws.onClose.listen([&] {
            lock_guard<mutex> lock(notificationMutex);
            notifications += "close";
        });
        ws.connect("wss://127.0.0.1:" + to_string(port) + "/");
        TlsPeer silentUpgrade;
        check("WebSocket: TLS completes before a silent HTTP upgrade",
              silentUpgrade.accept(listener, server.conf, 3000));
        check("WebSocket: wss 101 deadline disconnects before error then close",
              waitFor(5000, [&] {
                  events().update.notify();
                  lock_guard<mutex> lock(notificationMutex);
                  return notifications == "error close";
              }) && disconnected);
        ws.disconnect();
    }

    // Reconnect from onClose after a successful wss:// upgrade. Sending the
    // upgrade answer after TLS succeeds also exercises the non-blocking
    // receive loop after the handshake finishes.
    {
        tcx::websocket::Client ws;
        ws.setTlsVerifyNone();
        const string url = "wss://127.0.0.1:" + to_string(port) + "/";
        atomic<int> opens{0}, closes{0};
        atomic<bool> done{false};
        EventListener open = ws.onOpen.listen([&] { ++opens; });
        EventListener close = ws.onClose.listen([&] {
            if (++closes < 20) ws.connect(url);
            else done = true;
        });
        bool ok = ws.connect(url);
        for (int i = 0; ok && i < 20; ++i) {
            TlsPeer closing;
            ok = closing.accept(listener, server.conf, 3000) &&
                 closing.write("HTTP/1.1 101 Switching Protocols\r\n\r\n") &&
                 waitFor(3000, [&] { return opens > i; });
            if (closing.fd != kNoSocket) closing.closeNotify();
        }
        check("WebSocket: wss onClose reconnects inline (20 rounds)",
              ok && waitFor(3000, [&] { return done.load(); }) && opens == 20);
        ws.disconnect();
    }

    // WebSocket reconnects inline after rejection of the self-signed peer.
    // This replaces the tcx::tls::Client from its onConnect(false) callback.
    {
        tcx::websocket::Client ws;
        ws.setConnectTimeout(2);
        const string url = "wss://127.0.0.1:" + to_string(port) + "/";
        atomic<int> failures{0};
        atomic<bool> listenerDone{false};
        EventListener err = ws.onError.listen([&](TcpErrorEventArgs&) {
            if (++failures < 20) ws.connect(url);
            else listenerDone = true;
        });
        bool accepted = ws.connect(url);
        for (int i = 0; accepted && i < 20; ++i) {
            TlsPeer rejected;
            rejected.accept(listener, server.conf, 3000);
            accepted = rejected.fd != kNoSocket &&
                waitFor(3000, [&] { return failures > i; });
        }
        check("WebSocket: reconnect on self-signed certificate failure (20 rounds)",
              accepted && waitFor(3000, [&] { return listenerDone.load(); }) && failures == 20);
        ws.disconnect();
    }

    // --- destroyed by a listener on its own receive thread (#262) ------------
    // An owner holds the client in a unique_ptr and replaces it from the
    // client's own event. The old client is destroyed on its receive thread,
    // which then must not read it again (best caught with AddressSanitizer).
    struct Owner {
        unique_ptr<tcx::tls::Client> c;
        EventListener sub;
        atomic<int> replaced{0};
        bool onError;   // false: onDisconnect
        explicit Owner(bool err) : onError(err) { make(); }
        void make() {
            c = make_unique<tcx::tls::Client>();   // destroys the previous client
            if (onError) {
                // Verification on (the default): the peer's self-signed
                // certificate fails it
                sub = c->onError.listen([this](TcpErrorEventArgs&) { replace(); });
            } else {
                c->setVerifyNone();
                sub = c->onDisconnect.listen([this](TcpDisconnectEventArgs& e) {
                    if (e.reason != "Disconnected by client") replace();
                });
            }
        }
        void replace() {
            make();
            ++replaced;
        }
    };
    for (bool fromError : {false, true}) {
        g_phase = fromError ? "the self-destroy rounds (onError)"
                            : "the self-destroy rounds (onDisconnect)";
        const string name = fromError ? "destroyed from its onError"
                                      : "destroyed from its onDisconnect";
        const int rounds = 20;
        Owner owner(fromError);
        bool ok = true;
        for (int i = 0; ok && i < rounds; ++i) {
            const int before = owner.replaced.load();
            TlsPeer p;
            ok = owner.c->connect("127.0.0.1", port);
            if (!ok) break;
            const bool handshook = p.accept(listener, server.conf, 5000);
            if (fromError) {
                // The client rejects the certificate; its onError replaces it
                p.reset();
            } else {
                ok = handshook && waitFor(3000, [&] { return owner.replaced.load() > before ||
                                                         owner.c->isConnected(); });
                if (!ok) break;
                p.closeNotify();
            }
            ok = waitFor(5000, [&] { return owner.replaced.load() > before; });
        }
        check((name + ": replaced 20 times, nothing crashed").c_str(),
              ok && owner.replaced.load() == rounds);
        if (g_fail) bail();
    }

    // --- a thread a listener let go of is joined later (#543) ----------------
    // An onError listener on the receive thread (a failed handshake) calls
    // disconnect() and then runs on for a while. The receive thread cannot
    // join itself: the client keeps it, and the next connect() or
    // disconnect() on another thread, or the destructor, returns only once
    // that listener has returned. It used to be detached, with nothing
    // waiting for it.
    {
        auto kc = make_unique<tcx::tls::Client>();
        kc->setVerifyNone();
        tcx::tls::Client* kcPtr = kc.get();
        atomic<bool> kcArmed{false}, kcLetGo{false}, kcListenerDone{true};
        EventListener kcErr = kc->onError.listen([&, kcPtr](TcpErrorEventArgs&) {
            if (!kcArmed.exchange(false)) return;
            kcListenerDone = false;
            kcPtr->disconnect();
            kcLetGo = true;
            // Still running when the main thread goes on
            this_thread::sleep_for(chrono::milliseconds(200));
            kcListenerDone = true;
        });
        // Connect to the plain peer, whose close fails the handshake
        auto connectPlain = [&] {
            if (!kc->connect("127.0.0.1", plainPort)) return false;
            rawsocket_t kp = acceptWithin(plainListener, 2000);
            if (kp == kNoSocket) return false;
            TC_CLOSE(kp);
            return true;
        };
        // ...and have the listener disconnect from there
        auto letGoFromListener = [&] {
            kcLetGo = false;
            kcArmed = true;
            return connectPlain() && waitFor(3000, [&] { return kcLetGo.load(); });
        };
        check("kept thread: the listener disconnected", letGoFromListener());
        if (g_fail) bail();
        check("kept thread: the next connect() waits for it",
              connectPlain() && kcListenerDone);
        if (g_fail) bail();

        check("kept thread: the listener disconnected again", letGoFromListener());
        if (g_fail) bail();
        kc->disconnect();
        check("kept thread: the next disconnect() waits for it", kcListenerDone.load());
        if (g_fail) bail();

        check("kept thread: the listener disconnected once more", letGoFromListener());
        if (g_fail) bail();
        check("kept thread: the destructor finishes within 5 s",
              completesWithin(5000, [&] { kc.reset(); }));
        check("kept thread: the destructor waits for it", kcListenerDone.load());
        if (g_fail) bail();
        // kcErr outlives its Event: disconnecting it is a no-op
    }

    // --- teardown ---------------------------------------------------------
    g_phase = "the scenario's teardown";
    client.disconnect();
    check("disconnect() leaves the client disconnected", !client.isConnected());
    peer.reset();
    TC_CLOSE(plainListener);
    TC_CLOSE(listener);
}

int main(int argc, char** argv) {
#ifdef TC_TEST_CRASH_REPORT
    signal(SIGSEGV, onFatalSignal);
    signal(SIGBUS, onFatalSignal);
    signal(SIGABRT, onFatalSignal);
#endif
    // Exercise concurrent first-use initialization and the shared PSA RNG
    // without opening sockets or creating a window.
    vector<thread> cryptoWorkers;
    atomic<bool> cryptoOk{true};
    for (int i = 0; i < 8; ++i) {
        cryptoWorkers.emplace_back([&] {
            Client client;
            unsigned char bytes[32];
            if (tcx::tls::tls_internal::initializeCrypto() != PSA_SUCCESS ||
                psa_generate_random(bytes, sizeof(bytes)) != PSA_SUCCESS ||
                !client.setCACertificate(tcx::tls::tls_internal::bundledCaPem())) {
                cryptoOk = false;
            }
        });
    }
    for (auto& worker : cryptoWorkers) worker.join();
    check("concurrent Client initialization, PSA RNG and CA parsing", cryptoOk);
    testDefaultCaUnion();
    {
        TlsServer ticketServer;
        check("TLS 1.3 ticket key and server configuration (offline)", ticketServer.setup(true));
    }
    if (g_fail || (argc == 2 && (string(argv[1]) == "--default-ca-union" || string(argv[1]) == "--offline"))) {
        return g_fail ? 1 : 0;
    }
    if (!completesWithin(30000, testTls13Tickets)) {
        check("TLS 1.3 ticket regressions finished within 30 s", false);
        bail();
    }
    if (g_fail || (argc == 2 && string(argv[1]) == "--tls13-tickets")) return g_fail ? 1 : 0;
#ifdef __linux__
    // Include persistent sanitizer/runtime helpers in the thread baseline.
    std::thread([] {}).join();
    const int threadsAtStart = countEntries("/proc/self/task");
#endif
    tcCoreTest::WindowFixture loopWindow;
    g_phase = "the scenario";
    // Keep these fixtures through the thread-count assertion, then destroy
    // them normally so LeakSanitizer can verify their owned resources too.
    vector<unique_ptr<tcx::tls::Client>> keptClients;
    if (!completesWithin(60000, [&] { scenario(keptClients); })) {
        check("scenario finished within 60 s", false);
        bail();
    }
    g_phase = "main(), after the scenario";

    // Nothing may still run when the process tears down its statics: not the
    // scenario's worker (joined), and not a receive thread of the clients the
    // scenario keeps (each has stopped: joined by a disconnect(), or ended on
    // its own once its generation was replaced).
#ifdef __linux__
    int threadsAtExit = -1;
    waitFor(1000, [&] {
        threadsAtExit = countEntries("/proc/self/task");
        return threadsAtExit <= threadsAtStart;
    });
    printf("  (threads: %d when main() started, %d when it returns)\n", threadsAtStart, threadsAtExit);
    check("no thread is left when main() returns", threadsAtStart > 0 && threadsAtExit > 0 && threadsAtExit <= threadsAtStart);
#else
    printf("%-60s %s\n", "no thread is left when main() returns", "SKIP (counted on Linux)");
#endif
    printf("\n%s\n", g_fail ? "FAILED" : "ALL PASS");
    fflush(stdout);   // a crash in static destruction then still shows this
    g_phase = "exit (static destruction)";
    return g_fail ? 1 : 0;
}
