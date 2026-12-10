#include "../../../../core/tests/common/tcTestFailure.h"
// =============================================================================
// tcxOsc tests - headless behavioral test (no window).
//
// Built and run by daily CI across macOS / Windows / Linux via
// examples/build_all.py --addon-tests-only (exit 0 = pass, non-zero = fail).
// Console only, so it runs on headless runners. Uses tc::UdpSocket through
// OscSender/OscReceiver (not raw POSIX sockets) so it compiles on Windows too.
//
// Beyond OSC framing, this is also the cross-platform proof for the core IPv4
// MULTICAST API (UdpSocket::joinMulticastGroup / setMulticastTTL /
// setMulticastLoopback / setReusePort) that OscReceiver/OscSender now use:
//   - setup owns its port; setupMulticast lets two receivers get the same message
//   - unicast loopback still works
//   - a receiver that JOINED a group receives multicast sent to it
//   - traffic for a group NOBODY joined is not received (multicast is join-gated)
//
// It also checks bundle parsing and dispatch:
//   - bundles nest without a depth limit: 17 and 100 levels (past the former
//     cap of 16) parse, and so does a bundle as deep as fits in 65,536 bytes,
//     parsed, dispatched, copied, serialized and freed on a thread with a
//     64 KiB stack; a nested bundle that fails still fails the whole packet
//     as one parse error
//   - dispatch hands listeners the parsed bundles themselves, not copies
//
// And size checks in the parser:
//   - a bundle element or blob whose size runs past the end of the data
//     fails to parse (one parse error, nothing delivered)
//   - the largest 32-bit sizes fail too, including one that brings pos + size
//     to exactly 4 GiB (0 when size_t is 32 bits)
//   - valid packets of every argument shape still parse
//
// And the polling queue:
//   - getNextMessage() alone (no hasNewMessage()) enables the queue
//   - a full queue drops the oldest messages and counts them in
//     getDroppedMessageCount(); the default size (1024) takes a 150-message bundle
//   - first loss warns automatically on the main thread, once per store
//   - shrinking a filled queue with setBufferSize() counts and reports the
//     discarded messages as dropped
//
// And the OSC 1.0 type tags (messages built byte by byte at run time):
//   - every tag round-trips: tcx::osc::Message encodes it to its wire bytes, and
//     those bytes decode to the same value, also all tags in one message
//   - a tag outside OSC 1.0, fixed-size data 1 byte short, or an unpaired
//     '[' / ']' fails the message; a damaged message fails its bundle
//     (one onError, nothing delivered)
//   - a message that ends before its last zero padding parses, is delivered,
//     and is logged once per tcx::osc::Receiver
//   - every getter at every index gives the same result for a message with
//     all tags and one mixing tags with and without data, built, decoded,
//     copied or in a bundle; the mixed message round-trips byte for byte
//   - only the tags with data store an argument object (T F N I [ ] none)
// =============================================================================

#include "oscTestAccess.h"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <cstdint>
#include <functional>
#ifdef _WIN32
#  include <windows.h>
#else
#  include <pthread.h>
#endif

using namespace tcx;

static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// Run `fn` on a new thread whose stack is `bytes` large, and wait for it.
// Anything that recursed once per bundle level would not fit.
static void runOnSmallStack(size_t bytes, const std::function<void()>& fn) {
#ifdef _WIN32
    HANDLE thread = CreateThread(nullptr, bytes,
        [](LPVOID arg) -> DWORD { (*static_cast<const std::function<void()>*>(arg))(); return 0; },
        const_cast<std::function<void()>*>(&fn), STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (thread) { WaitForSingleObject(thread, INFINITE); CloseHandle(thread); }
#else
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, bytes);
    pthread_t thread;
    if (pthread_create(&thread, &attr, [](void* arg) -> void* {
            (*static_cast<const std::function<void()>*>(arg))();
            return nullptr;
        }, const_cast<std::function<void()>*>(&fn)) == 0) {
        pthread_join(thread, nullptr);
    }
    pthread_attr_destroy(&attr);
#endif
}

static int g_pass = 0, g_fail = 0;
static void check(const char* name, bool ok) {
    std::printf("%-56s %s\n", name, ok ? "PASS" : "FAIL");
    std::fflush(stdout);  // flush each line so CI logs survive a later timeout
    ok ? ++g_pass : ++g_fail;
}

// Outcome of a send+poll round. Unroutable = every send failed (the host can't
// route this group at all — e.g. macOS CI runners have no multicast route on the
// default NIC), which we treat as "skip", not "fail".
enum class Recv { Received, NotReceived, Unroutable };

// Send `msg` repeatedly (loopback can drop the first datagram before the receive
// thread is fully on the group) and return the first message the receiver buffers.
static Recv sendAndRecv(tcx::osc::Receiver& rx, tcx::osc::Sender& tx,
                        const std::string& host, int port,
                        const tcx::osc::Message& msg, tcx::osc::Message& out) {
    rx.hasNewMessage();  // first call enables the polling buffer
    bool anySent = false;
    for (int i = 0; i < 40; ++i) {
        if (tx.sendTo(host, port, msg)) anySent = true;
        sleepMs(25);
        if (rx.getNextMessage(out)) return Recv::Received;
    }
    return anySent ? Recv::NotReceived : Recv::Unroutable;
}

// Check the receiver gets NOTHING for ~1s of repeated sends (a scoping check).
static Recv sendAndExpectNone(tcx::osc::Receiver& rx, tcx::osc::Sender& tx,
                              const std::string& host, int port,
                              const tcx::osc::Message& msg) {
    rx.hasNewMessage();  // enable buffer so a leak would be caught
    tcx::osc::Message scratch;
    bool anySent = false;
    for (int i = 0; i < 40; ++i) {
        if (tx.sendTo(host, port, msg)) anySent = true;
        sleepMs(25);
        if (rx.getNextMessage(scratch)) return Recv::Received;  // leaked!
    }
    return anySent ? Recv::NotReceived : Recv::Unroutable;
}

// Bind a receiver to the first candidate port that actually takes it, and
// return that port (0 if none did).
//
// The candidates all sit BELOW 49152 on purpose. At or above that Windows hands
// out dynamic ports, and Hyper-V / WSL / Docker reserve blocks inside that
// range; a bind landing in a reserved block fails with WSAEACCES (10013). A
// hardcoded 57110 did exactly that on the windows-latest CI runner while
// passing everywhere else. Trying several ports also survives an ordinary
// collision with whatever else happens to be listening, so the test never
// depends on one number being free.
//
// They avoid 9000/9001 as well: the tcxOsc examples bind those, and 9000 is
// about the most common OSC port in the wild, so it is the LEAST safe choice
// on a machine that does OSC work.
static int bindFirstFree(tcx::osc::Receiver& rx, const int (&candidates)[4], bool unicast = true) {
    if (unicast) tcx::osc::OscReceiverTestAccess::socket(rx).setBindAddress("127.0.0.1");
    for (int port : candidates) {
        if (rx.setup(port)) {
            if (unicast) check("unicast fixture binds loopback", oscBoundToLoopback(rx));
            return port;
        }
        // setup() creates the socket and registers its listeners even when the
        // bind fails; close() undoes both so the next attempt starts clean.
        rx.close();
    }
    return 0;
}

// A bundle `levels` deep (the outermost is level 1). Level n holds the message
// "/level/n" followed by the level n+1 bundle, so every level has a message.
static tcx::osc::Bundle makeNestedBundle(int levels) {
    tcx::osc::Bundle inner;
    inner.addMessage(tcx::osc::Message("/level/" + std::to_string(levels)));
    for (int n = levels - 1; n >= 1; --n) {
        tcx::osc::Bundle outer;
        outer.addMessage(tcx::osc::Message("/level/" + std::to_string(n)));
        outer.addBundle(inner);
        inner = std::move(outer);
    }
    return inner;
}

// Messages in a parsed bundle tree, walked through bundleAt() (no copies).
// Iterative, so it also serves the deepest trees.
static int countMessages(const tcx::osc::Bundle& root) {
    int n = 0;
    std::vector<const tcx::osc::Bundle*> pending{&root};
    while (!pending.empty()) {
        const tcx::osc::Bundle* b = pending.back();
        pending.pop_back();
        for (size_t i = 0; i < b->getElementCount(); ++i) {
            if (b->isMessage(i)) ++n;
            else if (const tcx::osc::Bundle* child = b->bundleAt(i)) pending.push_back(child);
        }
    }
    return n;
}

// A valid message, then a nested bundle that ends before its timetag
// ("#bundle\0" plus 4 bytes, where 16 is the minimum), so it cannot parse.
static std::vector<uint8_t> bundleWithShortChild() {
    tcx::osc::Bundle outer;
    outer.addMessage(tcx::osc::Message("/level/1"));
    std::vector<uint8_t> bytes = outer.toBytes();
    const uint8_t child[12] = { '#', 'b', 'u', 'n', 'd', 'l', 'e', '\0', 0, 0, 0, 0 };
    const uint8_t childSize[4] = { 0, 0, 0, sizeof(child) };  // big-endian
    bytes.insert(bytes.end(), childSize, childSize + 4);
    bytes.insert(bytes.end(), child, child + sizeof(child));
    return bytes;
}

static void appendBe32(std::vector<uint8_t>& bytes, uint32_t v) {
    bytes.push_back(uint8_t(v >> 24));
    bytes.push_back(uint8_t(v >> 16));
    bytes.push_back(uint8_t(v >> 8));
    bytes.push_back(uint8_t(v));
}

// A size field value, from the offset `at` where the sized data starts and the
// number of bytes `left` from there to the end of the data.
using SizeFor = uint32_t (*)(size_t at, size_t left);

// Sizes that must not pass a "fits in the data left" check. 0xFFFFFFFF is
// SIZE_MAX when size_t is 32 bits, and the last one brings at + size to
// exactly 4 GiB, which is 0 there.
struct BadSize { const char* name; SizeFor sizeFor; };
static const BadSize BAD_SIZES[] = {
    { "1 byte past the end", [](size_t, size_t left) { return uint32_t(left + 1); } },
    { "0x7FFFFFFF",          [](size_t, size_t) { return uint32_t(0x7FFFFFFFu); } },
    { "0x80000000",          [](size_t, size_t) { return uint32_t(0x80000000u); } },
    { "0xFFFFFFFF",          [](size_t, size_t) { return uint32_t(0xFFFFFFFFu); } },
    { "4 GiB minus offset",  [](size_t at, size_t) { return uint32_t(0u - uint32_t(at)); } },
};
static uint32_t sizeExactlyLeft(size_t, size_t left) { return uint32_t(left); }

