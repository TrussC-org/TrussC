#pragma once
#include "tc/utils/tcAnnotations.h"
#include <span>

#include "tcxOscMessage.h"
#include <memory>
#include <variant>

namespace tcx::osc {

namespace osc_internal { struct BundleDispatchAccess; }

// =============================================================================
// Bundle - OSC bundle class
// Bundles can contain multiple messages or other bundles
// =============================================================================
class Bundle {
public:
    // Bundle element (message or bundle)
    // Child bundles are held by shared_ptr and are never modified once they
    // are in a bundle, so copying a bundle copies its direct elements only
    // and shares the nested bundles with the original: a copy costs the size
    // of one level, not of the whole tree. (Receiver is the one exception
    // to "never modified": it gives itself a private node before it hands a
    // nested bundle to listeners for editing.)
    using Element = std::variant<Message, std::shared_ptr<Bundle>>;

    // Timetag representing immediate execution
    static constexpr uint64_t TIMETAG_IMMEDIATELY = 1;

    // Bundles nest to any depth that fits in the packet. Parsing, destroying
    // and serializing a bundle walk the nesting with a heap stack, not
    // recursion, so depth never costs call-stack space (a 64 KiB datagram can
    // hold a bit over 3000 levels).

    Bundle() : timetag_(TIMETAG_IMMEDIATELY) {}
    explicit Bundle(uint64_t timetag) : timetag_(timetag) {}

    // Copies are shallow (see Element); destruction is iterative (see above).
    Bundle(const Bundle&) = default;
    Bundle& operator=(const Bundle&) = default;
    Bundle(Bundle&&) noexcept = default;
    Bundle& operator=(Bundle&&) noexcept = default;
    ~Bundle();

    // -------------------------------------------------------------------------
    // Timetag (NTP format)
    // -------------------------------------------------------------------------
    void setTimetag(uint64_t timetag) { timetag_ = timetag; }
    uint64_t getTimetag() const { return timetag_; }

    // -------------------------------------------------------------------------
    // Add elements
    // -------------------------------------------------------------------------
    Bundle& addMessage(const Message& msg) {
        elements_.emplace_back(msg);
        return *this;
    }

    Bundle& addBundle(const Bundle& bundle) {
        elements_.emplace_back(std::make_shared<Bundle>(bundle));
        return *this;
    }

    // -------------------------------------------------------------------------
    // Get elements
    // -------------------------------------------------------------------------
    size_t getElementCount() const { return elements_.size(); }

    bool isBundle(size_t index) const {
        if (index >= elements_.size()) return false;
        return std::holds_alternative<std::shared_ptr<Bundle>>(elements_[index]);
    }

    bool isMessage(size_t index) const {
        if (index >= elements_.size()) return false;
        return std::holds_alternative<Message>(elements_[index]);
    }

    Message getMessageAt(size_t index) const {
        if (index >= elements_.size()) return Message();
        if (auto* msg = std::get_if<Message>(&elements_[index])) {
            return *msg;
        }
        return Message();
    }

    Bundle getBundleAt(size_t index) const {
        if (index >= elements_.size()) return Bundle();
        if (auto* bundle = std::get_if<std::shared_ptr<Bundle>>(&elements_[index])) {
            return **bundle;
        }
        return Bundle();
    }

    // Child bundle without a copy; nullptr if the element is not a bundle.
    // Valid while this bundle is alive and no element is added or removed.
    const Bundle* bundleAt(size_t index) const {
        if (index >= elements_.size()) return nullptr;
        if (auto* bundle = std::get_if<std::shared_ptr<Bundle>>(&elements_[index])) return bundle->get();
        return nullptr;
    }

    // -------------------------------------------------------------------------
    // Serialize
    // -------------------------------------------------------------------------
    std::vector<uint8_t> toBytes() const;
    // ok is false when any element is truncated (its size runs past the end
    // of the data), or any nested message or bundle fails to parse (see
    // Message::fromBytes()): the whole bundle is rejected, not a part of
    // it. The preflight also limits the whole outer packet to 65,536 bytes
    // (the UDP datagram size); nesting depth has no limit of its own.
    static Bundle fromBytes(const uint8_t* data, size_t size, bool& ok);
    TC_LUA_SKIP static Bundle fromBytes(std::span<const uint8_t> data, bool& ok) { return fromBytes(data.data(), data.size(), ok); }
    // Same, and paddingMissing tells whether any message in the bundle ends
    // before its zero padding to 4 bytes (it still parses, as in
    // Message::fromBytes()).
    static Bundle fromBytes(const uint8_t* data, size_t size, bool& ok, bool& paddingMissing);
    TC_LUA_SKIP static Bundle fromBytes(std::span<const uint8_t> data, bool& ok, bool& paddingMissing) { return fromBytes(data.data(), data.size(), ok, paddingMissing); }

    // -------------------------------------------------------------------------
    // Bundle detection (check if data starts with "#bundle")
    // -------------------------------------------------------------------------
    static bool isBundle(const uint8_t* data, size_t size) {
        if (size < 8) return false;
        return data[0] == '#' && data[1] == 'b' && data[2] == 'u' &&
               data[3] == 'n' && data[4] == 'd' && data[5] == 'l' &&
               data[6] == 'e' && data[7] == '\0';
    }

    // -------------------------------------------------------------------------
    // Clear
    // -------------------------------------------------------------------------
    void clear() {
        timetag_ = TIMETAG_IMMEDIATELY;
        elements_.clear();
    }

private:
    friend struct osc_internal::BundleDispatchAccess;

    uint64_t timetag_;
    std::vector<Element> elements_;
};

}  // namespace tcx::osc



// Compatibility names are removed in v1.0.0.
namespace tcx { using OscBundle [[deprecated("Use tcx::osc::Bundle. Will be removed in v1.0.0")]] = tcx::osc::Bundle; }
namespace trussc { using OscBundle [[deprecated("Use tcx::osc::Bundle. Will be removed in v1.0.0")]] = tcx::osc::Bundle; }

namespace tcx::osc {
using OscBundle [[deprecated("Use tcx::osc::Bundle. Will be removed in v1.0.0")]] = Bundle;
}
