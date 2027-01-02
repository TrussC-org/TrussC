#pragma once

// Native socket construction is an addon implementation detail.
#if defined(__clang__) && defined(__EMSCRIPTEN__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wuser-defined-warnings"
#endif

#include "tcxOscMessage.h"
#include "tcxOscBundle.h"
#include "tc/network/tcUdpSocket.h"
#include <vector>
#include <algorithm>

namespace tcx::osc {

// =============================================================================
// Sender - OSC sender class (multi-destination, sendTo-based)
// =============================================================================
class Sender {
public:
    Sender() = default;
    ~Sender() { close(); }

    // Non-copyable
    Sender(const Sender&) = delete;
    Sender& operator=(const Sender&) = delete;

    struct Destination {
        std::string host;
        int port;
        bool operator==(const Destination& o) const {
            return host == o.host && port == o.port;
        }
    };

    // -------------------------------------------------------------------------
    // Destination management
    // -------------------------------------------------------------------------

    // Add destination (creates socket if needed, enables broadcast for .255)
    bool connect(const std::string& host, int port) {
        if (!socket_.isValid()) {
            socket_.create();
        }
        // Enable broadcast if needed
        if (host.size() >= 4 && host.substr(host.size() - 4) == ".255") {
            socket_.setBroadcast(true);
        }
        // Avoid duplicates
        Destination d{host, port};
        for (auto& existing : destinations_) {
            if (existing == d) return true;
        }
        destinations_.push_back(d);
        return true;
    }

    // Remove one destination
    void disconnect(const std::string& host, int port) {
        Destination d{host, port};
        destinations_.erase(
            std::remove(destinations_.begin(), destinations_.end(), d),
            destinations_.end());
    }

    // Remove all destinations (socket stays open)
    void disconnect() {
        destinations_.clear();
    }

    // Convenience: clear + add single destination
    bool setup(const std::string& host, int port) {
        disconnect();
        return connect(host, port);
    }

    // -------------------------------------------------------------------------
    // Multicast (IPv4) — optional tuning
    // -------------------------------------------------------------------------
    // Sending OSC to a multicast group (e.g. "239.0.0.1") needs no special
    // setup — just connect()/sendTo() the group address. These only tune it:
    // TTL caps how many router hops the datagram crosses (default 1 = local
    // subnet); loopback controls whether local listeners on this host see it
    // (default on). Both create the socket if needed.

    Sender& setMulticastTTL(int ttl) {
        if (!socket_.isValid()) socket_.create();
        socket_.setMulticastTTL(ttl);
        return *this;
    }
    Sender& setMulticastLoopback(bool enable) {
        if (!socket_.isValid()) socket_.create();
        socket_.setMulticastLoopback(enable);
        return *this;
    }
    // Choose the NIC used for outgoing multicast (""/"0.0.0.0" = default route).
    // Useful when the default route can't reach the group (some hosts need an
    // explicit interface for multicast to be routable at all).
    Sender& setMulticastInterface(const std::string& iface) {
        if (!socket_.isValid()) socket_.create();
        socket_.setMulticastInterface(iface);
        return *this;
    }

    // Close socket and clear destinations
    void close() {
        socket_.close();
        destinations_.clear();
    }

    // -------------------------------------------------------------------------
    // Send to all registered destinations
    // -------------------------------------------------------------------------

    bool send(const Message& msg) {
        if (destinations_.empty()) return false;
        auto bytes = msg.toBytes();
        bool ok = true;
        for (auto& d : destinations_) {
            if (!socket_.sendTo(d.host, d.port, bytes.data(), bytes.size())) {
                ok = false;
            }
        }
        return ok;
    }

    bool send(const Bundle& bundle) {
        if (destinations_.empty()) return false;
        auto bytes = bundle.toBytes();
        bool ok = true;
        for (auto& d : destinations_) {
            if (!socket_.sendTo(d.host, d.port, bytes.data(), bytes.size())) {
                ok = false;
            }
        }
        return ok;
    }

    // -------------------------------------------------------------------------
    // Send to a specific destination (ignores destination list)
    // -------------------------------------------------------------------------

    bool sendTo(const std::string& host, int port, const Message& msg) {
        if (!socket_.isValid()) socket_.create();
        auto bytes = msg.toBytes();
        return socket_.sendTo(host, port, bytes.data(), bytes.size());
    }

    bool sendTo(const std::string& host, int port, const Bundle& bundle) {
        if (!socket_.isValid()) socket_.create();
        auto bytes = bundle.toBytes();
        return socket_.sendTo(host, port, bytes.data(), bytes.size());
    }

    // -------------------------------------------------------------------------
    // Info
    // -------------------------------------------------------------------------

    const std::vector<Destination>& getConnectedAddresses() const {
        return destinations_;
    }

    bool isConnected() const { return !destinations_.empty(); }

private:
    trussc::UdpSocket socket_;
    std::vector<Destination> destinations_;
};

}  // namespace tcx::osc



// Compatibility names are removed in v1.0.0.
namespace tcx { using OscSender [[deprecated("Use tcx::osc::Sender. Will be removed in v1.0.0")]] = tcx::osc::Sender; }
namespace trussc { using OscSender [[deprecated("Use tcx::osc::Sender. Will be removed in v1.0.0")]] = tcx::osc::Sender; }

namespace tcx::osc {
using OscSender [[deprecated("Use tcx::osc::Sender. Will be removed in v1.0.0")]] = Sender;
}

#if defined(__clang__) && defined(__EMSCRIPTEN__)
#pragma clang diagnostic pop
#endif