// A bundle holding the message "/ok", then one more element whose size field
// comes from `sizeFor`, followed by only the 4 bytes of the message "/x".
static std::vector<uint8_t> bundleWithElementSize(SizeFor sizeFor) {
    tcx::osc::Bundle outer;
    outer.addMessage(tcx::osc::Message("/ok"));
    std::vector<uint8_t> bytes = outer.toBytes();
    const uint8_t element[4] = { '/', 'x', 0, 0 };
    appendBe32(bytes, sizeFor(bytes.size() + 4, sizeof(element)));
    bytes.insert(bytes.end(), element, element + sizeof(element));
    return bytes;
}

// The message "/b" with one blob whose size field comes from `sizeFor`,
// followed by only 4 bytes of blob data.
static std::vector<uint8_t> messageWithBlobSize(SizeFor sizeFor) {
    std::vector<uint8_t> bytes = { '/', 'b', 0, 0, ',', 'b', 0, 0 };
    const uint8_t blob[4] = { 1, 2, 3, 4 };
    appendBe32(bytes, sizeFor(bytes.size() + 4, sizeof(blob)));
    bytes.insert(bytes.end(), blob, blob + sizeof(blob));
    return bytes;
}

// The message "/p" with type tags `tags`, then the argument bytes `args`
// as given (no padding added).
static std::vector<uint8_t> messageWithArgBytes(const char* tags, std::vector<uint8_t> args) {
    std::vector<uint8_t> bytes = { '/', 'p', 0, 0 };
    bytes.push_back(',');
    for (const char* t = tags; *t; ++t) bytes.push_back(uint8_t(*t));
    bytes.push_back(0);
    while (bytes.size() % 4 != 0) bytes.push_back(0);
    bytes.insert(bytes.end(), args.begin(), args.end());
    return bytes;
}

// One message with every argument type, and strings and blobs of each length
// mod 4, so every padding case is covered.
static tcx::osc::Message makeEveryShapeMessage() {
    tcx::osc::Message m("/shapes");
    m.addInt(-7).addInt(INT32_MAX).addFloat(1.5f).addBool(true).addBool(false);
    for (int len = 0; len <= 4; ++len) m.addString(std::string(size_t(len), char('a' + len)));
    const uint8_t blob[5] = { 1, 2, 3, 4, 5 };
    for (int len = 0; len <= 5; ++len) m.addBlob(blob, size_t(len));
    m.addInt(42);  // an argument after the last blob's padding
    return m;
}

static bool sameMessage(const tcx::osc::Message& a, const tcx::osc::Message& b) {
    if (a.getAddress() != b.getAddress() || a.getTypeTags() != b.getTypeTags() ||
        a.getArgCount() != b.getArgCount()) return false;
    for (size_t i = 0; i < a.getArgCount(); ++i) {
        bool same = true;
        switch (a.getArgType(i)) {
            case 'i': same = a.getArgAsInt(i) == b.getArgAsInt(i); break;
            case 'f': same = a.getArgAsFloat(i) == b.getArgAsFloat(i); break;
            case 's': same = a.getArgAsString(i) == b.getArgAsString(i); break;
            case 'b': same = a.getArgAsBlob(i) == b.getArgAsBlob(i); break;
            case 'T': case 'F': same = a.getArgAsBool(i) == b.getArgAsBool(i); break;
            case 'h': same = a.getArgAsInt64(i) == b.getArgAsInt64(i); break;
            case 'd': same = a.getArgAsDouble(i) == b.getArgAsDouble(i); break;
            case 't': same = a.getArgAsTimetag(i) == b.getArgAsTimetag(i); break;
            case 'S': same = a.getArgAsSymbol(i) == b.getArgAsSymbol(i); break;
            case 'c': same = a.getArgAsChar(i) == b.getArgAsChar(i); break;
            case 'r': same = a.getArgAsRgba(i) == b.getArgAsRgba(i); break;
            case 'm': same = a.getArgAsMidi(i) == b.getArgAsMidi(i); break;
            default:  break;  // N I [ ]: the tag is the value
        }
        if (!same) return false;
    }
    return true;
}

// A bundle of every shape: the every-shape message, messages with addresses
// of each length mod 4, an empty bundle and a nested bundle with a message.
static tcx::osc::Bundle makeEveryShapeBundle() {
    tcx::osc::Bundle inner;
    inner.addMessage(tcx::osc::Message("/inner"));
    tcx::osc::Bundle outer;
    outer.addMessage(makeEveryShapeMessage());
    for (const char* addr : { "/a", "/ab", "/abc", "/abcd" }) outer.addMessage(tcx::osc::Message(addr));
    outer.addBundle(tcx::osc::Bundle());
    outer.addBundle(inner);
    return outer;
}

// ----- OSC 1.0 type tags -----------------------------------------------------
// The message `address` with type tags `tags` and the argument bytes `args`
// exactly as given (address and tags padded to 4 bytes, args not).
static std::vector<uint8_t> rawMessage(const std::string& address, const std::string& tags,
                                       const std::vector<uint8_t>& args) {
    std::vector<uint8_t> bytes(address.begin(), address.end());
    bytes.push_back(0);
    while (bytes.size() % 4 != 0) bytes.push_back(0);
    bytes.push_back(',');
    bytes.insert(bytes.end(), tags.begin(), tags.end());
    bytes.push_back(0);
    while (bytes.size() % 4 != 0) bytes.push_back(0);
    bytes.insert(bytes.end(), args.begin(), args.end());
    return bytes;
}

// "#bundle", the immediate timetag, then each element with its size field
static std::vector<uint8_t> rawBundle(const std::vector<std::vector<uint8_t>>& elements) {
    std::vector<uint8_t> bytes = tcx::osc::Bundle().toBytes();
    for (const auto& e : elements) {
        appendBe32(bytes, uint32_t(e.size()));
        bytes.insert(bytes.end(), e.begin(), e.end());
    }
    return bytes;
}

// A bundle `levels` deep as wire bytes: empty bundles, the innermost holding
// one "/deep" message. Built from the inside out; each level costs 20 bytes
// (16 for "#bundle" and the timetag, 4 for the size field).
static std::vector<uint8_t> deepBundleBytes(int levels) {
    std::vector<uint8_t> bytes = rawBundle({ rawMessage("/deep", "", {}) });
    for (int n = 1; n < levels; ++n) {
        std::vector<uint8_t> prefix = tcx::osc::Bundle().toBytes();
        appendBe32(prefix, uint32_t(bytes.size()));
        bytes.insert(bytes.begin(), prefix.begin(), prefix.end());
    }
    return bytes;
}

// The deepest bundle that fits in the 65,536-byte datagram bound.
static int maxDeepLevels() {
    int levels = 1;
    while (deepBundleBytes(1).size() + 20 * size_t(levels) <= 65536) ++levels;
    return levels;
}

// Levels of a parsed deepBundleBytes() tree, by walking the first child.
static int bundleDepth(const tcx::osc::Bundle& root) {
    int depth = 1;
    const tcx::osc::Bundle* b = &root;
    while (const tcx::osc::Bundle* child = b->getElementCount() ? b->bundleAt(0) : nullptr) { b = child; ++depth; }
    return depth;
}

// One argument of each OSC 1.0 tag: how to add it, its wire bytes, and a
// check of the parsed value at index i.
struct TypeCase {
    char tag;
    void (*add)(tcx::osc::Message&);
    std::vector<uint8_t> data;
    bool (*check)(const tcx::osc::Message&, size_t);
};

static const std::vector<TypeCase>& typeCases() {
    static const std::vector<TypeCase> cases = {
        { 'i', [](tcx::osc::Message& m) { m.addInt(-2); }, { 0xFF, 0xFF, 0xFF, 0xFE },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsInt(i) == -2 && m.getArgAsInt64(i) == -2; } },
        { 'f', [](tcx::osc::Message& m) { m.addFloat(1.5f); }, { 0x3F, 0xC0, 0x00, 0x00 },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsFloat(i) == 1.5f && m.getArgAsDouble(i) == 1.5; } },
        { 's', [](tcx::osc::Message& m) { m.addString("ab"); }, { 'a', 'b', 0, 0 },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsString(i) == "ab"; } },
        { 'b', [](tcx::osc::Message& m) { const uint8_t b[3] = { 9, 8, 7 }; m.addBlob(b, 3); },
          { 0, 0, 0, 3, 9, 8, 7, 0 },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsBlob(i) == std::vector<uint8_t>({ 9, 8, 7 }); } },
        { 'T', [](tcx::osc::Message& m) { m.addBool(true); }, {},
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsBool(i); } },
        { 'F', [](tcx::osc::Message& m) { m.addBool(false); }, {},
          [](const tcx::osc::Message& m, size_t i) { return !m.getArgAsBool(i); } },
        { 'h', [](tcx::osc::Message& m) { m.addInt64(-int64_t(0x0102030405060708LL)); },
          { 0xFE, 0xFD, 0xFC, 0xFB, 0xFA, 0xF9, 0xF8, 0xF8 },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsInt64(i) == -int64_t(0x0102030405060708LL); } },
        { 'd', [](tcx::osc::Message& m) { m.addDouble(-2.5); }, { 0xC0, 0x04, 0, 0, 0, 0, 0, 0 },
          [](const tcx::osc::Message& m, size_t i) {
              return m.getArgAsDouble(i) == -2.5 && m.getArgAsFloat(i) == -2.5f && m.getArgAsInt(i) == -2;
          } },
        { 't', [](tcx::osc::Message& m) { m.addTimetag(0x0102030405060708ULL); }, { 1, 2, 3, 4, 5, 6, 7, 8 },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsTimetag(i) == 0x0102030405060708ULL; } },
        { 'S', [](tcx::osc::Message& m) { m.addSymbol("sym"); }, { 's', 'y', 'm', 0 },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsSymbol(i) == "sym" && m.getArgAsString(i) == "sym"; } },
        { 'c', [](tcx::osc::Message& m) { m.addChar('A'); }, { 0, 0, 0, 'A' },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsChar(i) == 'A'; } },
        { 'r', [](tcx::osc::Message& m) { m.addRgba({ 1, 2, 3, 4 }); }, { 1, 2, 3, 4 },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsRgba(i) == tcx::osc::Rgba{ 1, 2, 3, 4 }; } },
        { 'm', [](tcx::osc::Message& m) { m.addMidi({ 0, 0x90, 60, 100 }); }, { 0, 0x90, 60, 100 },
          [](const tcx::osc::Message& m, size_t i) { return m.getArgAsMidi(i) == tcx::osc::Midi{ 0, 0x90, 60, 100 }; } },
        { 'N', [](tcx::osc::Message& m) { m.addNil(); }, {},
          [](const tcx::osc::Message& m, size_t i) { return m.getArgType(i) == 'N'; } },
        { 'I', [](tcx::osc::Message& m) { m.addImpulse(); }, {},
          [](const tcx::osc::Message& m, size_t i) { return m.getArgType(i) == 'I'; } },
        { '[', [](tcx::osc::Message& m) { m.addArrayBegin(); }, {},
          [](const tcx::osc::Message& m, size_t i) { return m.getArgType(i) == '['; } },
        { ']', [](tcx::osc::Message& m) { m.addArrayEnd(); }, {},
          [](const tcx::osc::Message& m, size_t i) { return m.getArgType(i) == ']'; } },
    };
    return cases;
}

