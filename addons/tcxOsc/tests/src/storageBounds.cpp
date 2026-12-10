#include "../../../../core/tests/common/tcTestFailure.h"
#include "oscTestAccess.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <thread>

namespace {
thread_local bool rejectAllocations = false;
thread_local bool failReceiveAllocation = false;
std::atomic<size_t> allocatedBytes{0};   // every operator new, all threads
}
// Allocation fault injection is confined to this headless test executable.
// The receive buffer is 65536 bytes; MSVC's std::allocator pads large blocks
// for alignment (+39 on x64), so match a small range above it.
void* operator new(size_t bytes) {
    allocatedBytes.fetch_add(bytes, std::memory_order_relaxed);
    if (rejectAllocations || (failReceiveAllocation && bytes >= 65536 && bytes < 65536 + 64)) {
        failReceiveAllocation = false;
        throw std::bad_alloc();
    }
    if (void* result = std::malloc(bytes ? bytes : 1)) return result;
    throw std::bad_alloc();
}
void operator delete(void* ptr) noexcept { std::free(ptr); }
void operator delete(void* ptr, size_t) noexcept { std::free(ptr); }
void* operator new[](size_t bytes) { return ::operator new(bytes); }
void operator delete[](void* ptr) noexcept { ::operator delete(ptr); }
void operator delete[](void* ptr, size_t) noexcept { ::operator delete(ptr); }

