// =============================================================================
// tcSocketInternal.h - helpers shared by the socket classes (not public API)
//
// Included by the .cpp files of TcpClient, TcpServer, UdpSocket and the
// tcxTls TlsClient only. Nothing here holds state: the process-wide Winsock
// initialization lives in tcSocketInternal.cpp and is reached through
// ensureWinsock().
// =============================================================================
#pragma once
#include <string>

#ifdef _WIN32
    #include <winsock2.h>
    #include <ws2tcpip.h>
#else
    #include <sys/socket.h>
    #include <netinet/in.h>
    #include <netinet/tcp.h>
#endif

// Writing to a socket the peer already closed raises SIGPIPE, whose default
// action terminates the process. MSG_NOSIGNAL suppresses it per call, and both
// Linux and current Apple SDKs define it. Older Apple SDKs do not, so every
// socket also gets SO_NOSIGPIPE through setNoSigpipe() — either mechanism alone
// is enough (verified on macOS 26.5 with a four-way probe: unprotected sends die
// on signal 13, each option alone survives). Windows has no SIGPIPE at all and
// does not define MSG_NOSIGNAL, so the flag is 0 there.
#if defined(MSG_NOSIGNAL)
    #define TC_SEND_FLAGS MSG_NOSIGNAL
#else
    #define TC_SEND_FLAGS 0
#endif

namespace trussc {
namespace internal {

// Start Winsock for the whole process, once, on first use. It is never torn
// down: WSACleanup() is not called, and the OS reclaims Winsock at exit. A
// per-class count that called WSACleanup() whenever it reached zero unbalanced
// Winsock's process-wide reference count on every later 0 -> 1 -> 0 cycle, and
// once that count ran out every socket in the process stopped working.
// Returns false if WSAStartup() failed. Always true on other platforms.
bool ensureWinsock();

// Numeric IPv4 only; never resolve a hostname or truncate an embedded NUL.
// Returns a bounded diagnostic on failure, an empty string on success.
std::string parseBindAddress(const std::string& address, in_addr& parsed);
// Save only a valid literal or a bounded diagnostic; failure is reported at start/bind.
void saveBindAddress(const std::string& input, std::string& address, std::string& error);
bool isBindAddressUnavailable(int code);

// Belt and braces for Apple SDKs that predate MSG_NOSIGNAL (see TC_SEND_FLAGS).
// A no-op where SO_NOSIGPIPE does not exist.
#ifdef _WIN32
inline void setNoSigpipe(SOCKET) {}
#else
inline void setNoSigpipe(int s) {
#ifdef SO_NOSIGPIPE
    int on = 1;
    ::setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#else
    (void)s;
#endif
}
#endif

// Disable (true) or enable (false) Nagle's algorithm on one TCP socket. The
// result is not reported: this is a latency hint, and it can fail only on a
// socket whose peer has already gone.
#ifdef _WIN32
inline void setTcpNoDelay(SOCKET s, bool noDelay) {
#else
inline void setTcpNoDelay(int s, bool noDelay) {
#endif
    int on = noDelay ? 1 : 0;
    ::setsockopt(s, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on));
}

} // namespace internal
} // namespace trussc