// Every tag in one message, in typeCases() order ('[' then ']' at the end
// make an empty array), and the same message as wire bytes.
static tcx::osc::Message makeEveryTypeMessage() {
    tcx::osc::Message m("/types");
    for (const TypeCase& c : typeCases()) c.add(m);
    return m;
}

static std::vector<uint8_t> everyTypeBytes() {
    std::string tags;
    std::vector<uint8_t> args;
    for (const TypeCase& c : typeCases()) {
        tags += c.tag;
        args.insert(args.end(), c.data.begin(), c.data.end());
    }
    return rawMessage("/types", tags, args);
}

// Every argument of `m` passes the typeCases() check for its tag
static bool everyTypeMatches(const tcx::osc::Message& m) {
    const auto& cases = typeCases();
    if (m.getArgCount() != cases.size()) return false;
    for (size_t i = 0; i < cases.size(); ++i) {
        if (m.getArgType(i) != cases[i].tag || !cases[i].check(m, i)) return false;
    }
    return true;
}

// ----- getter table ----------------------------------------------------------
// The number of arguments an tcx::osc::Message stores a value object for (only the
// tags with data). tcx::osc::Message names this struct as a friend.
namespace tcx::osc {
struct OscMessageTestAccess {
    static size_t storedArgCount(const tcx::osc::Message& m) { return m.args_.size(); }
};
}  // namespace tcx::osc
using osc::OscMessageTestAccess;

// Every getter's result at index i, as one line of text: the tag ('-' when
// there is none), then each getter whose result is not its default value
static std::string getterRow(const tcx::osc::Message& m, size_t i) {
    std::string row(1, m.getArgType(i) ? m.getArgType(i) : '-');
    char buf[64];
    auto add = [&](const char* name, const std::string& value) { row += std::string(" ") + name + "=" + value; };
    if (m.getArgAsInt(i) != 0) add("int", std::to_string(m.getArgAsInt(i)));
    if (m.getArgAsFloat(i) != 0.0f) { std::snprintf(buf, sizeof(buf), "%g", double(m.getArgAsFloat(i))); add("float", buf); }
    if (m.getArgAsInt64(i) != 0) add("int64", std::to_string(m.getArgAsInt64(i)));
    if (m.getArgAsDouble(i) != 0.0) { std::snprintf(buf, sizeof(buf), "%g", m.getArgAsDouble(i)); add("double", buf); }
    if (!m.getArgAsString(i).empty()) add("str", "'" + m.getArgAsString(i) + "'");
    if (!m.getArgAsSymbol(i).empty()) add("sym", "'" + m.getArgAsSymbol(i) + "'");
    if (!m.getArgAsBlob(i).empty()) {
        std::string blob;
        for (uint8_t v : m.getArgAsBlob(i)) blob += (blob.empty() ? "" : ",") + std::to_string(v);
        add("blob", "[" + blob + "]");
    }
    if (m.getArgAsBool(i)) add("bool", "1");
    if (m.getArgAsTimetag(i) != 0) add("tt", std::to_string(m.getArgAsTimetag(i)));
    if (m.getArgAsChar(i) != '\0') add("char", std::to_string(int(m.getArgAsChar(i))));
    const tcx::osc::Rgba c = m.getArgAsRgba(i);
    if (c != tcx::osc::Rgba{}) {
        std::snprintf(buf, sizeof(buf), "%d,%d,%d,%d", c.r, c.g, c.b, c.a);
        add("rgba", buf);
    }
    const tcx::osc::Midi mi = m.getArgAsMidi(i);
    if (mi != tcx::osc::Midi{}) {
        std::snprintf(buf, sizeof(buf), "%d,%d,%d,%d", mi.port, mi.status, mi.data1, mi.data2);
        add("midi", buf);
    }
    return row;
}

// The getter rows of `m` are `expected`: one row per argument, then one row
// for the index past the last argument. Prints the rows that differ.
static bool rowsMatch(const tcx::osc::Message& m, const std::vector<std::string>& expected) {
    bool same = m.getArgCount() + 1 == expected.size();
    if (!same) std::printf("  (%zu arguments, %zu expected)\n", m.getArgCount(), expected.size() - 1);
    for (size_t i = 0; i < expected.size(); ++i) {
        const std::string row = getterRow(m, i);
        if (row != expected[i]) {
            same = false;
            std::printf("  [%zu] got      %s\n  [%zu] expected %s\n", i, row.c_str(), i, expected[i].c_str());
        }
    }
    return same;
}

// Tags with and without data, mixed: i T s N f [ i ] b F h I
static void addMixedArgs(tcx::osc::Message& m) {
    const uint8_t blob[2] = { 1, 2 };
    m.addInt(5).addBool(true).addString("hi").addNil().addFloat(2.5f)
     .addArrayBegin().addInt(-3).addArrayEnd().addBlob(blob, 2).addBool(false)
     .addInt64(int64_t(1) << 40).addImpulse();
}

static tcx::osc::Message makeMixedMessage() {
    tcx::osc::Message m("/mix");
    addMixedArgs(m);
    return m;
}

static std::vector<uint8_t> mixedBytes() {
    return rawMessage("/mix", "iTsNf[i]bFhI",
                      { 0, 0, 0, 5,                // i 5
                        'h', 'i', 0, 0,            // s "hi"
                        0x40, 0x20, 0, 0,          // f 2.5
                        0xFF, 0xFF, 0xFF, 0xFD,    // i -3
                        0, 0, 0, 2, 1, 2, 0, 0,    // b {1, 2}
                        0, 0, 1, 0, 0, 0, 0, 0 }); // h 1 << 40
}

static void listenerTeardown() {
    for (bool destroy : {false, true}) {
        for (int kind = 0; kind < 3; ++kind) {
            auto receiver = std::make_unique<tcx::osc::Receiver>();
            const int candidates[4] = {27960, 28960, 29960, 30960};
            const int port = bindFirstFree(*receiver, candidates);
            check("listener teardown: bind loopback port", port != 0);
            if (!port) continue;
            std::mutex mutex;
            std::condition_variable changed;
            bool completed = false;
            bool closed = false;
            auto teardown = [&](auto&) {
                if (destroy) { receiver.reset(); closed = true; }
                else { receiver->close(); closed = !receiver->isListening() && receiver->getPort() == 0; }
            };
            auto finish = [&](auto&) {
                std::lock_guard lock(mutex);
                completed = true;
                changed.notify_all();
            };
            tc::EventListener first, last;
            if (kind == 0) {
                first = receiver->onMessage.listen(teardown);
                last = receiver->onMessage.listen(finish);
            } else if (kind == 1) {
                first = receiver->onBundle.listen(teardown);
                last = receiver->onBundle.listen(finish);
            } else {
                first = receiver->onError.listen(teardown);
                last = receiver->onError.listen(finish);
            }
            tcx::osc::Message message("/teardown");
            std::vector<uint8_t> bytes;
            if (kind == 0) bytes = message.toBytes();
            else if (kind == 1) {
                tcx::osc::Bundle bundle;
                bundle.addMessage(message).addMessage(message);
                bytes = bundle.toBytes();
            } else bytes = {1};
            tc::UdpSocket sender;
            sender.create();
            check("listener teardown: send loopback packet", sender.sendTo("127.0.0.1", port, bytes.data(), bytes.size()));
            std::unique_lock lock(mutex);
            const bool finished = changed.wait_for(lock, std::chrono::seconds(10), [&] { return completed; });
            check(destroy ? "destroy from OSC listener returns through snapshot"
                          : "close from OSC listener returns through snapshot", finished && closed);
        }
    }
}

void testStorageBounds(bool useNetwork);