namespace {
using namespace tcx::osc;
using Access = OscReceiverTestAccess;
void require(bool condition, const char* label) {
    if (!condition) { std::fprintf(stderr, "FAIL: %s\n", label); std::abort(); }
}
void preflight() {
    tcx::osc::Receiver receiver;
    int calls = 0;
    auto listener = receiver.onMessage.listen([&](tcx::osc::Message& message) {
        require(message.getArgCount() == 5000, "all 5000 floats delivered");
        for (int i = 0; i < 5000; ++i)
            require(message.getArgAsFloat(i) == float(i), "float contents preserved");
        ++calls;
    });
    tcx::osc::Message message("/samples");
    for (int i = 0; i < 5000; ++i) message.addFloat(float(i));
    auto bytes = message.toBytes();
    bool ok = false;
    auto parsed = tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
    require(ok && parsed.getArgCount() == 5000, "5000-float public parser succeeds");
    Access::parse(receiver, bytes);
    require(calls == 1 && Access::rejected(receiver) == 0, "5000-float receiver succeeds");
}
void packetSize() {
    tcx::osc::Receiver receiver;
    int messages = 0, bundles = 0, warnings = 0;
    auto messageListener = receiver.onMessage.listen([&](tcx::osc::Message&) { ++messages; });
    auto bundleListener = receiver.onBundle.listen([&](tcx::osc::Bundle&) { ++bundles; });
    auto log = tc::getLogger().onLog.listen([&](tc::LogEventArgs& event) {
        if (event.level != tc::LogLevel::Warning || event.message.find("OSC datagram preflight") == std::string::npos) return;
        ++warnings;
        require(event.message.find("limit 65536, needed 65537 bytes") != std::string::npos, "packet byte warning details");
    });
    const std::vector<uint8_t> payload(65525, 7);
    tcx::osc::Message boundary("/");
    boundary.addBlob(payload.data(), 65524);
    auto bytes = boundary.toBytes();
    require(bytes.size() == 65536, "packet byte boundary fixture");
    bool ok = false;
    tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
    require(ok, "public parser accepts packet byte boundary");
    Access::parse(receiver, bytes);
    boundary.clear();
    boundary.setAddress("/");
    boundary.addBlob(payload.data(), payload.size());
    bytes = boundary.toBytes();
    bytes.resize(65537); // complete blob, with its optional final padding absent
    if (!tcTest::skipPersistentAllocationFailure("OSC message result at packet limit")) {
        bool allocated = false;
        rejectAllocations = true;
        try { tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok); }
        catch (const std::bad_alloc&) { allocated = true; }
        rejectAllocations = false;
        require(!ok && !allocated, "packet byte overflow rejects whole before allocation");
    }
    std::thread producer([&] { Access::parse(receiver, bytes); });
    producer.join();
    Access::parse(receiver, tcx::osc::Message("/next").toBytes());
    tc::internal::drainMainThreadQueue();
    require(messages == 2 && bundles == 0 && Access::rejected(receiver) == 1 && warnings == 1,
            "size rejection is whole, counted once, recoverable and reported per store");
}
// Levels of a bundle by its first-child chain; iterative.
size_t chainDepth(const tcx::osc::Bundle& root) {
    size_t depth = 1;
    const tcx::osc::Bundle* bundle = &root;
    while (const tcx::osc::Bundle* child = bundle->getElementCount() ? bundle->bundleAt(0) : nullptr) { bundle = child; ++depth; }
    return depth;
}
// A maximally nested packet delivered to a Deliver::Main listener from a
// receive-style thread: the packet's tree is shared, not copied once per
// level, so memory traffic is proportional to the packet (about 3,300 levels
// of 20 bytes), not to its square.
void mainThreadDeliveryOfDeepBundle() {
    constexpr size_t levels = 3276;
    tcx::osc::Bundle nested;
    nested.addMessage(tcx::osc::Message("/deep"));
    for (size_t n = 1; n < levels; ++n) {
        tcx::osc::Bundle outer;
        outer.addBundle(nested);
        nested = std::move(outer);
    }
    const auto bytes = nested.toBytes();
    require(bytes.size() <= 65536 && bytes.size() + 20 > 65536, "deepest packet fixture");
    nested.clear();   // the fixture tree is not part of the measurement

    tcx::osc::Receiver receiver;
    size_t mainCalls = 0, directCalls = 0;
    bool depthsMatch = true;
    auto mainListener = receiver.onBundle.listen([&](tcx::osc::Bundle& bundle) {
        // The k-th notification (k from 0) is for a bundle with levels - k levels.
        if (chainDepth(bundle) != levels - mainCalls) depthsMatch = false;
        ++mainCalls;
    }, tc::Deliver::Main);
    auto directListener = receiver.onBundle.listen([&](tcx::osc::Bundle&) { ++directCalls; });
    const size_t before = allocatedBytes.load();
    std::thread producer([&] { Access::parse(receiver, bytes); });
    producer.join();
    const size_t parsedAndQueued = allocatedBytes.load() - before;
    tc::internal::drainMainThreadQueue();
    const size_t total = allocatedBytes.load() - before;
    require(directCalls == levels, "direct listener sees every level");
    require(mainCalls == levels && depthsMatch, "Main listener sees every level, in order, with its own subtree");
    // About 3 MB measured; one copy of the tree per level would be about 600 MB.
    std::printf("deep Main delivery: %zu bytes allocated while queuing, %zu in total\n", parsedAndQueued, total);
    require(total < 32u * 1024 * 1024, "Main-thread delivery of the deepest packet allocates O(packet), not O(packet^2)");
}
// A Main listener's copy is a value: edits that listeners make to the packet's
// tree after the copy was taken (to the bundle itself or to a nested bundle
// that is dispatched later) do not reach it.
void mainThreadCopiesAreValues() {
    tcx::osc::Bundle inner;
    inner.addMessage(tcx::osc::Message("/inner"));
    tcx::osc::Bundle outer;
    outer.addMessage(tcx::osc::Message("/outer"));
    outer.addBundle(inner);
    const auto bytes = outer.toBytes();

    tcx::osc::Receiver receiver;
    std::vector<size_t> mainSawOuter, mainSawNested, mainSawInner;
    auto mainListener = receiver.onBundle.listen([&](tcx::osc::Bundle& bundle) {
        if (bundle.getElementCount() == 2) {                         // the outer bundle
            mainSawOuter.push_back(bundle.getElementCount());
            mainSawNested.push_back(bundle.bundleAt(1)->getElementCount());
        } else {                                                       // the inner bundle
            mainSawInner.push_back(bundle.getElementCount());
        }
    }, tc::Deliver::Main);
    // Registered after the Main listener: edits the tree it is handed.
    auto editor = receiver.onBundle.listen([&](tcx::osc::Bundle& bundle) { bundle.addMessage(tcx::osc::Message("/edit")); });
    std::thread producer([&] { Access::parse(receiver, bytes); });
    producer.join();
    tc::internal::drainMainThreadQueue();
    require(mainSawOuter.size() == 1 && mainSawOuter[0] == 2,
            "Main copy of the outer bundle predates a later listener's edit");
    require(mainSawNested.size() == 1 && mainSawNested[0] == 1,
            "Main copy of the outer bundle keeps its nested bundle as it was, though the nested bundle is edited later");
    require(mainSawInner.size() == 1 && mainSawInner[0] == 1,
            "Main copy of the nested bundle predates the edit made to it");
}
// Exercise allocation rounding even when this host's string copy constructor
// happens to allocate exactly size(). This models a different library policy.
struct RoundedStringStorage {
    static constexpr const char* module = "tcxOsc tests";
    static constexpr const char* store = "rounded-copy polling queue";
    static std::string copy(const std::string& value) {
        std::string result(value);
        result.reserve(!value.empty() && value.front() == '!' ? 64 * 1024 * 1024 : value.size() + 32);
        return result;
    }
    static size_t copyStorage(const std::string& value) {
        if (!value.empty() && value.front() == '?') throw std::bad_alloc();
        return tc::internal::copiedStringStorage(value);
    }
    static size_t retainedStorage(const std::string& value) {
        return tc::internal::retainedStringStorage(value);
    }
};
void roundedCopyAdmission() {
    tc::internal::PollingQueue<std::string, RoundedStringStorage> queue;
    queue.hasNewMessage();
    const std::string value(31, 'x');
    queue.enqueue(value);
    const size_t retained = queue.retainedBytes();
    require(queue.messageCount() == 1 && queue.getDroppedMessageCount() == 0 &&
            retained > queue.copyCharge(value), "rounded copy admitted above minimum estimate");
    queue.enqueue(std::string(31, '!'));
    require(queue.messageCount() == 1 && queue.getDroppedMessageCount() == 1 &&
            queue.retainedBytes() == retained, "actual over-budget capacity rejects whole without eviction");
    bool escaped = false;
    try { queue.enqueue(std::string(31, '?')); }
    catch (...) { escaped = true; }
    require(!escaped && queue.messageCount() == 1 && queue.getDroppedMessageCount() == 2 &&
            queue.retainedBytes() == retained, "measurement failure counts one drop without eviction");
    std::string out;
    require(queue.getNextMessage(out) && out == value &&
            retained == queue.copyCharge(std::string{}) + RoundedStringStorage::retainedStorage(out) &&
            queue.retainedBytes() == 0, "rounded copy charges actual storage and preserves previous message");
}
void pollingStrings() {
    // Parsed strings can cross the inline/heap boundary without following the
    // capacity growth of strings assembled with addString()/addBool().
    for (size_t length : {15u, 16u, 17u, 29u, 30u, 31u}) {
        for (int field = 0; field < 3; ++field) {
            tcx::osc::Message message("/strings");
            if (field == 0) message.setAddress("/" + std::string(length - 1, 'a'));
            else if (field == 1) message.addString(std::string(length, 's'));
            else for (size_t i = 0; i < length; ++i) message.addBool(true);
            const auto bytes = message.toBytes();
            tcx::osc::Receiver receiver;
            auto& queue = Access::queue(receiver);
            require(!receiver.hasNewMessage() && queue.retainedBytes() == 0,
                    "string boundary starts with empty polling queue");
            size_t delivered = 0;
            auto listener = receiver.onMessage.listen([&](tcx::osc::Message& parsed) {
                ++delivered;
                require(parsed.toBytes() == bytes, "parsed string boundary event is complete");
            });
            Access::receive(receiver, bytes);
            require(delivered == 1 && Access::rejected(receiver) == 0 &&
                    queue.messageCount() == 1 && receiver.getDroppedMessageCount() == 0,
                    "parsed address/string/type-tag boundary queues with zero drops");
            const size_t retained = queue.retainedBytes();
            tcx::osc::Message out;
            require(receiver.getNextMessage(out) && out.toBytes() == bytes,
                    "parsed address/string/type-tag boundary polls intact");
            const size_t nodeBytes = queue.copyCharge(tcx::osc::Message{});
            require(retained == nodeBytes + osc_internal::PollingStorage::retainedStorage(out),
                    "string boundary charged actual copied capacities");
            require(!receiver.hasNewMessage() && queue.retainedBytes() == 0 &&
                    receiver.getDroppedMessageCount() == 0,
                    "string boundary drain releases all storage with zero drops");
        }
    }
}
void polling(bool useNetwork) {
    tcx::osc::Receiver receiver;
    auto& queue = Access::queue(receiver);
    receiver.hasNewMessage();
    size_t warnings = 0;
    auto log = tc::getLogger().onLog.listen([&](tc::LogEventArgs& event) {
        if (event.level == tc::LogLevel::Warning && event.message.find("OSC polling queue") != std::string::npos) {
            ++warnings;
            require(event.message.find("67108864") != std::string::npos && event.message.find("bytes") != std::string::npos,
                    "storage warning includes byte limit and units");
        }
    });
    tcx::osc::Message heavy("/bounds");
    for (int index = 0; index < 4096; ++index) heavy.addString("");
    queue.enqueue(heavy);
    const size_t charge = queue.retainedBytes();
    tcx::osc::Message sample;
    require(receiver.getNextMessage(sample) && sample.toBytes() == heavy.toBytes() &&
            receiver.getDroppedMessageCount() == 0, "measure retained copy for storage boundary");
    require(charge > 4096 * sizeof(std::string), "empty strings charge argument objects");
    const size_t keep = queue.storageLimit / charge;
    const size_t pendingBefore = tc::internal::mainThreadQueue().size();
    std::thread producer([&] {
        for (size_t i = 0; i < keep + 7; ++i) {
            heavy.setAddress("/" + std::to_string(i));
            queue.enqueue(heavy);
        }
    });
    producer.join();
    require(tc::internal::mainThreadQueue().size() == pendingBefore + 1, "one bounded pending report despite repeated losses");
    tc::internal::drainMainThreadQueue();
    require(queue.messageCount() == keep && receiver.getDroppedMessageCount() == 7 &&
            queue.retainedBytes() == keep * charge && warnings == 1, "exact storage eviction, automatic warning without poll");
    tcx::osc::Message first;
    require(receiver.getNextMessage(first) && first.getAddress() == "/7" && first.getArgCount() == 4096,
            "storage pressure evicts oldest whole OSC messages");
    queue.enqueue(heavy); // restore the count without a loss
    receiver.close();
    Access::socket(receiver).setBindAddress("127.0.0.1");
    if (useNetwork) {
        require(receiver.setup(0) && receiver.getDroppedMessageCount() == 7 && queue.messageCount() == keep,
                "reopen preserves queued storage and counter");
    } else {
        std::puts("SKIP: OSC socket reopen requires sockets");
    }
    receiver.setBufferSize(0);
    require(receiver.getDroppedMessageCount() == keep + 7 && queue.retainedBytes() == 0, "shrink releases all storage and counts whole messages");
    queue.enqueue(heavy);
    require(receiver.getDroppedMessageCount() == keep + 8, "zero keeps zero");
    receiver.setBufferSize(1024);
    tcx::osc::Message blob("/blob");
    const std::vector<uint8_t> payload(64000, 5);
    blob.addBlob(payload.data(), payload.size());
    for (int i = 0; i < 1024; ++i) queue.enqueue(blob);
    require(queue.messageCount() == 1024 && receiver.getDroppedMessageCount() == keep + 8,
            "1024 64 KB blobs fit with object and container storage");
    tcx::osc::Message huge("/large");
    const std::vector<uint8_t> largePayload(queue.storageLimit, 1);
    huge.addBlob(largePayload.data(), largePayload.size());
    bool copied = false;
    rejectAllocations = true;
    try { queue.enqueue(huge); }
    catch (const std::bad_alloc&) { copied = true; }
    rejectAllocations = false;
    require(!copied, "over-budget message rejected before allocating a queue copy");
    require(queue.messageCount() == 1024 && receiver.getDroppedMessageCount() == keep + 9,
            "single over-budget copy rejected before evicting existing messages");
    copied = false;
    const size_t retainedBeforeFailure = queue.retainedBytes();
    rejectAllocations = true;
    try { queue.enqueue(blob); }
    catch (...) { copied = true; }
    rejectAllocations = false;
    require(!copied && queue.messageCount() == 1024 && queue.retainedBytes() == retainedBeforeFailure &&
            receiver.getDroppedMessageCount() == keep + 10,
            "polling measurement/copy exhaustion counts one drop and preserves queued messages");
    tcx::osc::Message out;
    require(receiver.getNextMessage(out) && out.getAddress() == "/blob" && out.getArgAsBlob(0).size() == 64000,
            "whole queued message remains readable");
    receiver.setBufferSize(0);
    tc::internal::drainMainThreadQueue();
    require(warnings == 1, "one queue warning across shrink and close");
}
void reportingLifetime() {
    size_t queueWarnings = 0, preflightWarnings = 0;
    std::string lastQueueWarning;
    auto log = tc::getLogger().onLog.listen([&](tc::LogEventArgs& event) {
        if (event.level != tc::LogLevel::Warning) return;
        if (event.message.find("OSC polling queue") != std::string::npos) {
            ++queueWarnings;
            lastQueueWarning = event.message;
        }
        if (event.message.find("OSC datagram preflight") != std::string::npos) ++preflightWarnings;
    });
    {
        tcx::osc::Receiver receiver;
        receiver.hasNewMessage();
        receiver.setBufferSize(0);
        const auto valid = tcx::osc::Message("/ok").toBytes();
        const std::vector<uint8_t> oversized(65537, 0);
        std::thread producer([&] {
            for (int i = 0; i < 20; ++i) {
                Access::parse(receiver, valid);
                Access::parse(receiver, oversized);
            }
        });
        producer.join();
        require(queueWarnings == 0 && preflightWarnings == 0, "worker only schedules bounded warning state");
        require(receiver.getDroppedMessageCount() == 20 && Access::rejected(receiver) == 20,
                "different stores keep separate units and totals");
    } // A pending warning must not reference a destroyed receiver.
    tc::internal::drainMainThreadQueue();
    require(queueWarnings == 1 && preflightWarnings == 1, "each store warns once, safely after owner destruction, without polling");
    tcx::osc::Receiver shrink;
    shrink.hasNewMessage();
    for (int i = 0; i < 5; ++i) Access::parse(shrink, tcx::osc::Message("/shrink").toBytes());
    shrink.setBufferSize(2);
    shrink.close();
    require(shrink.getDroppedMessageCount() == 3 && queueWarnings == 2 &&
            lastQueueWarning.find("limit 2, needed 5 messages") != std::string::npos,
            "first shrink loss reports immediately and close adds no artificial loss");
    shrink.setBufferSize(0);
    require(shrink.getDroppedMessageCount() == 5 && queueWarnings == 2, "later shrink counts losses without a second warning");
}
void udpStorage() {
    using UdpAccess = tc::internal::UdpSocketTestAccess;
    tc::UdpSocket sender;
    require(UdpAccess::bufferBytes(sender) == 0, "new socket allocates no receive storage");
    require(sender.create() && sender.connect("127.0.0.1", 19999), "send-only socket setup");
    require(UdpAccess::bufferBytes(sender) == 0, "send-only socket allocates no receive buffer");
    for (bool worker : {false, true}) {
        tc::UdpSocket binding;
        binding.setBindAddress("127.0.0.1");
        binding.setUseThread(worker);
        failReceiveAllocation = true;
        const bool bound = binding.bind(0);
        require(!failReceiveAllocation && !bound && !binding.isReceiving() &&
                UdpAccess::bufferBytes(binding) == 0,
                "bind reports receive allocation failure in each mode");
        binding.close();

        for (bool multicast : {false, true}) {
            tcx::osc::Receiver osc;
            auto& socket = Access::socket(osc);
            socket.setUseThread(worker);
            if (!multicast) socket.setBindAddress("127.0.0.1");
            int errors = 0;
            auto error = osc.onError.listen([&](std::string&) { ++errors; });
            const auto setup = [&] {
                return multicast ? osc.setupMulticast(0, "239.77.0.1", "127.0.0.1") : osc.setup(0);
            };
            failReceiveAllocation = true;
            const bool listening = setup();
            require(!failReceiveAllocation && !listening && !osc.isListening() &&
                    !socket.isValid() && osc.getPort() == 0 &&
                    UdpAccess::bufferBytes(socket) == 0 && errors == 1,
                    "OSC setup reports allocation failure, forwards error and closes in each mode");
            require(setup() && osc.isListening() && socket.isValid() &&
                    UdpAccess::bufferBytes(socket) == 65536 && errors == 1,
                    "OSC setup retries successfully after receive allocation failure");
            require(multicast || oscBoundToLoopback(osc), "OSC unicast storage fixture binds loopback");
            osc.close();
        }

        tc::UdpSocket receiver;
        receiver.setBindAddress("127.0.0.1");
        receiver.setUseThread(worker);
        require(receiver.bind(0, false) && UdpAccess::bufferBytes(receiver) == 0, "bound stopped socket has no receive buffer");
        failReceiveAllocation = true;
        receiver.startReceiving();
        require(!failReceiveAllocation && !receiver.isReceiving() && UdpAccess::bufferBytes(receiver) == 0,
                "allocation failure leaves receiving false and no receive buffer");
        receiver.startReceiving();
        require(receiver.isReceiving() && UdpAccess::bufferBytes(receiver) == 65536, "each receive mode allocates before publishing");
        auto oldRun = UdpAccess::run(receiver);
        const auto* oldBuffer = oldRun->receiveBuffer_.data();
        receiver.stopReceiving();
        require(UdpAccess::bufferBytes(receiver) == 0, "stopped replacement state starts without receive storage");
        receiver.startReceiving();
        require(receiver.isReceiving() && UdpAccess::bufferBytes(receiver) == 65536 &&
                oldRun->receiveBuffer_.data() == oldBuffer, "restart never resizes old run's buffer");
        receiver.close();
    }
}
}
void testStorageBounds(bool useNetwork) {
    preflight();
    packetSize();
    mainThreadDeliveryOfDeepBundle();
    mainThreadCopiesAreValues();
    roundedCopyAdmission();
    pollingStrings();
    polling(useNetwork);
    reportingLifetime();
    if (useNetwork) udpStorage();
    else std::puts("SKIP: UDP storage scenarios require sockets");
    std::puts("OSC storage/preflight tests passed");
}