int main(int argc, char** argv) {
    const bool headless = argc > 1 && std::string(argv[1]) == "--headless";
    tc::getMainThreadId();
    testStorageBounds(!headless);
    const std::string GROUP_A = "239.77.0.1";
    const std::string GROUP_B = "239.77.0.2";
    static const int UNI_PORTS[4] = { 17110, 18110, 19110, 27110 };
    static const int MC_PORTS[4]  = { 17111, 18111, 19111, 27111 };  // joined receiver
    static const int NEST_PORTS[4] = { 17112, 18112, 19112, 27112 };  // bundle nesting
    static const int SIZE_PORTS[4] = { 17113, 18113, 19113, 27113 };  // size checks
    static const int POLL_PORTS[4] = { 17114, 18114, 19114, 27114 };  // getNextMessage() only
    static const int QUEUE_PORTS[4] = { 17115, 18115, 19115, 27115 }; // queue overflow
    static const int TYPE_PORTS[4] = { 17116, 18116, 19116, 27116 };  // OSC 1.0 type tags

    // Keep POSIX multicast tests on loopback: default NIC routes may be absent
    // or filter local multicast, even when sendTo() succeeds. Linux supports
    // multicast on loopback when the interface is selected explicitly.
    // Windows runners use the default interface.
#if defined(__APPLE__) || defined(__linux__)
    const std::string MIF = "127.0.0.1";
#else
    const std::string MIF = "";  // default route
#endif

    tcx::osc::Sender tx;
    if (!headless) {
    tx.setMulticastTTL(1);            // stay on local subnet
    tx.setMulticastLoopback(true);    // deliver to local listeners on this host
    tx.setMulticastInterface(MIF);

    // Compare wildcard binds throughout: exclusivity is against the same address.
    // Unicast data-path fixtures below continue to use loopback.
    {
        tcx::osc::Receiver owner;
        const int occupied = bindFirstFree(owner, UNI_PORTS, false);
        check("exclusive: first receiver bound", occupied != 0);
        if (occupied) {
            tcx::osc::Receiver second;
            auto expectSetupFailure = [&](const char* name, auto setup, const std::string& detail) {
                std::atomic<int> errors{0}, logs{0};
                std::atomic<bool> detailSeen{false};
                tc::EventListener errorListener = second.onError.listen([&](std::string& msg) {
                    ++errors;
                    if (msg.find(detail) != std::string::npos) detailSeen = true;
                });
                tc::EventListener logListener = tc::getLogger().onLog.listen([&](tc::LogEventArgs& e) {
                    if (e.level == tc::LogLevel::Error &&
                        e.message.find("UdpSocket:") != std::string::npos) ++logs;
                });
                check(name, !setup());
                check("setup failure: exactly one matching onError", errors == 1 && detailSeen);
                check("setup failure: exactly one Error log", logs == 1);
                check("setup failure: receiver is not listening", !second.isListening());
            };
            expectSetupFailure("exclusive: second setup fails",
                [&] { return second.setup(occupied); }, std::to_string(occupied));
            tcx::osc::OscReceiverTestAccess::socket(second).setBindAddress("");
            expectSetupFailure("exclusive: shared setup cannot take owned port",
                [&] { return second.setupMulticast(occupied, GROUP_A, MIF); }, std::to_string(occupied));

            // Covers Windows SO_EXCLUSIVEADDRUSE: even a later raw socket with
            // reuse enabled must not be able to bind over the exclusive receiver.
            tc::UdpSocket sharing;
            check("exclusive: competing socket enables reuse", sharing.setReuseAddress(true));
            check("exclusive: reuse socket cannot take owned port", !sharing.bind(occupied, false));
            sharing.close();

            const int candidates[4] = { occupied, MC_PORTS[0], MC_PORTS[1], MC_PORTS[2] };
            const int freePort = bindFirstFree(second, candidates, false);
            check("exclusive: bindFirstFree skips occupied port", freePort != 0 && freePort != occupied);
            second.close();

            tcx::osc::OscReceiverTestAccess::socket(second).setBindAddress("");
            expectSetupFailure("multicast setup: invalid group fails",
                [&] { return second.setupMulticast(freePort, "invalid-group", MIF); }, "Invalid multicast/interface");
            expectSetupFailure("multicast setup: invalid interface fails",
                [&] { return second.setupMulticast(freePort, GROUP_A, "invalid-interface"); }, "Invalid multicast/interface");
            if (freePort) {
                tc::UdpSocket reclaimed;
                check("multicast setup: failed join releases port", reclaimed.bind(freePort, false));
            }
        }
    }

#if defined(__linux__)
    // Linux also refuses a wildcard reuse bind over an exclusive loopback bind.
    // macOS and Windows allow this different-address combination.
    {
        tc::UdpSocket owner, sharing;
        owner.setBindAddress("127.0.0.1");
        const bool bound = owner.bind(0, false);
        check("Linux: exclusive loopback socket bound", bound);
        if (bound) {
            check("Linux: wildcard socket enables address reuse", sharing.setReuseAddress(true));
            check("Linux: wildcard socket enables port reuse", sharing.setReusePort(true));
            check("Linux: wildcard reuse cannot share exclusive loopback port",
                  !sharing.bind(owner.getLocalPort(), false));
        }
    }
#endif

    // Both receivers must receive the same multicast datagram on a shared port.
    {
        tcx::osc::Receiver first, second;
        const int port = bindFirstFree(first, MC_PORTS, false);
        check("shared multicast: candidate port found", port != 0);
        first.close();
        tcx::osc::Message message("/shared");
        message.addInt(400);
        if (port && !tx.sendTo(GROUP_A, port, message)) {
            std::printf("shared multicast: SKIP (no multicast route on this host)\n");
        } else if (port) {
            const bool firstReady = first.setupMulticast(port, GROUP_A, MIF);
            const bool secondReady = second.setupMulticast(port, GROUP_A, MIF);
            check("shared multicast: first setupMulticast succeeds", firstReady);
            check("shared multicast: second setupMulticast succeeds", secondReady);
            if (firstReady && secondReady) {
                first.hasNewMessage();
                second.hasNewMessage();
                tcx::osc::Message gotFirst, gotSecond;
                bool receivedFirst = false, receivedSecond = false;
                // Use the existing bounded receive polling budget. Success is
                // determined by message contents, never by elapsed time.
                for (int i = 0; i < 40 && !(receivedFirst && receivedSecond); ++i) {
                    tx.sendTo(GROUP_A, port, message);
                    sleepMs(25);
                    if (!receivedFirst) receivedFirst = first.getNextMessage(gotFirst);
                    if (!receivedSecond) receivedSecond = second.getNextMessage(gotSecond);
                }
                check("shared multicast: first receives intact message",
                      receivedFirst && sameMessage(gotFirst, message));
                check("shared multicast: second receives intact message",
                      receivedSecond && sameMessage(gotSecond, message));
                check("shared multicast: leave group still works", second.leaveMulticast(GROUP_A, MIF));
                check("shared multicast: rejoin group still works", second.joinMulticast(GROUP_A, MIF));
            }
            second.close();
            // Reusing a receiver for setup() must clear its old sharing options.
            check("exclusive: switch from multicast to unicast", first.setup(port));
            check("exclusive: switched receiver rejects sharing socket",
                  !second.setupMulticast(port, GROUP_A, MIF));
        }
    }

    // ----- 1. unicast loopback (baseline) ------------------------------------
    {
        tcx::osc::Receiver rx;
        const int portUni = bindFirstFree(rx, UNI_PORTS);
        check("unicast: receiver bound", portUni != 0);
        if (portUni) std::printf("  (unicast port %d)\n", portUni);

        tcx::osc::Message m("/uni");
        m.addInt(42);
        tcx::osc::Message got;
        bool ok = sendAndRecv(rx, tx, "127.0.0.1", portUni, m, got) == Recv::Received;
        check("unicast: message received", ok);
        check("unicast: address == /uni", ok && got.getAddress() == "/uni");
        check("unicast: arg == 42", ok && got.getArgCount() == 1 && got.getArgAsInt(0) == 42);
        // T/F tags carry no payload: 5000 elements exceed the former 4096 cap
        // while the whole datagram fits macOS's default 9216-byte UDP limit.
        constexpr size_t sampleCount = 5000;
        tcx::osc::Message samples("/samples");
        for (size_t i = 0; i < sampleCount; ++i) samples.addBool(i % 2 == 0);
        check("unicast: >4096 elements fit the platform datagram limit",
              samples.getArgCount() > 4096 && samples.toBytes().size() <= 9216);
        rx.hasNewMessage();
        check("unicast: send 5000 bools", tx.sendTo("127.0.0.1", portUni, samples));
        bool receivedSamples = false;
        const auto sampleDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!receivedSamples && std::chrono::steady_clock::now() < sampleDeadline) {
            while (rx.getNextMessage(got)) {
                if (got.getAddress() == "/samples") { receivedSamples = true; break; }
            }
            if (!receivedSamples) sleepMs(2);
        }
        bool intact = receivedSamples && got.getArgCount() == sampleCount;
        if (intact) {
            for (size_t i = 0; i < sampleCount; ++i) {
                const bool expected = i % 2 == 0;
                intact &= got.getArgType(i) == (expected ? 'T' : 'F') && got.getArgAsBool(i) == expected;
            }
        }
        check("unicast: 5000 bools received intact", intact);
        rx.close();
    }

    // ----- 2. multicast delivery to a joined group ---------------------------
    // If the host can't route multicast at all (Recv::Unroutable), skip the
    // multicast assertions rather than fail — but still run them everywhere it
    // IS routable (Linux/Windows CI, local macOS), which is the real coverage.
    {
        tcx::osc::Receiver rx;
        const int portMc = bindFirstFree(rx, MC_PORTS, false);
        check("multicast: receiver bound", portMc != 0);
        if (portMc) std::printf("  (multicast port %d)\n", portMc);
        check("multicast: joinMulticast(A)", rx.joinMulticast(GROUP_A, MIF));
        sleepMs(100);  // let the join settle

        tcx::osc::Message m("/mc");
        m.addInt(7);
        tcx::osc::Message got;
        Recv r = sendAndRecv(rx, tx, GROUP_A, portMc, m, got);
        if (r == Recv::Unroutable) {
            std::printf("%-56s %s\n", "multicast: SKIPPED (no multicast route on this host)", "SKIP");
            std::fflush(stdout);
        } else {
            check("multicast: joined receiver got it", r == Recv::Received);
            check("multicast: address == /mc", r == Recv::Received && got.getAddress() == "/mc");
            check("multicast: arg == 7", r == Recv::Received && got.getArgCount() == 1 && got.getArgAsInt(0) == 7);

            // 3. scoping: traffic for a group NOBODY joined must not arrive — this
            // is what proves multicast is join-gated. (We deliberately do NOT test
            // "a non-member socket on another port" here: IPv4 membership is an
            // interface-level IGMP concept, so once ANY socket on the host joins a
            // group, the kernel may deliver that group's datagrams to other sockets
            // bound to the matching port too — true on Linux. So the robust
            // invariant is per-GROUP, tested with a group that has no members.)
            tcx::osc::Message mb("/other");
            mb.addInt(99);
            check("scoping: unjoined group's traffic does not reach the receiver",
                  sendAndExpectNone(rx, tx, GROUP_B, portMc, mb) == Recv::NotReceived);
        }
        rx.close();
    }

    } // network setup and basic delivery

    // ----- 4. bundle nesting (parser) ----------------------------------------
    // Nesting has no depth limit of its own. 16 was the old cap, so 17 and
    // beyond must parse with every level kept; a nested bundle that fails
    // still rejects the whole bundle.
    {
        bool ok = false;
        bool allKept = true;
        for (int levels : { 16, 17, 100 }) {
            std::vector<uint8_t> bytes = makeNestedBundle(levels).toBytes();
            tcx::osc::Bundle parsed = tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok);
            allKept = allKept && ok && countMessages(parsed) == levels;
        }
        check("nesting: 16, 17 and 100 levels parse, every level kept", allKept);

        std::vector<uint8_t> shortChild = bundleWithShortChild();
        tcx::osc::Bundle::fromBytes(shortChild.data(), shortChild.size(), ok);
        check("nesting: a failing nested bundle fails the whole", !ok);

        // As deep as fits in the 65,536-byte bound, on a 64 KiB stack: parse
        // (preflight too), dispatch through an tcx::osc::Receiver, copy, serialize,
        // copy-assign and free. Any step that recursed per level would
        // overflow the stack.
        const int deepest = maxDeepLevels();
        const std::vector<uint8_t> deepBytes = deepBundleBytes(deepest);
        check("nesting: deepest test packet is the datagram bound or just under",
              deepest > 3000 && deepBytes.size() <= 65536 && deepBytes.size() + 20 > 65536);
        bool parsedOk = false, depthKept = false, copyOk = false, bytesRoundTrip = false;
        bool assignOk = false, movedOk = false;
        int dispatchedBundles = 0, dispatchedMessages = 0, dispatchedErrors = 0;
        runOnSmallStack(64 * 1024, [&] {
            bool parseOk = false;
            tcx::osc::Bundle parsed = tcx::osc::Bundle::fromBytes(deepBytes.data(), deepBytes.size(), parseOk);
            parsedOk = parseOk;
            depthKept = parseOk && bundleDepth(parsed) == deepest && countMessages(parsed) == 1;
            tcx::osc::Bundle copy(parsed);
            copyOk = bundleDepth(copy) == deepest && countMessages(copy) == 1;
            bytesRoundTrip = parsed.toBytes() == deepBytes && copy.toBytes() == deepBytes;
            tcx::osc::Bundle assigned;
            assigned = copy;
            assignOk = bundleDepth(assigned) == deepest;
            tcx::osc::Bundle moved(std::move(assigned));
            movedOk = bundleDepth(moved) == deepest;

            tcx::osc::Receiver rx;
            tc::EventListener bundleSub = rx.onBundle.listen([&](tcx::osc::Bundle&) { ++dispatchedBundles; });
            tc::EventListener messageSub = rx.onMessage.listen([&](tcx::osc::Message&) { ++dispatchedMessages; });
            tc::EventListener errorSub = rx.onError.listen([&](std::string&) { ++dispatchedErrors; });
            tcx::osc::OscReceiverTestAccess::parse(rx, deepBytes);
        });   // parsed, copy, moved and the receiver are freed here, on the small stack
        check("nesting: deepest packet parses on a 64 KiB stack", parsedOk);
        check("nesting: deepest packet keeps every level", depthKept);
        check("nesting: deepest bundle copies (copy and assign) and moves", copyOk && assignOk && movedOk);
        check("nesting: deepest bundle serializes back to the same bytes", bytesRoundTrip);
        check("nesting: deepest packet dispatches every level once, no error",
              dispatchedBundles == deepest && dispatchedMessages == 1 && dispatchedErrors == 0);
    }

    if (!headless) {
    // ----- 5. bundle nesting through tcx::osc::Receiver -----------------------------
    // Each packet is sent once over unicast loopback, then a "/sync" message.
    // Loopback keeps the order of datagrams from one socket, so once the sync
    // arrives the receive thread has finished the packet before it.
    {
        tcx::osc::Receiver rx;
        const int port = bindFirstFree(rx, NEST_PORTS);
        check("nesting: receiver bound", port != 0);

        std::mutex mtx;  // guards the counters below (listeners run on the receive thread)
        std::map<std::string, int> perAddress;
        int messages = 0, errors = 0, bundles = 0, syncSeen = 0;
        std::vector<const tcx::osc::Bundle*> chain;  // bundles notified for the current packet
        bool sameObjects = true;

        tc::EventListener msgListener = rx.onMessage.listen([&](tcx::osc::Message& m) {
            std::lock_guard<std::mutex> lock(mtx);
            if (m.getAddress() == "/sync") { syncSeen = m.getArgAsInt(0); return; }
            ++messages;
            ++perAddress[m.getAddress()];
        });
        tc::EventListener errListener = rx.onError.listen([&](std::string&) {
            std::lock_guard<std::mutex> lock(mtx);
            ++errors;
        });
        tc::EventListener bundleListener = rx.onBundle.listen([&](tcx::osc::Bundle& b) {
            std::lock_guard<std::mutex> lock(mtx);
            ++bundles;
            // A nested bundle must be the parent's own element, not a copy of it.
            // (The parent is still being dispatched, so the pointer is live.)
            if (!chain.empty()) {
                const tcx::osc::Bundle* parent = chain.back();
                if (parent->bundleAt(parent->getElementCount() - 1) != &b) sameObjects = false;
            }
            chain.push_back(&b);
        });

        tc::UdpSocket raw;  // sends the bytes exactly as built
        int token = 0;
        // Send `packet` once and wait for the sync after it (false on timeout).
        auto deliver = [&](const std::vector<uint8_t>& packet) {
            {
                std::lock_guard<std::mutex> lock(mtx);
                perAddress.clear();
                messages = errors = bundles = 0;
                chain.clear();
                sameObjects = true;
            }
            ++token;
            raw.sendTo("127.0.0.1", port, packet.data(), packet.size());
            tcx::osc::Message sync("/sync");
            sync.addInt(token);
            std::vector<uint8_t> syncBytes = sync.toBytes();
            for (int i = 0; i < 80; ++i) {
                if (i % 10 == 0) raw.sendTo("127.0.0.1", port, syncBytes.data(), syncBytes.size());
                sleepMs(25);
                std::lock_guard<std::mutex> lock(mtx);
                if (syncSeen == token) return true;
            }
            return false;
        };

        if (port != 0) {
            // 10 levels, one message per level
            bool got = deliver(makeNestedBundle(10).toBytes());
            {
                std::lock_guard<std::mutex> lock(mtx);
                bool eachOnce = perAddress.size() == 10;
                for (int n = 1; n <= 10; ++n) {
                    auto it = perAddress.find("/level/" + std::to_string(n));
                    eachOnce = eachOnce && it != perAddress.end() && it->second == 1;
                }
                check("nesting: 10 levels: each message delivered once", got && eachOnce && messages == 10);
                check("nesting: 10 levels: one onBundle per level", got && bundles == 10);
                check("nesting: 10 levels: no parse error", got && errors == 0);
                check("dispatch: nested bundles passed by reference", got && bundles == 10 && sameObjects);
            }

            // Past the former cap of 16 levels
            got = deliver(makeNestedBundle(17).toBytes());
            {
                std::lock_guard<std::mutex> lock(mtx);
                check("nesting: 17 levels delivered",
                      got && messages == 17 && bundles == 17 && errors == 0 && sameObjects);
            }

            // Hundreds of levels in one datagram of a size every OS delivers over
            // loopback (8,012 bytes): macOS refuses to send a UDP datagram over
            // net.inet.udp.maxdgram (9,216 by default), which is a property of
            // the transport, not of the parser. The deepest packet that fits
            // the 65,536-byte bound goes through tcx::osc::Receiver's own dispatch
            // without a socket in section 4.
            const std::vector<uint8_t> hundreds = deepBundleBytes(400);
            check("nesting: the 400-level packet fits a portable datagram", hundreds.size() < 9000);
            got = deliver(hundreds);
            {
                std::lock_guard<std::mutex> lock(mtx);
                check("nesting: 400 levels delivered",
                      got && messages == 1 && bundles == 400 && errors == 0 && sameObjects);
            }

            // A nested bundle that fails to parse
            got = deliver(bundleWithShortChild());
            {
                std::lock_guard<std::mutex> lock(mtx);
                check("nesting: failing nested bundle: onError once", got && errors == 1);
                check("nesting: failing nested bundle: nothing delivered", got && messages == 0 && bundles == 0);
            }
        }
        rx.close();
    }

    } // network-only scenarios

    // ----- 6. size checks (parser) -------------------------------------------
    // A packet parses only if every element and blob is there in full; valid
    // packets of every shape parse as before.
    {
        bool ok = false;

        // Valid packets
        tcx::osc::Message shapes = makeEveryShapeMessage();
        std::vector<uint8_t> bytes = shapes.toBytes();
        tcx::osc::Message parsedMsg = tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("sizes: every argument shape round-trips", ok && sameMessage(parsedMsg, shapes));

        const uint8_t addressOnly[4] = { '/', 'a', 0, 0 };  // no type tag string
        parsedMsg = tcx::osc::Message::fromBytes(addressOnly, sizeof(addressOnly), ok);
        check("sizes: message without type tags parses", ok && parsedMsg.getAddress() == "/a");

        tcx::osc::Bundle shapesBundle = makeEveryShapeBundle();
        bytes = shapesBundle.toBytes();
        tcx::osc::Bundle parsed = tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok);
        bool sameTree = ok && parsed.getElementCount() == 7 &&
                        sameMessage(parsed.getMessageAt(0), makeEveryShapeMessage()) &&
                        parsed.getMessageAt(4).getAddress() == "/abcd" &&
                        parsed.bundleAt(5) && parsed.bundleAt(5)->getElementCount() == 0 &&
                        parsed.bundleAt(6) && parsed.bundleAt(6)->getMessageAt(0).getAddress() == "/inner";
        check("sizes: bundle of every shape round-trips", sameTree);

        bytes = tcx::osc::Bundle().toBytes();
        parsed = tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok);
        check("sizes: empty bundle parses", ok && parsed.getElementCount() == 0);

        // Sizes that use exactly the data left
        bytes = bundleWithElementSize(sizeExactlyLeft);
        parsed = tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok);
        check("sizes: bundle element that ends at the end parses",
              ok && parsed.getElementCount() == 2 && parsed.getMessageAt(1).getAddress() == "/x");

        bytes = messageWithBlobSize(sizeExactlyLeft);
        parsedMsg = tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("sizes: blob that ends at the end parses",
              ok && parsedMsg.getArgAsBlob(0) == std::vector<uint8_t>({ 1, 2, 3, 4 }));

        // Sizes past the end
        for (const BadSize& bad : BAD_SIZES) {
            bytes = bundleWithElementSize(bad.sizeFor);
            parsed = tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok);
            check(("sizes: bundle element size " + std::string(bad.name) + " fails").c_str(),
                  !ok && parsed.getElementCount() == 0);

            bytes = messageWithBlobSize(bad.sizeFor);
            tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
            check(("sizes: blob size " + std::string(bad.name) + " fails").c_str(), !ok);
        }

        // A size field cut short after the last element
        bool allFail = true;
        for (int extra = 1; extra <= 3; ++extra) {
            bytes = shapesBundle.toBytes();
            bytes.insert(bytes.end(), size_t(extra), uint8_t(0));
            tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok);
            allFail = allFail && !ok;
        }
        check("sizes: bundle with 1-3 bytes after the last element fails", allFail);

        // An argument after padding that runs past the end: the string "abcde"
        // and the 5-byte blob each need 3 more bytes of padding, so the int
        // after them has no data.
        bytes = messageWithArgBytes("si", { 'a', 'b', 'c', 'd', 'e', 0 });
        tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("sizes: int after a string cut in its padding fails", !ok);

        bytes = messageWithArgBytes("bi", { 0, 0, 0, 5, 1, 2, 3, 4, 5 });
        tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("sizes: int after a blob cut in its padding fails", !ok);
    }

    if (!headless) {
    // ----- 7. size checks through tcx::osc::Receiver --------------------------------
    // Same sync scheme as section 5: each packet, then a "/sync" message.
    {
        tcx::osc::Receiver rx;
        const int port = bindFirstFree(rx, SIZE_PORTS);
        check("sizes: receiver bound", port != 0);

        std::mutex mtx;  // guards the counters below (listeners run on the receive thread)
        int messages = 0, errors = 0, bundles = 0, syncSeen = 0;
        tc::EventListener msgListener = rx.onMessage.listen([&](tcx::osc::Message& m) {
            std::lock_guard<std::mutex> lock(mtx);
            if (m.getAddress() == "/sync") { syncSeen = m.getArgAsInt(0); return; }
            ++messages;
        });
        tc::EventListener errListener = rx.onError.listen([&](std::string&) {
            std::lock_guard<std::mutex> lock(mtx);
            ++errors;
        });
        tc::EventListener bundleListener = rx.onBundle.listen([&](tcx::osc::Bundle&) {
            std::lock_guard<std::mutex> lock(mtx);
            ++bundles;
        });

        tc::UdpSocket raw;
        int token = 0;
        auto deliver = [&](const std::vector<uint8_t>& packet) {
            {
                std::lock_guard<std::mutex> lock(mtx);
                messages = errors = bundles = 0;
            }
            ++token;
            raw.sendTo("127.0.0.1", port, packet.data(), packet.size());
            tcx::osc::Message sync("/sync");
            sync.addInt(token);
            std::vector<uint8_t> syncBytes = sync.toBytes();
            for (int i = 0; i < 80; ++i) {
                if (i % 10 == 0) raw.sendTo("127.0.0.1", port, syncBytes.data(), syncBytes.size());
                sleepMs(25);
                std::lock_guard<std::mutex> lock(mtx);
                if (syncSeen == token) return true;
            }
            return false;
        };
        // Exactly one parse error and nothing delivered
        auto rejected = [&](const std::vector<uint8_t>& packet) {
            bool got = deliver(packet);
            std::lock_guard<std::mutex> lock(mtx);
            return got && errors == 1 && messages == 0 && bundles == 0;
        };

        if (port != 0) {
            // 6 messages (the every-shape one, 4 addresses, "/inner"), 3 bundles
            bool got = deliver(makeEveryShapeBundle().toBytes());
            {
                std::lock_guard<std::mutex> lock(mtx);
                check("sizes: bundle of every shape delivered",
                      got && messages == 6 && bundles == 3 && errors == 0);
            }

            got = deliver(bundleWithElementSize(sizeExactlyLeft));
            {
                std::lock_guard<std::mutex> lock(mtx);
                check("sizes: element that ends at the end delivered",
                      got && messages == 2 && bundles == 1 && errors == 0);
            }

            for (const BadSize& bad : BAD_SIZES) {
                check(("sizes: rx: bundle element size " + std::string(bad.name) + " rejected").c_str(),
                      rejected(bundleWithElementSize(bad.sizeFor)));
            }
            check("sizes: rx: blob past the end rejected",
                  rejected(messageWithBlobSize(BAD_SIZES[0].sizeFor)));
        }
        rx.close();
    }

    // ----- 8. polling with getNextMessage() only -----------------------------
    // No hasNewMessage() call anywhere: getNextMessage() has to enable the
    // queue by itself (sendAndRecv() would enable it through hasNewMessage()).
    {
        tcx::osc::Receiver rx;
        const int port = bindFirstFree(rx, POLL_PORTS);
        check("poll: receiver bound", port != 0);

        tcx::osc::Message m("/poll");
        m.addInt(5);
        tcx::osc::Message got;
        bool received = false;
        for (int i = 0; port != 0 && i < 40 && !received; ++i) {
            tx.sendTo("127.0.0.1", port, m);
            sleepMs(25);
            received = rx.getNextMessage(got);
        }
        check("poll: getNextMessage() alone receives",
              received && got.getAddress() == "/poll" && got.getArgCount() == 1 &&
              got.getArgAsInt(0) == 5);
        rx.close();
    }

    // ----- 9. queue overflow: drop the oldest, count, first-loss log --------
    {
        tc::internal::drainMainThreadQueue(); // finish reports from earlier receiver lifetimes
        // Log lines from tcxOsc, and whether each came from this (the polling) thread
        std::mutex logMtx;
        std::vector<std::string> oscLogs;
        bool logOffThread = false;
        const std::thread::id mainThread = std::this_thread::get_id();
        tc::EventListener logListener = tc::getLogger().onLog.listen([&](tc::LogEventArgs& e) {
            if (e.message.find("[tcxOsc]") == std::string::npos) return;
            std::lock_guard<std::mutex> lock(logMtx);
            oscLogs.push_back(e.message);
            if (std::this_thread::get_id() != mainThread) logOffThread = true;
        });
        auto logCount = [&] {
            std::lock_guard<std::mutex> lock(logMtx);
            return oscLogs.size();
        };
        auto lastLog = [&] {
            std::lock_guard<std::mutex> lock(logMtx);
            return oscLogs.empty() ? std::string() : oscLogs.back();
        };
        auto has = [](const std::string& s, const std::string& part) {
            return s.find(part) != std::string::npos;
        };

        const int COUNT = 150;
        tcx::osc::Bundle bundle;
        for (int i = 0; i < COUNT; ++i) {
            tcx::osc::Message m("/q");
            m.addInt(i);
            bundle.addMessage(m);
        }

        tcx::osc::Receiver rx;
        const int port = bindFirstFree(rx, QUEUE_PORTS);
        check("queue: receiver bound", port != 0);
        check("queue: default size is 1024", rx.getBufferSize() == 1024);

        // Counts "/q" messages as the receive thread dispatches them. The
        // queue push for a message happens before its listener runs, so once
        // the listener has seen all COUNT, the queue and counters are final.
        std::mutex mtx;
        int seen = 0;
        tc::EventListener msgListener = rx.onMessage.listen([&](tcx::osc::Message& m) {
            if (m.getAddress() != "/q") return;
            std::lock_guard<std::mutex> lock(mtx);
            ++seen;
        });
        // Send the bundle and wait until all of it is dispatched, without
        // draining. A datagram arrives whole or not at all, so resend only
        // when nothing arrived (loopback can drop one).
        auto deliverBundle = [&]() {
            {
                std::lock_guard<std::mutex> lock(mtx);
                seen = 0;
            }
            for (int attempt = 0; attempt < 5; ++attempt) {
                tx.sendTo("127.0.0.1", port, bundle);
                for (int i = 0; i < 40; ++i) {
                    sleepMs(25);
                    std::lock_guard<std::mutex> lock(mtx);
                    if (seen == COUNT) return true;
                }
                std::lock_guard<std::mutex> lock(mtx);
                if (seen > 0) return false;  // part of a bundle: should not happen
            }
            return false;
        };
        // Drain the queue with getNextMessage() and return the int args in
        // order. `received` counts every message handed out in this section.
        uint64_t received = 0;
        auto drain = [&]() {
            std::vector<int> ids;
            tcx::osc::Message m;
            while (rx.getNextMessage(m)) ids.push_back(m.getArgAsInt(0));
            received += ids.size();
            return ids;
        };

        if (port != 0) {
            // Default size: the whole bundle fits
            tcx::osc::Message scratch;
            rx.getNextMessage(scratch);  // enables the queue
            bool got = deliverBundle();
            std::vector<int> ids = drain();
            check("queue: default size keeps a 150-message bundle",
                  got && ids.size() == size_t(COUNT) && ids.front() == 0 && ids.back() == COUNT - 1);
            check("queue: default size drops nothing", got && rx.getDroppedMessageCount() == 0);
            check("queue: default size logs nothing", logCount() == 0);

            // Explicit size 100: the 50 oldest of the bundle are dropped
            rx.setBufferSize(100);
            check("queue: setBufferSize(100)", rx.getBufferSize() == 100);
            got = deliverBundle();
            ids = drain();
            tc::internal::drainMainThreadQueue();
            check("queue: 100 of 150 kept", got && ids.size() == 100);
            check("queue: dropped == 50", got && rx.getDroppedMessageCount() == 50);
            check("queue: received + dropped == 150",
                  got && ids.size() + rx.getDroppedMessageCount() == size_t(COUNT));
            check("queue: the oldest are the ones dropped",
                  got && ids.size() == 100 && ids.front() == 50 && ids.back() == COUNT - 1);
            const std::string line = lastLog();
            check("queue: first loss logged once automatically", logCount() == 1);
            check("queue: log names store, limit, needed and units",
                  has(line, "OSC polling queue") && has(line, "limit 100") &&
                  has(line, "needed 101 messages"));
            got = deliverBundle();
            ids = drain();
            tc::internal::drainMainThreadQueue();
            check("queue: second overflow counted (total 100)",
                  got && ids.size() == 100 && rx.getDroppedMessageCount() == 100);
            check("queue: no repeat warning", logCount() == 1);

            // Shrinking a filled queue: the discarded messages count as dropped
            rx.setBufferSize(1024);
            got = deliverBundle();  // fits whole, not drained
            check("queue: refill without drops", got && rx.getDroppedMessageCount() == 100);
            rx.setBufferSize(40);
            check("queue: shrink to 40 counts the 110 discarded",
                  got && rx.getDroppedMessageCount() == 210);
            tc::internal::drainMainThreadQueue();
            ids = drain();
            check("queue: shrink keeps the newest 40",
                  got && ids.size() == 40 && ids.front() == 110 && ids.back() == COUNT - 1);
            check("queue: shrinking preserves the first-loss gate", logCount() == 1);
            // 4 bundles delivered in this section
            check("queue: received + dropped == sent over the section",
                  got && received + rx.getDroppedMessageCount() == uint64_t(4 * COUNT));
            check("queue: drops logged only on the polling thread", !logOffThread);
        }
        rx.close();
    }

    } // network-only scenarios

    // ----- 10. OSC 1.0 type tags (parser) ------------------------------------
    // Each tag round-trips: tcx::osc::Message encodes it to the expected wire bytes,
    // and those bytes decode to the same value. Tags outside OSC 1.0, data cut
    // short, unpaired '[' / ']' and a damaged message in a bundle fail to
    // parse. A message that ends before its last zero padding parses, and the
    // missing padding is reported.
    {
        bool ok = false;
        bool padMissing = false;

        for (const TypeCase& c : typeCases()) {
            const std::string tag(1, c.tag);
            // '[' and ']' are checked as a pair, at the index of the one tested
            tcx::osc::Message m("/t");
            if (c.tag == ']') m.addArrayBegin();
            c.add(m);
            if (c.tag == '[') m.addArrayEnd();
            const std::string tags = (c.tag == '[' || c.tag == ']') ? "[]" : tag;
            const size_t at = c.tag == ']' ? 1 : 0;

            std::vector<uint8_t> expected = rawMessage("/t", tags, c.data);
            check(("types: '" + tag + "' encodes to its wire bytes").c_str(), m.toBytes() == expected);

            tcx::osc::Message parsed = tcx::osc::Message::fromBytes(expected.data(), expected.size(), ok, padMissing);
            check(("types: '" + tag + "' decodes").c_str(),
                  ok && !padMissing && parsed.getTypeTags() == tags &&
                  parsed.getArgCount() == tags.size() && parsed.getArgType(at) == c.tag &&
                  c.check(parsed, at));
        }

        // Every tag in one message, both directions
        std::vector<uint8_t> bytes = everyTypeBytes();
        check("types: every tag in one message encodes", makeEveryTypeMessage().toBytes() == bytes);
        tcx::osc::Message parsed = tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("types: every tag in one message decodes", ok && everyTypeMatches(parsed));
        check("types: a decoded message encodes to the same bytes", ok && parsed.toBytes() == bytes);

        // Tags without data keep their place: each argument is at its tag's index
        bytes = rawMessage("/p", "NI[i[h]]i",
                           { 0, 0, 0, 7, 0, 0, 0, 0, 0, 0, 0, 8, 0, 0, 0, 9 });
        parsed = tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("types: arguments stay aligned with their tags",
              ok && parsed.getArgCount() == 9 && parsed.getArgType(3) == 'i' &&
              parsed.getArgAsInt(3) == 7 && parsed.getArgType(5) == 'h' &&
              parsed.getArgAsInt64(5) == 8 && parsed.getArgType(8) == 'i' && parsed.getArgAsInt(8) == 9);

        // Tags that are not OSC 1.0 tags
        bytes = rawMessage("/p", "iui", { 0, 0, 0, 1, 0, 0, 0, 2 });
        tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("types: unknown tag between known ones fails", !ok);
        bytes = rawMessage("/p", "x", {});
        tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("types: unknown tag alone fails", !ok);

        // Fixed-size argument data 1 byte short, for each such tag
        bool allFail = true;
        for (const TypeCase& c : typeCases()) {
            if (c.data.empty() || c.tag == 's' || c.tag == 'S' || c.tag == 'b') continue;
            std::vector<uint8_t> cut(c.data.begin(), c.data.end() - 1);
            bytes = rawMessage("/p", std::string(1, c.tag), cut);
            tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
            if (ok) {
                allFail = false;
                std::printf("  ('%c' with %zu of %zu bytes parsed)\n", c.tag, cut.size(), c.data.size());
            }
        }
        check("types: i f h d t c r m 1 byte short fail", allFail);
        bytes = rawMessage("/p", "S", { 's', 'y', 'm' });  // no terminating zero
        tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("types: symbol without its terminating zero fails", !ok);
        bytes = rawMessage("/p", "Si", { 's', 'y', 'm', 0 });  // no data for the int
        tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("types: int with no data after a symbol fails", !ok);

        // '[' and ']' must pair up
        bool unpairedFail = true;
        for (const char* tags : { "]", "[", "[[]", "[]]", "][" }) {
            bytes = rawMessage("/p", tags, {});
            tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
            unpairedFail = unpairedFail && !ok;
        }
        check("types: unpaired '[' or ']' fails", unpairedFail);

        // A damaged message inside a bundle fails the whole bundle, also one
        // nesting level down
        const std::vector<uint8_t> good = rawMessage("/ok", "i", { 0, 0, 0, 1 });
        const std::vector<std::vector<uint8_t>> damaged = {
            rawMessage("/p", "iui", { 0, 0, 0, 1, 0, 0, 0, 2 }),  // unknown tag
            rawMessage("/p", "h", { 0, 0, 0, 0 }),                // int64 data short
            rawMessage("/p", "[i", { 0, 0, 0, 1 }),               // '[' not closed
            { 'x', 0, 0, 0 },                                     // not a message
        };
        bool bundleFails = true;
        for (const auto& bad : damaged) {
            bytes = rawBundle({ good, bad, good });
            tcx::osc::Bundle b = tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok);
            bundleFails = bundleFails && !ok && b.getElementCount() == 0;
            bytes = rawBundle({ good, rawBundle({ bad }) });
            tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok);
            bundleFails = bundleFails && !ok;
        }
        check("types: a damaged message fails its bundle", bundleFails);
        bytes = rawBundle({ good, everyTypeBytes() });
        tcx::osc::Bundle b = tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok, padMissing);
        check("types: a bundle with every tag parses",
              ok && !padMissing && b.getElementCount() == 2 && everyTypeMatches(b.getMessageAt(1)));

        // Zero padding missing at the end of a message: parses, reported
        struct PadCase { const char* name; std::vector<uint8_t> bytes; };
        const std::vector<PadCase> padCases = {
            { "after a string",    rawMessage("/p", "s", { 'a', 'b', 'c', 'd', 'e', 0 }) },
            { "after a symbol",    rawMessage("/p", "S", { 'a', 0 }) },
            { "after a blob",      rawMessage("/p", "b", { 0, 0, 0, 5, 1, 2, 3, 4, 5 }) },
            { "after type tags",   { '/', 'p', 0, 0, ',', 0 } },
            { "after the address", { '/', 'a', 'b', 'c', 'd', 0 } },
        };
        for (const PadCase& pc : padCases) {
            tcx::osc::Message::fromBytes(pc.bytes.data(), pc.bytes.size(), ok, padMissing);
            check(("padding: missing " + std::string(pc.name) + ": parses, reported").c_str(),
                  ok && padMissing);
        }
        parsed = tcx::osc::Message::fromBytes(padCases[0].bytes.data(), padCases[0].bytes.size(), ok);
        check("padding: string before the missing padding is intact",
              ok && parsed.getArgAsString(0) == "abcde");
        parsed = tcx::osc::Message::fromBytes(padCases[2].bytes.data(), padCases[2].bytes.size(), ok);
        check("padding: blob before the missing padding is intact",
              ok && parsed.getArgAsBlob(0) == std::vector<uint8_t>({ 1, 2, 3, 4, 5 }));
        bytes = rawMessage("/p", "s", { 'a', 'b', 'c', 'd', 'e', 0, 0, 0 });
        tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok, padMissing);
        check("padding: full padding is not reported", ok && !padMissing);
        bytes = rawBundle({ good, padCases[0].bytes });
        b = tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok, padMissing);
        check("padding: missing in a bundle's message: parses, reported",
              ok && padMissing && b.getElementCount() == 2 &&
              b.getMessageAt(1).getArgAsString(0) == "abcde");
        bytes = rawBundle({ good, good });
        tcx::osc::Bundle::fromBytes(bytes.data(), bytes.size(), ok, padMissing);
        check("padding: padded bundle is not reported", ok && !padMissing);
    }

    if (!headless) {
    // ----- 11. OSC 1.0 type tags through tcx::osc::Receiver -------------------------
    // Same sync scheme as section 5. Every tag is delivered; an unknown tag or
    // a damaged message in a bundle is one onError with nothing
    // delivered; missing padding is delivered and logged once per receiver.
    {
        std::mutex logMtx;
        size_t padLogs = 0;
        tc::EventListener logListener = tc::getLogger().onLog.listen([&](tc::LogEventArgs& e) {
            if (e.message.find("[tcxOsc]") == std::string::npos) return;
            if (e.message.find("zero padding") == std::string::npos) return;
            std::lock_guard<std::mutex> lock(logMtx);
            ++padLogs;
        });
        auto padLogCount = [&] {
            std::lock_guard<std::mutex> lock(logMtx);
            return padLogs;
        };

        const std::vector<uint8_t> good = rawMessage("/ok", "i", { 0, 0, 0, 1 });
        const std::vector<uint8_t> unknownTag = rawMessage("/p", "iui", { 0, 0, 0, 1, 0, 0, 0, 2 });
        const std::vector<uint8_t> noPad = rawMessage("/p", "s", { 'a', 'b', 'c', 'd', 'e', 0 });

        // The checks for one receiver; logsBefore is the padding warning
        // count from earlier receivers.
        auto runReceiver = [&](tcx::osc::Receiver& rx, int port, size_t logsBefore, const char* label) {
            std::mutex mtx;
            int messages = 0, errors = 0, bundles = 0, syncSeen = 0;
            tcx::osc::Message last;
            tc::EventListener msgListener = rx.onMessage.listen([&](tcx::osc::Message& m) {
                std::lock_guard<std::mutex> lock(mtx);
                if (m.getAddress() == "/sync") { syncSeen = m.getArgAsInt(0); return; }
                ++messages;
                last = m;
            });
            tc::EventListener errListener = rx.onError.listen([&](std::string&) {
                std::lock_guard<std::mutex> lock(mtx);
                ++errors;
            });
            tc::EventListener bundleListener = rx.onBundle.listen([&](tcx::osc::Bundle&) {
                std::lock_guard<std::mutex> lock(mtx);
                ++bundles;
            });
            tc::UdpSocket raw;
            int token = 0;
            auto deliver = [&](const std::vector<uint8_t>& packet) {
                {
                    std::lock_guard<std::mutex> lock(mtx);
                    messages = errors = bundles = 0;
                }
                ++token;
                raw.sendTo("127.0.0.1", port, packet.data(), packet.size());
                tcx::osc::Message sync("/sync");
                sync.addInt(token);
                std::vector<uint8_t> syncBytes = sync.toBytes();
                for (int i = 0; i < 80; ++i) {
                    if (i % 10 == 0) raw.sendTo("127.0.0.1", port, syncBytes.data(), syncBytes.size());
                    sleepMs(25);
                    std::lock_guard<std::mutex> lock(mtx);
                    if (syncSeen == token) return true;
                }
                return false;
            };
            auto name = [&](const char* what) { return std::string("types: rx") + label + ": " + what; };

            bool got = deliver(everyTypeBytes());
            {
                std::lock_guard<std::mutex> lock(mtx);
                check(name("every tag delivered intact").c_str(),
                      got && messages == 1 && errors == 0 && everyTypeMatches(last));
            }
            got = deliver(unknownTag);
            {
                std::lock_guard<std::mutex> lock(mtx);
                check(name("unknown tag: one onError, nothing delivered").c_str(),
                      got && errors == 1 && messages == 0);
            }
            got = deliver(rawBundle({ good, unknownTag, good }));
            {
                std::lock_guard<std::mutex> lock(mtx);
                check(name("damaged message in bundle: one onError, nothing").c_str(),
                      got && errors == 1 && messages == 0 && bundles == 0);
            }
            check(name("no padding warning yet").c_str(), padLogCount() == logsBefore);
            got = deliver(noPad);
            {
                std::lock_guard<std::mutex> lock(mtx);
                check(name("missing padding: delivered").c_str(),
                      got && messages == 1 && errors == 0 && last.getArgAsString(0) == "abcde");
            }
            check(name("missing padding: warning logged").c_str(), padLogCount() == logsBefore + 1);
            got = deliver(rawBundle({ good, noPad }));
            {
                std::lock_guard<std::mutex> lock(mtx);
                check(name("missing padding in a bundle: delivered").c_str(),
                      got && messages == 2 && errors == 0 && bundles == 1);
            }
            check(name("missing padding again: no second warning").c_str(),
                  padLogCount() == logsBefore + 1);
        };

        tcx::osc::Receiver rx1;
        const int port1 = bindFirstFree(rx1, TYPE_PORTS);
        check("types: receiver bound", port1 != 0);
        if (port1 != 0) runReceiver(rx1, port1, 0, "1");
        rx1.close();

        // A second receiver warns once too (once per receiver)
        tcx::osc::Receiver rx2;
        const int port2 = bindFirstFree(rx2, TYPE_PORTS);
        check("types: second receiver bound", port2 != 0);
        if (port2 != 0) runReceiver(rx2, port2, 1, "2");
        rx2.close();
    }

    } // network-only scenarios

    // ----- 12. argument positions: getter table ------------------------------
    // Every getter at every index of a message with all tags, and of one that
    // mixes tags with and without data: built with addX(), decoded, copied,
    // moved, carried in a bundle and rebuilt after clear(). The mixed message
    // encodes to its wire bytes and round-trips byte for byte.
    {
        // One row per index, then the index past the last argument
        static const std::vector<std::string> EVERY_ROWS = {
            "i int=-2 float=-2 int64=-2 double=-2",
            "f int=1 float=1.5 int64=1 double=1.5",
            "s str='ab' sym='ab'",
            "b blob=[9,8,7]",
            "T bool=1",
            "F",
            "h int=-84281096 float=-7.26239e+16 int64=-72623859790382856 double=-7.26239e+16",
            "d int=-2 float=-2.5 int64=-2 double=-2.5",
            "t tt=72623859790382856",
            "S str='sym' sym='sym'",
            "c char=65",
            "r rgba=1,2,3,4",
            "m midi=0,144,60,100",
            "N",
            "I",
            "[",
            "]",
            "-",
        };
        static const std::vector<std::string> MIXED_ROWS = {
            "i int=5 float=5 int64=5 double=5",
            "T bool=1",
            "s str='hi' sym='hi'",
            "N",
            "f int=2 float=2.5 int64=2 double=2.5",
            "[",
            "i int=-3 float=-3 int64=-3 double=-3",
            "]",
            "b blob=[1,2]",
            "F",
            "h float=1.09951e+12 int64=1099511627776 double=1.09951e+12",
            "I",
            "-",
        };
        const std::string MIXED_TEXT = "/mix i:5 T s:\"hi\" N f:2.5 [ i:-3 ] b:[2 bytes] F h:1099511627776 I";
        bool ok = false;

        check("args: every tag, built: getter table", rowsMatch(makeEveryTypeMessage(), EVERY_ROWS));
        std::vector<uint8_t> bytes = everyTypeBytes();
        tcx::osc::Message parsed = tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("args: every tag, decoded: getter table", ok && rowsMatch(parsed, EVERY_ROWS));

        const tcx::osc::Message mixed = makeMixedMessage();
        const std::vector<uint8_t> mixBytes = mixedBytes();
        check("args: mixed tags, built: getter table", rowsMatch(mixed, MIXED_ROWS));
        check("args: mixed tags, built: tags and text",
              mixed.getTypeTags() == "iTsNf[i]bFhI" && mixed.toString() == MIXED_TEXT);
        check("args: mixed tags encode to their wire bytes", mixed.toBytes() == mixBytes);
        parsed = tcx::osc::Message::fromBytes(mixBytes.data(), mixBytes.size(), ok);
        check("args: mixed tags, decoded: getter table", ok && rowsMatch(parsed, MIXED_ROWS));
        check("args: mixed tags, decoded: tags and text",
              ok && parsed.getTypeTags() == "iTsNf[i]bFhI" && parsed.toString() == MIXED_TEXT);
        check("args: mixed tags round-trip byte for byte", ok && parsed.toBytes() == mixBytes);

        tcx::osc::Message copied(parsed);
        tcx::osc::Message assigned("/other");
        assigned.addInt(1).addBool(true);
        assigned = parsed;
        check("args: mixed tags, copied: getter table and bytes",
              rowsMatch(copied, MIXED_ROWS) && rowsMatch(assigned, MIXED_ROWS) &&
              copied.toBytes() == mixBytes && assigned.toBytes() == mixBytes);
        tcx::osc::Message moved(std::move(copied));
        check("args: mixed tags, moved: getter table and bytes",
              rowsMatch(moved, MIXED_ROWS) && moved.toBytes() == mixBytes);

        tcx::osc::Bundle bundle;
        bundle.addMessage(mixed).addMessage(makeEveryTypeMessage());
        const std::vector<uint8_t> bundleBytes = bundle.toBytes();
        tcx::osc::Bundle parsedBundle = tcx::osc::Bundle::fromBytes(bundleBytes.data(), bundleBytes.size(), ok);
        check("args: mixed and every tag in a bundle: getter tables",
              ok && parsedBundle.getElementCount() == 2 &&
              rowsMatch(parsedBundle.getMessageAt(0), MIXED_ROWS) &&
              rowsMatch(parsedBundle.getMessageAt(1), EVERY_ROWS) &&
              parsedBundle.toBytes() == bundleBytes);

        tcx::osc::Message reused = makeEveryTypeMessage();
        reused.clear();
        reused.setAddress("/mix");
        addMixedArgs(reused);
        check("args: rebuilt after clear(): getter table and bytes",
              rowsMatch(reused, MIXED_ROWS) && reused.toBytes() == mixBytes);

        // Only the tags with data store an argument object
        check("args: stored argument objects: every tag 11, mixed 6",
              OscMessageTestAccess::storedArgCount(makeEveryTypeMessage()) == 11 &&
              OscMessageTestAccess::storedArgCount(mixed) == 6 &&
              OscMessageTestAccess::storedArgCount(parsedBundle.getMessageAt(1)) == 11 &&
              OscMessageTestAccess::storedArgCount(parsedBundle.getMessageAt(0)) == 6 &&
              OscMessageTestAccess::storedArgCount(moved) == 6);
        tcx::osc::Message dataLess("/n");
        dataLess.addBool(true).addBool(false).addNil().addImpulse().addArrayBegin().addArrayEnd();
        bytes = rawMessage("/n", "TFNI[]", {});
        parsed = tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("args: data-less tags store no argument object",
              ok && dataLess.toBytes() == bytes && dataLess.getArgCount() == 6 &&
              OscMessageTestAccess::storedArgCount(dataLess) == 0 &&
              parsed.getArgCount() == 6 && OscMessageTestAccess::storedArgCount(parsed) == 0);

        // A message of only T tags, decoded and built
        const size_t count = 4096;
        bytes = rawMessage("/t", std::string(count, 'T'), {});
        parsed = tcx::osc::Message::fromBytes(bytes.data(), bytes.size(), ok);
        check("args: only T tags, decoded",
              ok && parsed.getArgCount() == count && parsed.getArgAsBool(0) &&
              parsed.getArgAsBool(count - 1) && !parsed.getArgAsBool(count) &&
              parsed.getArgType(count - 1) == 'T' && parsed.toBytes() == bytes);
        tcx::osc::Message built("/t");
        for (size_t i = 0; i < count; ++i) built.addBool(true);
        check("args: only T tags, built", built.getArgCount() == count && built.toBytes() == bytes);
        tcx::osc::Message outbound("/outbound");
        for (size_t i = 0; i < 50000; ++i) outbound.addBool(true);
        check("args: app-built outbound messages still grow", outbound.getArgCount() == 50000);
        check("args: only T tags store no argument object",
              OscMessageTestAccess::storedArgCount(parsed) == 0 &&
              OscMessageTestAccess::storedArgCount(built) == 0);
    }

    if (!headless) listenerTeardown();
    else std::puts("SKIP: OSC loopback, multicast and listener teardown require sockets");
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
