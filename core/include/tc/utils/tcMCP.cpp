// =============================================================================
// tcMCP.cpp - MCP state that is one per process
// =============================================================================
// The tool / resource registry, the registration owner (#227), the status /
// status-image / alert registries, the deferred-reply bookkeeping and the HTTP
// server. All of it is shared between the frame loop (which serves requests)
// and app code (which registers tools), so it must be ONE instance per process.
//
// Defined here, non-inline, rather than as function-local statics in tcMCP.h /
// tcStandardTools.h: a hot reload guest on Windows is a DLL that compiles its
// own copy of every header-inline function, statics included, so the guest's
// tools landed in a registry the host never served (#249). A non-inline
// function lives in TrussC.lib, the host exports it, and the guest imports it:
// one instance on Windows too, as on Linux and macOS.
// See docs/architecture/README.md, "One instance per process".
// =============================================================================

#include <TrussC.h>
#include "tc/utils/tcThreadName.h"
#include <deque>
#include <mutex>
#include <thread>
#include "tcMcpBuild.h"

#ifndef __EMSCRIPTEN__
#include "../../impl/httplib.h"
#ifndef _WIN32
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#endif
#endif

namespace trussc {
namespace mcp {

namespace {
struct AdmissionState {
    std::mutex mutex;
    AdmissionLimits limits;
    std::atomic<size_t> connections{0};
    size_t screenshots = 0;
    std::atomic<uint64_t> rejected[static_cast<size_t>(internal::AdmissionStore::Count)]{};
};
AdmissionState& admissionState() {
    static auto* state = new AdmissionState;
    return *state;
}
}

namespace {
constexpr size_t logRingCapacity = 2000;
// Bound (network output): each returned message or module is at most 4096 UTF-8 bytes.
constexpr size_t logReplyMessageBytes = 4096;
// Bound (network output): serialized log text, including JSON escaping, stays below 256 KiB.
constexpr size_t logReplyBytes = 256 * 1024;
struct CapturedLog {
    uint64_t seq;
    LogLevel level;
    std::string time, module, message;
};
struct LogRing {
    std::mutex mutex;
    std::deque<CapturedLog> entries;
    uint64_t lastSeq = 0;
};
std::shared_ptr<LogRing> logRing;
EventListener logListener;
std::string logSubstring(const std::string& text) {
    std::string result = text;
    for (char& c : result)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return result;
}
std::string logReplyString(const std::string& text) {
    // Cut at a source character boundary before replacing malformed bytes.
    size_t sourceEnd = std::min(text.size(), logReplyMessageBytes);
    if (sourceEnd < text.size())
        while (sourceEnd > 0 && (static_cast<unsigned char>(text[sourceEnd]) & 0xc0) == 0x80) --sourceEnd;
    const auto clean = json::parse(internal::dumpReply(json(text.substr(0, sourceEnd)))).get<std::string>();
    size_t end = std::min(clean.size(), logReplyMessageBytes);
    if (end < clean.size())
        while (end > 0 && (static_cast<unsigned char>(clean[end]) & 0xc0) == 0x80) --end;
    return clean.substr(0, end);
}
}

void internal::startLogCapture() {
    if (logRing) return;
    // Server capture must survive an App replacement or hot reload.
    ::trussc::internal::AppOwnerScope process({});
    logRing = std::make_shared<LogRing>();
    logListener = getLogger().onLog.listen([ring = logRing](LogEventArgs& event) {
        CapturedLog entry{0, event.level, event.timestamp, {}, event.message};
        if (entry.message.starts_with("[")) {
            const auto end = entry.message.find("] ");
            if (end != std::string::npos) {
                entry.module = entry.message.substr(1, end - 1);
                entry.message.erase(0, end + 2);
            }
        }
        std::lock_guard<std::mutex> lock(ring->mutex);
        entry.seq = ++ring->lastSeq;
        if (ring->entries.size() == logRingCapacity) ring->entries.pop_front();
        ring->entries.push_back(std::move(entry));
    });
}

void internal::stopLogCapture() {
    logListener.disconnect();
    logRing.reset();
}

json internal::recentLogs(const json& args) {
    const auto levelName = args.value("level", std::string("notice"));
    LogLevel level;
    if (levelName == "error") level = LogLevel::Error;
    else if (levelName == "warning") level = LogLevel::Warning;
    else if (levelName == "notice") level = LogLevel::Notice;
    else if (levelName == "verbose") level = LogLevel::Verbose;
    else return json{{"status", "error"}, {"message", "level must be error, warning, notice, or verbose"}};
    const auto contextArg = args.value("context", json(0));
    const auto lastArg = args.value("last", json(50));
    if (!contextArg.is_number_integer() || contextArg < 0 || contextArg > 20 ||
        !lastArg.is_number_integer() || lastArg < 1 || lastArg > 500)
        return json{{"status", "error"}, {"message", "context must be 0-20 and last must be 1-500"}};
    const int context = contextArg.get<int>();
    const int last = lastArg.get<int>();
    if (args.contains("since") && (!args["since"].is_number_integer() ||
        (!args["since"].is_number_unsigned() && args["since"].get<int64_t>() < 0)))
        return json{{"status", "error"}, {"message", "since must be a nonnegative integer"}};
    const auto since = args.value("since", uint64_t(0));
    const auto contains = logSubstring(args.value("contains", std::string()));
    const auto module = args.value("module", std::string());
    std::deque<CapturedLog> entries;
    uint64_t lastSeq = 0;
    if (logRing) {
        std::lock_guard<std::mutex> lock(logRing->mutex);
        entries = logRing->entries;
        lastSeq = logRing->lastSeq;
    }
    std::vector<bool> matches(entries.size(), false), selected(entries.size(), false);
    int count = 0;
    for (size_t i = entries.size(); i-- > 0;) {
        const auto& e = entries[i];
        if (e.seq <= since || e.level < level ||
            (args.contains("module") && e.module != module) ||
            logSubstring(e.module + " " + e.message).find(contains) == std::string::npos) continue;
        matches[i] = true;
        const size_t begin = i > size_t(context) ? i - context : 0;
        const size_t end = std::min(entries.size(), i + context + 1);
        for (size_t j = begin; j < end; ++j)
            if (entries[j].seq > since) selected[j] = true;
        if (++count == last) break;
    }
    json result{{"entries", json::array()}, {"lastSeq", lastSeq},
                {"dropped", lastSeq > logRingCapacity ? lastSeq - logRingCapacity : 0}};
    // Reserve the budget for newest matches before adding newest context.
    size_t bytes = json(internal::dumpReply(result)).dump().size();
    for (bool matching : {true, false}) {
        for (size_t i = entries.size(); i-- > 0;) {
            if (!selected[i] || matches[i] != matching) continue;
            const auto& e = entries[i];
            json entry{{"seq", e.seq}, {"time", e.time},
                       {"level", logSubstring(logLevelToString(e.level))},
                       {"module", logReplyString(e.module)}, {"message", logReplyString(e.message)},
                       {"context", !matches[i]}};
            const size_t entryBytes = json(internal::dumpReply(entry)).dump().size() + 2;
            if (bytes + entryBytes > logReplyBytes) {
                // A clipped match must remain reachable with the returned cursor.
                if (matching) lastSeq = std::min(lastSeq, e.seq - 1);
                continue;
            }
            bytes += entryBytes;
            result["entries"].push_back(std::move(entry));
        }
    }
    result["lastSeq"] = lastSeq;
    std::sort(result["entries"].begin(), result["entries"].end(),
              [](const json& a, const json& b) { return a["seq"].get<uint64_t>() < b["seq"].get<uint64_t>(); });
    return result;
}

std::vector<internal::InstructionSection>& internal::instructionSections() {
    static std::vector<InstructionSection> sections;
    return sections;
}

void addInstructions(const std::string& text) {
    if (text.empty() || internal::refuseRetiringRegistration("instructions", text)) return;
    internal::instructionSections().push_back({text, internal::registrationOwner()});
}

AdmissionLimits getAdmissionLimits() {
    auto& state = admissionState();
    std::lock_guard<std::mutex> lock(state.mutex);
    return state.limits;
}

bool setAdmissionLimits(const AdmissionLimits& limits) {
    auto& state = admissionState();
    const char* reason = nullptr;
    const size_t values[] = {limits.bodyBytes, limits.jsonDepth, limits.outstanding, limits.workers,
        limits.histogramBins,
        limits.gridCells, limits.operations};
    for (auto value : values) if (!value) { reason = "limits must be positive"; break; }
    {
        std::lock_guard<std::mutex> lock(state.mutex);
#ifndef __EMSCRIPTEN__
        if (!reason && internal::getHttpServer()) reason = "HTTP is running";
#endif
        if (!reason && (state.connections.load() || state.screenshots)) reason = "work is still outstanding";
        if (!reason) {
            state.limits = limits;
            return true;
        }
    }
    ++state.rejected[static_cast<size_t>(internal::AdmissionStore::Configuration)];
    // Log outside the mutex: listeners may query the retained limits.
    logWarning("MCP") << "Admission limits rejected: " << reason << "; configuration unchanged";
    return false;
}

namespace internal {
void admissionRejected(AdmissionStore store, size_t capacity, size_t needed, const char* units) {
    static constexpr const char* names[] = {"body", "connections", "histogram", "grid", "operations", "working memory", "headers", "request line", "configuration"};
    auto& count = admissionState().rejected[static_cast<size_t>(store)];
    if (count.fetch_add(1) == 0)
        logWarning("MCP") << names[static_cast<size_t>(store)] << " capacity " << capacity
                          << ", needed " << needed << " " << (units ? units :
                              (store == AdmissionStore::Body ||
                               store == AdmissionStore::Working || store == AdmissionStore::Headers ||
                               store == AdmissionStore::RequestLine ? "bytes" : "items"))
                          << "; request rejected";
}
uint64_t admissionRejections(AdmissionStore store) {
    return admissionState().rejected[static_cast<size_t>(store)].load();
}
size_t admittedConnections() { return admissionState().connections.load(); }
void checkAdmission(size_t needed, size_t capacity, AdmissionStore store) {
    // Bound (security): external parameters must fit their owning store before allocation. Overflow rejects the unit and is counted.
    if (needed > capacity) { admissionRejected(store, capacity, needed); throw AdmissionError(); }
}
WindowCaptureAdmission*& WindowCaptureAdmission::current() {
    static thread_local WindowCaptureAdmission* value = nullptr;
    return value;
}
std::shared_ptr<void> acquireScreenshotCredit() {
    struct Credit {
        bool owned = false;
        ~Credit() {
            if (!owned) return;
            auto& state = admissionState();
            std::lock_guard<std::mutex> lock(state.mutex);
            --state.screenshots;
        }
    };
    auto credit = std::make_shared<Credit>();
    auto& state = admissionState();
    size_t limit, needed;
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        // Bound (security): deferred external captures share at most min(outstanding, 8) slots across windows. Overflow rejects the tool and counts a connections rejection.
        limit = std::min<size_t>(state.limits.outstanding, 8);
        needed = state.screenshots + 1;
        if (needed <= limit) {
            ++state.screenshots;
            credit->owned = true;
            return credit;
        }
    }
    admissionRejected(AdmissionStore::Connections, limit, needed);
    throw AdmissionError();
}


bool isDevBuild() {
#if TRUSSC_MCP_DEV && !defined(__EMSCRIPTEN__)
    return true;
#else
    return false;
#endif
}

bool& healthOnlyEndpoint() {
    static bool enabled = false;
    return enabled;
}

bool& explicitlyOpened() {
    static bool opened = false;
    return opened;
}

#ifndef __EMSCRIPTEN__
static bool mcpInitialized = false;
#endif

bool healthOnly() {
    return healthOnlyEndpoint() && getToolLevel() == ToolLevel::Public;
}

bool environmentClosesMcp() {
    const char* value = std::getenv("TRUSSC_MCP");
    return value && std::string_view(value) == "0";
}

bool environmentRequestsMcp() {
    const char* value = std::getenv("TRUSSC_MCP");
    return !environmentClosesMcp() &&
        ((value && std::string_view(value) == "1") || std::getenv("TRUSSC_MCP_PORT"));
}

void logExposure() {
#ifndef __EMSCRIPTEN__
    // setup() may register app/addon tools after granting access or binding.
    if (!mcpInitialized || !getHttpServer() || healthOnly()) return;
    const auto reply = json::parse(Server::instance().processMessage(
        R"({"jsonrpc":"2.0","id":1,"method":"tools/list"})"));
    if (!reply.is_object() || !reply.contains("result") ||
        !reply["result"].is_object() || !reply["result"].contains("tools")) return;
    std::string names;
    for (const auto& tool : reply["result"]["tools"]) {
        if (!names.empty()) names += ", ";
        names += tool["name"].get<std::string>();
    }
    logNotice("MCP") << "ToolLevel " << toolLevelName(getToolLevel()) << ": "
                     << reply["result"]["tools"].size() << " tools";
    logVerbose("MCP") << "ToolLevel " << toolLevelName(getToolLevel()) << ": " << names;
#endif
}

std::string markedWindowTitle(const std::string& title) {
    return isDevBuild() && title.find("[MCP]") == std::string::npos ? title + " [MCP]" : title;
}


void startConfiguredServer(const char* opener) {
#ifndef __EMSCRIPTEN__
    if (environmentClosesMcp()) {
        if (getHttpServer()) stopHttpServer();
        return;
    }
    const char* envPort = std::getenv("TRUSSC_MCP_PORT");
    const bool healthEndpoint = getToolLevel() == ToolLevel::Public;
    if (!isDevBuild() && healthEndpoint && !environmentRequestsMcp()) return;
    if (getHttpServer()) return;
    const char* host = isDevBuild() ? std::getenv("TRUSSC_MCP_HOST") : nullptr;
    startHttpServerImpl(envPort ? std::atoi(envPort) : 0,
                        host ? host : "127.0.0.1", "", healthEndpoint, opener);
    if (!getHttpServer()) return;
    if (healthEndpoint) {
        logNotice("MCP") << "MCP: health only (ToolLevel Public). The supervisor gets logs, restart and hang detection; for screenshots and status add mcp::setToolLevel(mcp::ToolLevel::ReadOnly) in setup().";
    }
#endif
}

void initializeMcp() {
#ifndef __EMSCRIPTEN__
    // App::onSetupDone also runs for replacement guests; startup is host state.
    if (mcpInitialized) return;
    mcpInitialized = true;
    if (isDevBuild())
        logWarning("MCP") << "MCP development build: Control tools are enabled. Do not distribute this build.";
    // Startup opens only for the environment or a dev build. setToolLevel()
    // already opened its own server; the deprecated register*Tools() aliases
    // keep the v0.7 rule (no open) until they are removed in v1.0.0.
    if (environmentRequestsMcp() || isDevBuild())
        startConfiguredServer(environmentRequestsMcp() ? "the environment" : "the dev build");
    logExposure();
#endif
}

DeferralState& deferralState() {
    static DeferralState s;
    return s;
}

void resetDeferralState() noexcept {
    auto& state = deferralState();
    state.produce = {}; state.produceTwoStage = {}; state.envelope = {}; state.ready = {};
    state.requested = state.twoStageRequested = state.hasEnvelope = state.observeWindow = false;
    state.owner = state.target = nullptr;
    state.appOwner.reset();
}
std::function<ReplyThunk()> retainDeferredCode(std::function<ReplyThunk()> callback,
                                             std::shared_ptr<::trussc::internal::AppOwner> owner, json id) {
    // Owner lifetime is checked at both stages; modules remain mapped.
    return [owner = std::move(owner), id = std::move(id), callback = std::move(callback)]() mutable -> ReplyThunk {
        if (owner && (owner->retiring || owner->ended || !owner->token->load()))
            throw std::runtime_error("the App behind this deferred reply retired");
        ::trussc::internal::AppCallbackScope scope(owner);
        auto reply = callback();
        return [owner, id, reply = std::move(reply)]() mutable {
            // MCP deferred worker uses the common worker admission.
            ::trussc::internal::WorkerAppAdmission admission(owner);
            if (!admission || (owner && (owner->retiring || owner->ended || !owner->token->load() || owner->callbacksClosing)))
                return toolError(id, "the App behind this deferred reply retired");
            // The worker restores attribution only; it never selects GPU state.
            ::trussc::internal::AppOwnerScope scope(owner);
            return reply();
        };
    };
}
const void* resolveDeferredTarget(const void* targetWindow) {
    if (targetWindow) return targetWindow;
    if (auto owner = ::trussc::internal::currentAppOwner()) {
        if (!owner->retiring && !owner->ended && owner->context &&
            owner->context->hostWindow && owner->context->hostWindow->isOpen()) return owner->context;
        throw std::runtime_error("the App has no live Window for a deferred reply");
    }
    auto windows = ::trussc::internal::openWindows();
    if (windows.size() == 1) return &trussc::internal::WindowRequestAccess::context(*windows.front());
    std::string ids = "[";
    for (auto* window : windows) {
        if (ids.size() > 1) ids += ", ";
        auto id = std::to_string(::trussc::internal::WindowRequestAccess::creationId(*window));
        ids += id;
    }
    ids += "]";
    throw std::runtime_error("Specify a Window for a deferred reply; available positive IDs: " + ids);
}

void retireDeferredTarget(const void* targetWindow) noexcept {
    // Extract one entry at a time. Destruction and completion can reenter MCP,
    // and retirement must also succeed when no snapshot allocation is possible.
    for (;;) {
        DeferredResponse entry;
        {
            std::lock_guard<std::mutex> lock(deferredResponsesMutex());
            auto& pending = deferredResponses();
            auto it = std::find_if(pending.begin(), pending.end(), [=](const auto& response) {
                return response.target == targetWindow;
            });
            if (it == pending.end()) return;
            entry = std::move(*it);
            pending.erase(it);
        }
        try {
            completeTerminalResponse(entry.response, [&] {
                return toolError(entry.id, "the target window was closed before the reply was produced");
            }, entry.id);
        } catch (...) {
            try { completeResponse(entry.response, +[]() -> std::string { throw AdmissionError(); }); }
            catch (...) {}
        }
    }
}

std::vector<DeferredResponse>& deferredResponses() {
    static auto* v = new std::vector<DeferredResponse>;
    return *v;
}

std::mutex& deferredResponsesMutex() {
    static auto* mutex = new std::mutex;
    return *mutex;
}

// Host storage: never reset by guest registration cleanup or a reload.
std::atomic<ToolLevel>& grantedToolLevel() {
    static std::atomic<ToolLevel> level{isDevBuild() ? ToolLevel::Control : ToolLevel::Public};
    return level;
}

const void*& registrationOwner() {
    static thread_local const void* owner = nullptr;
    return owner;
}

RefusalReport& refusalReport() {
    static RefusalReport report;
    return report;
}

RetiringOwner*& retiringOwners() {
    static RetiringOwner* head = nullptr;
    return head;
}

std::vector<std::function<void(const void*)>>& ownerCleanupHooks() {
    static std::vector<std::function<void(const void*)>> hooks;
    return hooks;
}

std::vector<StatusEntry>& statusRegistry() {
    static std::vector<StatusEntry> reg;
    static bool hooked = (hookOwnerCleanup(reg), true);
    (void)hooked;
    return reg;
}

std::vector<StatusImageEntry>& statusImageRegistry() {
    static std::vector<StatusImageEntry> reg;
    static bool hooked = (hookOwnerCleanup(reg), true);
    (void)hooked;
    return reg;
}

std::mutex& alertMutex() {
    static std::mutex m;
    return m;
}

std::deque<json>& alertQueue() {
    static std::deque<json> q;
    return q;
}

#ifndef __EMSCRIPTEN__

// Bounds header-section and chunk metadata lines; upstream parses, stores and routes requests.
class McpIngressStream final : public httplib::Stream {
public:
    explicit McpIngressStream(httplib::Stream& stream) : stream_(stream) {}
    bool is_readable() const override { return !overflow_ && stream_.is_readable(); }
    bool wait_readable() const override { return !overflow_ && stream_.wait_readable(); }
    bool wait_writable() const override { return stream_.wait_writable(); }
    bool is_peer_alive() const override { return stream_.is_peer_alive(); }
    time_t duration() const override { return stream_.duration(); }
    void set_max_timeout(time_t msec) override { stream_.set_max_timeout(msec); }
    void set_read_timeout(time_t sec, time_t usec = 0) override { stream_.set_read_timeout(sec, usec); }
    void set_read_interrupt(std::function<bool()> interrupted) override { stream_.set_read_interrupt(std::move(interrupted)); }
    void get_remote_ip_and_port(std::string& ip, int& port) const override { stream_.get_remote_ip_and_port(ip, port); }
    void get_local_ip_and_port(std::string& ip, int& port) const override { stream_.get_local_ip_and_port(ip, port); }
    socket_t socket() const override { return stream_.socket(); }
    void body(const httplib::Request& req) {
        bodyConfigured_ = true;
        phase_ = httplib::detail::is_chunked_transfer_encoding(req.headers) ? Phase::ChunkSize : Phase::Body;
        bool invalidLength = false;
        bodyRemaining_ = httplib::detail::get_header_value_u64(req.headers, "Content-Length", 0, 0, invalidLength);
        bodyLengthKnown_ = !req.has_header("Transfer-Encoding") && !invalidLength &&
            !httplib::detail::has_conflicting_content_length(req.headers);
    }
    bool headersComplete() const { return bodyConfigured_; }
    bool refused() const { return refused_ || overflow_; }
    bool overflowed() const { return overflow_; }
    void response(const httplib::Request& req) {
        // Upstream can reject framing, Host or Range before setup_request.
        // Only complete raw headers allow bounded body teardown; invalid framing stays unknown-length.
        if (!bodyConfigured_ && phase_ == Phase::Body && !req.method.empty()) body(req);
    }
    uint64_t refusalRemainder() const {
        if (!bodyLengthKnown_) return (std::numeric_limits<uint64_t>::max)();
        // The connection's SocketStream owns read-ahead across requests. Those bytes have left the socket.
        size_t buffered = 0;
        stream_.buffered_data(buffered);
        return bodyRemaining_ - (std::min)(bodyRemaining_, static_cast<uint64_t>(buffered));
    }
    ssize_t read(char* data, size_t size) override {
        if (overflow_) return -1;
        if (!size) return 0;
        const auto n = stream_.read(data, size);
        if (n > 0 && bodyLengthKnown_)
            bodyRemaining_ -= (std::min)(bodyRemaining_, static_cast<uint64_t>(n));
        if (n <= 0 || phase_ == Phase::Body) return n;
        if (phase_ == Phase::ChunkData && static_cast<size_t>(n) <= remaining_) {
            remaining_ -= static_cast<size_t>(n);
            if (!remaining_) phase_ = Phase::ChunkEnd;
            return n;
        }
        for (ssize_t i = 0; i < n; ++i) {
            const unsigned char c = static_cast<unsigned char>(data[i]);
            if (phase_ == Phase::Body) continue;
            if (phase_ == Phase::ChunkData) {
                if (--remaining_ == 0) phase_ = Phase::ChunkEnd;
                continue;
            }
            // Bound (network input): request lines stop at 8192 bytes before upstream line storage grows.
            if (phase_ == Phase::RequestLine && lineBytes_ == 8192) { overflow_ = requestLineOverflow_ = true; return -1; }
            // Bound (network input): chunk-size/extension lines stop at 1 KiB before upstream line storage grows.
            if (phase_ == Phase::ChunkSize && lineBytes_ == 1024) { overflow_ = true; return -1; }
            if (phase_ == Phase::Headers || phase_ == Phase::Trailers) {
                // Bound (security): initial headers and trailers each get 64 KiB / 100 fields, including whitespace and CRLF.
                // 100 fields and exactly 64 KiB pass; field 101 or byte 65537 yields 431 before upstream stores the line.
                // Upstream rejects malformed fields / lines over 8192 bytes with 400; its line reader stops at 32768.
                const bool startsField = (lineBytes_ == 0 && c != '\r') ||
                    (lineBytes_ == 1 && previous_ == '\r' && c != '\n');
                if (++bytes_ > 64 * 1024 || (startsField && ++fields_ > 100)) {
                    overflow_ = true;
                    admissionRejected(AdmissionStore::Headers, bytes_ > 64 * 1024 ? 64 * 1024 : 100,
                        bytes_ > 64 * 1024 ? bytes_ : fields_, bytes_ > 64 * 1024 ? "bytes" : "headers");
                    return -1;
                }
            }
            if (phase_ == Phase::ChunkSize) observeChunkSize(c);
            ++lineBytes_;
            if (previous_ == '\r' && c == '\n') {
                if (phase_ == Phase::RequestLine) {
                    // Upstream skips a leading CRLF; keep the actual request line under its 8192-byte bound.
                    if (lineBytes_ != 2) phase_ = Phase::Headers;
                }
                else if ((phase_ == Phase::Headers || phase_ == Phase::Trailers) && lineBytes_ == 2) phase_ = Phase::Body;
                else if (phase_ == Phase::ChunkEnd) { phase_ = Phase::ChunkSize; resetChunkSize(); }
                else if (phase_ == Phase::ChunkSize) {
                    remaining_ = chunkSize_;
                    phase_ = remaining_ ? Phase::ChunkData : Phase::Trailers;
                    bytes_ = fields_ = 0;
                }
                lineBytes_ = 0;
            }
            previous_ = c;
        }
        return n;
    }
    ssize_t write(const char* data, size_t size) override {
        if (overflow_) {
            if (!overflowWritten_) {
                overflowWritten_ = true;
                const char* reply = requestLineOverflow_
                    ? "HTTP/1.1 414 URI Too Long\r\nConnection: close\r\nContent-Length: 0\r\n\r\n"
                    : "HTTP/1.1 431 Request Header Fields Too Large\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
                if (!httplib::detail::write_data(stream_, reply, std::strlen(reply))) return -1;
            }
            return static_cast<ssize_t>(size);
        }
        // Track refusals for our bounded teardown as well as upstream's Connection: close handling.
        if (size >= 12 && std::memcmp(data, "HTTP/1.", 7) == 0 && data[9] >= '4' && data[9] <= '5') refused_ = true;
        return stream_.write(data, size);
    }
private:
    // Observe the hexadecimal chunk length so body bytes never count as trailer fields.
    // Upstream remains responsible for rejecting malformed/overflowing chunk-size lines.
    void observeChunkSize(unsigned char c) {
        if (numberDone_) return;
        const int digit = c >= '0' && c <= '9' ? c - '0' :
            c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (digit < 0) { numberDone_ = true; return; }
        // Bound (chunk accounting): saturate at upstream's size_t maximum, including 64-bit Windows; upstream rejects overflow.
        constexpr auto maximum = (std::numeric_limits<size_t>::max)();
        if (chunkSize_ > (maximum - static_cast<size_t>(digit)) / 16) chunkSize_ = maximum;
        else chunkSize_ = chunkSize_ * 16 + static_cast<size_t>(digit);
    }
    void resetChunkSize() {
        chunkSize_ = 0;
        numberDone_ = false;
    }
    enum class Phase { RequestLine, Headers, Body, ChunkSize, ChunkData, ChunkEnd, Trailers };
    httplib::Stream& stream_;
    // Keep buffered_data/consume_buffered at their empty defaults: upstream's line reader must use guarded read().
    // Read-ahead remains in the connection's 4096-byte SocketStream buffer, visible to its keep-alive readiness check.
    uint64_t bodyRemaining_ = 0;
    bool bodyConfigured_ = false, bodyLengthKnown_ = false;
    Phase phase_ = Phase::RequestLine;
    size_t bytes_ = 0, fields_ = 0, lineBytes_ = 0;
    size_t remaining_ = 0, chunkSize_ = 0;
    unsigned char previous_ = 0;
    bool numberDone_ = false;
    bool overflow_ = false, overflowWritten_ = false, refused_ = false, requestLineOverflow_ = false;
};

static thread_local McpIngressStream* activeIngressStream = nullptr;
// Socket exception boundary with observation of header-section and chunk metadata lines.
class McpSocketServer final : public httplib::Server {
    static void drainRefusedSocket(socket_t sock, uint64_t owedBytes) {
        // Send the complete refusal before discarding unread input; closing with unread data can reset TCP on Windows.
#ifdef _WIN32
        if (shutdown(sock, SD_SEND) != 0) return;
        if (!owedBytes) return;
        u_long nonblocking = 1;
        if (ioctlsocket(sock, FIONBIO, &nonblocking) != 0) return;
#else
        if (shutdown(sock, SHUT_WR) != 0) return;
        if (!owedBytes) return;
        const int flags = fcntl(sock, F_GETFL, 0);
        if (flags < 0 || fcntl(sock, F_SETFL, flags | O_NONBLOCK) != 0) return;
#endif
        // Bound (connection teardown): discard at most 1 MiB for 250 ms so a refused client cannot retain a worker indefinitely.
        constexpr size_t drainByteLimit = 1024 * 1024;
        size_t remainingBytes = static_cast<size_t>((std::min)(owedBytes, static_cast<uint64_t>(drainByteLimit)));
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
        char buffer[4096];
        while (remainingBytes) {
            const auto remainingTime = std::chrono::duration_cast<std::chrono::microseconds>(
                deadline - std::chrono::steady_clock::now()).count();
            if (remainingTime <= 0) break;
#ifdef _WIN32
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(sock, &readable);
            timeval timeout{};
            timeout.tv_usec = static_cast<decltype(timeout.tv_usec)>(remainingTime);
            const int ready = select(0, &readable, nullptr, nullptr, &timeout);
#else
            pollfd readable{sock, POLLIN, 0};
            const int ready = poll(&readable, 1, static_cast<int>(remainingTime / 1000));
#endif
#ifndef _WIN32
            if (ready < 0 && errno == EINTR) continue; // Recompute remaining deadline.
#endif
            if (ready <= 0) break;
            const int count = static_cast<int>((std::min)(sizeof(buffer), remainingBytes));
            const auto received = recv(sock, buffer, count, 0);
#ifndef _WIN32
            if (received < 0 && errno == EINTR) continue;
#endif
            if (received <= 0) break;
            remainingBytes -= static_cast<size_t>(received);
        }
    }
    static bool isLoopbackAddress(const std::string& address) {
        in_addr ipv4{};
        if (inet_pton(AF_INET, address.c_str(), &ipv4) == 1)
            return (ntohl(ipv4.s_addr) >> 24) == 127;
        in6_addr ipv6{};
        if (inet_pton(AF_INET6, address.c_str(), &ipv6) != 1) return false;
        const auto* bytes = reinterpret_cast<const unsigned char*>(&ipv6);
        for (int i = 0; i < 10; ++i)
            if (bytes[i] != 0) return false;
        if (bytes[10] == 0xff && bytes[11] == 0xff) return bytes[12] == 127;
        return bytes[10] == 0 && bytes[11] == 0 && bytes[12] == 0 &&
            bytes[13] == 0 && bytes[14] == 0 && bytes[15] == 1;
    }
    bool process_and_close_socket(socket_t sock) override {
        bool result = false;
        bool refusalClose = false;
        uint64_t refusalRemainder = 0;
        // Retain our connection exception boundary: this override bypasses upstream's serve_guarded boundary.
        try {
            std::string remote, local;
            int remotePort = 0, localPort = 0;
            httplib::detail::get_remote_ip_and_port(sock, remote, remotePort);
            httplib::detail::get_local_ip_and_port(sock, local, localPort);
            // Idle loopback clients release their worker sooner; active polling keeps the connection.
            const auto keepAliveTimeout = isLoopbackAddress(remote) ? 1 : keep_alive_timeout_sec_;
            result = httplib::detail::process_server_socket(
                svr_sock_, sock, keep_alive_max_count_, keepAliveTimeout,
                read_timeout_sec_, read_timeout_usec_, write_timeout_sec_, write_timeout_usec_,
                [&](httplib::Stream& stream, bool close, bool& closed) {
                    McpIngressStream ingress(stream);
                    struct IngressScope {
                        McpIngressStream* previous = activeIngressStream;
                        ~IngressScope() { activeIngressStream = previous; }
                    } ingressScope;
                    activeIngressStream = &ingress;
                    const bool ok = process_request(ingress, remote, remotePort, local, localPort,
                        close, closed, [&](httplib::Request& req) { ingress.body(req); });
                    // Bound (network input): refusals before header completion close without draining past the framing limits.
                    refusalClose = ingress.refused() && ingress.headersComplete();
                    refusalRemainder = ingress.refusalRemainder();
                    if (ingress.overflowed()) ingress.write("", 0);
                    closed = closed || ingress.refused();
                    return ok;
                });
        } catch (...) {
            // No allocation/logging here: even a failed error response must retire the socket safely.
        }
        if (refusalClose) drainRefusedSocket(sock, refusalRemainder);
        else httplib::detail::shutdown_socket(sock);
        httplib::detail::close_socket(sock);
        return result;
    }
};

// The queue hook runs on the accept thread, before httplib reads any bytes.
class AdmittedQueue final : public httplib::TaskQueue {
public:
    explicit AdmittedQueue(const AdmissionLimits& limits) : limits_(limits), pool_(limits.workers) {}
    bool enqueue(std::function<void()> fn) override {
        auto& count = admissionState().connections;
        auto active = count.load();
        do {
            // Bound (security): queued, reading and deferred connections share admission. Overflow closes the new socket and is counted.
            if (active >= limits_.outstanding) {
                admissionRejected(AdmissionStore::Connections, limits_.outstanding, active + 1);
                return false;
            }
        } while (!count.compare_exchange_weak(active, active + 1));
        struct Credit {
            ~Credit() { --admissionState().connections; }
        };
        std::shared_ptr<Credit> credit;
        try {
            credit = std::make_shared<Credit>();
            return pool_.enqueue([fn = std::move(fn), credit] {
                thread_local const bool named = [] { trussc::setCurrentThreadName("mcp-worker"); return true; }();
                (void)named;
                fn();
            });
        } catch (...) {
            if (!credit) --count;
            return false;
        }
    }
    void shutdown() override { pool_.shutdown(); }
private:
    AdmissionLimits limits_;
    httplib::ThreadPool pool_;
};

struct ActiveHttpPromise {
    std::weak_ptr<std::promise<ReplyThunk>> promise;
    std::string body;
    std::shared_future<ReplyThunk> future;
};
std::vector<ActiveHttpPromise>& activeHttpPromises() {
    static auto* promises = new std::vector<ActiveHttpPromise>;
    return *promises;
}
void trackHttpPromise(const std::shared_ptr<std::promise<ReplyThunk>>& promise, const std::string& body,
                      std::shared_future<ReplyThunk> future) {
    activeHttpPromises().push_back({promise, body, std::move(future)});
}
void untrackHttpPromise(const std::shared_ptr<std::promise<ReplyThunk>>& promise) {
    std::lock_guard<std::mutex> lock(httpQueueMutex());
    auto& promises = activeHttpPromises();
    promises.erase(std::remove_if(promises.begin(), promises.end(),
        [&](const auto& entry) { return entry.promise.lock() == promise; }), promises.end());
}


std::mutex& httpQueueMutex() {
    static auto* mutex = new std::mutex;
    return *mutex;
}

static std::unique_ptr<ThreadChannel<McpRequest>>& httpChannelStorage() {
    static auto* channel = new std::unique_ptr<ThreadChannel<McpRequest>>(
        std::make_unique<ThreadChannel<McpRequest>>());
    return *channel;
}

ThreadChannel<McpRequest>& getHttpChannel() {
    return *httpChannelStorage();
}

void resetHttpChannel() {
    // A Public downgrade can stop the listener; a later grant starts it again.
    // Called before starting workers, after any previous workers were joined.
    std::lock_guard<std::mutex> lock(httpQueueMutex());
    httpChannelStorage() = std::make_unique<ThreadChannel<McpRequest>>();
}

std::unique_ptr<httplib::Server>& getHttpServer() {
    static auto* svr = new std::unique_ptr<httplib::Server>;
    return *svr;
}

std::unique_ptr<std::thread>& getHttpThread() {
    static auto* t = new std::unique_ptr<std::thread>;
    // Code grants also work in console apps without runApp's cleanup callback.
    // Register after all shutdown state, so it remains alive for this hook.
    static const bool cleanup = [] {
        (void)getHttpServer();
        (void)getHttpPort();
        (void)httpQueueMutex();
        (void)getHttpChannel();
        (void)deferredResponses();
        (void)deferredResponsesMutex();
        // An exception leaving an atexit handler terminates the process
        // (Windows) or unwinds into the code that called std::exit (glibc).
        std::atexit([] {
            try {
                if (getHttpServer()) stopHttpServer();
            } catch (...) {
            }
        });
        return true;
    }();
    (void)cleanup;
    return *t;
}

std::atomic<int>& getHttpPort() {
    static std::atomic<int> port{0};
    return port;
}

HttpListenerConfig& httpListenerConfig() {
    static HttpListenerConfig config;
    return config;
}

std::string& mcpAuthToken() {
    static std::string token;
    return token;
}

std::atomic<bool>& mcpLoopbackOnly() {
    static std::atomic<bool> loopback{true};
    return loopback;
}

void rejectRequest(httplib::Response& res, int status, const std::string& why) {
    res.status = status;
    res.set_content(dumpReply(json{{"error", why}}), "application/json");
}

// Browser-facing checks every request passes before anything else runs (#238,
// MCP Streamable HTTP transport: servers must validate Origin). A web page
// open in the user's browser can SEND requests to a loopback server even
// without CORS; these keep it out:
// - Host: when bound to loopback, it must name a loopback host. A DNS
//   rebinding page reaches 127.0.0.1 under its own domain name.
// - Origin: native MCP clients send none. When present, it must be the
//   server's own origin (http://localhost:PORT and the like).
// - Content-Type (POST): application/json only. Anything else is a request a
//   browser could send without a CORS preflight.
// Returns false (response filled: 403 / 415) when the request is refused.
bool checkRequest(const httplib::Request& req, httplib::Response& res, bool requireJson) {
    if (mcpLoopbackOnly().load() && req.has_header("Host") &&
        !isLoopbackHostHeader(req.get_header_value("Host"))) {
        rejectRequest(res, 403, "forbidden host '" + req.get_header_value("Host") +
                                "': the MCP server only answers to localhost, 127.0.0.1 or [::1]");
        return false;
    }
    if (req.has_header("Origin") &&
        !isAllowedOrigin(req.get_header_value("Origin"), getHttpPort().load())) {
        rejectRequest(res, 403, "forbidden origin '" + req.get_header_value("Origin") +
                                "': the MCP server is for native MCP clients, not web pages");
        return false;
    }
    if (requireJson && !isJsonContentType(req.get_header_value("Content-Type"))) {
        rejectRequest(res, 415, "unsupported Content-Type '" + req.get_header_value("Content-Type") +
                                "': send application/json");
        return false;
    }
    return true;
}


// Code chooses a token explicitly; otherwise every native build uses the environment.
static std::string effectiveAuthToken(const std::string& token) {
    if (!token.empty()) return token;
    const char* environmentToken = std::getenv("TRUSSC_MCP_TOKEN");
    return environmentToken ? environmentToken : "";
}

void startHttpServerImpl(int port, const std::string& host,
                         const std::string& token, bool healthEndpoint,
                         const char* opener) {
    if (environmentClosesMcp()) {
        if (getHttpServer()) stopHttpServer();
        return;
    }
    // An explicit start opens Public app tools even on an existing health listener.
    if (!healthEndpoint) healthOnlyEndpoint() = false;
    auto& svr = internal::getHttpServer();
    if (svr) return; // Already running

    const std::string effectiveToken = effectiveAuthToken(token);
    const bool isLoopback = (host == "localhost" || host == "127.0.0.1" || host == "::1");
    if (!isLoopback && effectiveToken.empty()) {
        trussc::logError("MCP")
            << "Refusing to bind MCP server to non-local host '" << host
            << "' without a token. Pass a token to startHttpServer to expose it (the MCP "
               "surface can inject input and mutate the scene).";
        return;
    }
    internal::mcpAuthToken() = effectiveToken;
    internal::mcpLoopbackOnly().store(isLoopback);

    const auto limits = getAdmissionLimits();
    svr = std::make_unique<McpSocketServer>();
    svr->new_task_queue = [limits] { return new AdmittedQueue(limits); };
    // Bound (security): upstream limits Content-Length; the content receiver checks chunked and decoded body bytes.
    svr->set_payload_max_length(limits.bodyBytes);
    // Bound (security): inactive reads/writes and idle keep-alive sockets expire; a connection serves at most 100 requests.
    svr->set_read_timeout(5);
    svr->set_write_timeout(5);
    svr->set_keep_alive_timeout(5);
    // Avoid Nagle/delayed-ACK stalls between response headers and large bodies on reused connections.
    svr->set_tcp_nodelay(true);
    svr->set_keep_alive_max_count(100);
    svr->set_idle_interval(0, 10000);
    svr->set_pre_routing_handler([limits](const httplib::Request& req, httplib::Response& res) {
        if (req.has_header("Content-Length") && req.get_header_value_u64("Content-Length") > limits.bodyBytes) {
            res.status = 413;
        } else if (req.method == "POST" && req.path == "/mcp") {
            if (!checkRequest(req, res, true)) {
                res.set_header("Connection", "close");
                return httplib::Server::HandlerResponse::Handled;
            }
        } else if ((req.has_header("Content-Length") && req.get_header_value_u64("Content-Length") != 0) ||
                   req.has_header("Transfer-Encoding")) {
            // Only the MCP content receiver accepts bodies, including decoded data.
            res.status = req.method == "PRI" ? 400 : 404;
        }
        if (res.status >= 400) {
            res.set_header("Connection", "close");
            return httplib::Server::HandlerResponse::Handled;
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });
    svr->set_logger([limits](const httplib::Request& req, const httplib::Response& res) {
        if (activeIngressStream) activeIngressStream->response(req);
        if (res.status == 413) admissionRejected(AdmissionStore::Body, limits.bodyBytes, limits.bodyBytes + 1);
        if (res.status == 414) admissionRejected(AdmissionStore::RequestLine, 8192, 8193);
    });
    svr->set_exception_handler([](const httplib::Request&, httplib::Response& res, std::exception_ptr) {
        res.status = 500;
        res.set_header("Connection", "close");
        res.set_content(allocationErrorReply(), "application/json");
    });
    svr->set_error_handler([](const httplib::Request&, httplib::Response& res) {
        if (res.status == 413) res.set_content("{\"error\":\"MCP body limit exceeded\"}", "application/json");
    });

    // A fixed port that is already in use fails to bind and is reported below.
    // POSIX: SO_REUSEADDR only, as TcpServer does. Windows: SO_EXCLUSIVEADDRUSE
    // only, so a port another socket holds fails to bind.
    svr->set_socket_options([](socket_t sock) {
#ifdef _WIN32
        BOOL opt = TRUE;
        setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                   reinterpret_cast<const char*>(&opt), sizeof(opt));
#else
        int opt = 1;
        setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif
    });

    // POST /mcp — JSON-RPC requests. No CORS header: MCP clients are native and
    // ignore CORS, while a wildcard origin would let any web page in the user's
    // browser drive the local server. (OPTIONS preflight handler dropped too.)
    svr->Post("/mcp", [limits](const httplib::Request& request, httplib::Response& res, const httplib::ContentReader& reader) {
        httplib::Request req = request;
        bool bodyRejected = false;
        const bool read = reader([&](const char* data, size_t count) {
            // Bound (security): decoded JSON is checked before append, independently of its wire representation.
            if (count > limits.bodyBytes - req.body.size()) {
                bodyRejected = true;
                return false;
            }
            req.body.append(data, count);
            return true;
        });
        const bool metadataRejected = activeIngressStream && activeIngressStream->overflowed();
        if (!read || metadataRejected) {
            if (metadataRejected) res.status = 431;
            else if (bodyRejected) res.status = 413;
            res.set_header("Connection", "close");
            return;
        }
        if (!internal::checkRequest(req, res, true)) return;

        // Bearer auth when a token is configured (always so for non-loopback).
        const std::string& tok = internal::mcpAuthToken();
        if (!tok.empty()) {
            auto it = req.headers.find("Authorization");
            if (it == req.headers.end() || !internal::bearerTokenMatches(it->second, tok)) {
                res.status = 401;
                res.set_content("{\"error\":\"unauthorized\"}", "application/json");
                return;
            }
        }

        auto p = std::make_shared<std::promise<internal::ReplyThunk>>();
        auto f = p->get_future().share();
        struct PromiseScope {
            std::shared_ptr<std::promise<ReplyThunk>> promise;
            ~PromiseScope() { untrackHttpPromise(promise); }
        } promiseScope{p};

        McpRequest mcpReq;
        mcpReq.body = req.body;
        mcpReq.response = p;

        internal::enqueueHttpRequest(std::move(mcpReq), f);

        // Block until main thread processes the request, then execute the
        // reply thunk HERE — heavy two-stage work (thumbnail encode etc.) runs
        // on this worker thread, not the frame loop.
        const internal::ReplyThunk& thunk = f.get();
        std::string result;
        try {
            result = thunk();
        } catch (const AdmissionError&) {
            res.status = 503;
            res.set_header("X-MCP-Reason", "MCP admission limit exceeded");
            return;
        } catch (const std::bad_alloc&) {
            const auto parsed = parseRequest(req.body);
            result = allocationErrorReply(parsed.is_object() && parsed.contains("id") ? parsed["id"] : json(nullptr));
        } catch (const std::exception& e) {
            result = "{\"error\":\"MCP reply construction failed\"}";
        }
        if (result.empty()) {
            res.status = 202;
            return;
        }
        res.set_content(result, "application/json");
    });

    auto unsupportedMethod = [](const httplib::Request& req, httplib::Response& res) {
        if (!internal::checkRequest(req, res, false)) return;
        res.status = 405;
    };
    svr->Get("/mcp", unsupportedMethod);
    svr->Delete("/mcp", unsupportedMethod);

    // GET / — Server info
    svr->Get("/", [](const httplib::Request& req, httplib::Response& res) {
        if (!internal::checkRequest(req, res, false)) return;
        json info = {
            {"name", "TrussC MCP Server"},
            {"transport", "http"},
            {"endpoint", "/mcp"}
        };
        res.set_content(internal::dumpReply(info), "application/json");
    });

    int actualPort = port > 0 ? (svr->bind_to_port(host.c_str(), port) ? port : -1)
                              : svr->bind_to_any_port(host.c_str());
    if (actualPort <= 0) {
        trussc::logError("MCP") << "Failed to bind HTTP server to " << host << ":" << port;
        svr.reset();
        return;
    }
    healthOnlyEndpoint() = healthEndpoint;
    internal::resetHttpChannel();
    internal::getHttpPort().store(actualPort);
    httpListenerConfig() = {port, host, opener};
    internal::getHttpThread() = std::make_unique<std::thread>([]() {
        trussc::setCurrentThreadName("mcp-http");
        internal::getHttpServer()->listen_after_bind();
    });
    svr->wait_until_ready();
    internal::startLogCapture();
    // Binding and readiness complete on the caller's thread. Deliver the
    // Notice here too, so Logger listeners do not run on the HTTP thread.
    trussc::logNotice("MCP") << "HTTP server listening on http://" << host
                             << ":" << actualPort << "/mcp";
}

#endif // __EMSCRIPTEN__

Server& Server::instance() {
    static Server server;
    // Build the core registry once, even when the first registration is from
    // a guest. Core handlers outlive that guest and must have no guest owner.
    static const bool registered = [&] {
        ::trussc::internal::AppOwnerScope process({});
        internal::registerStandardTools(server);
        return true;
    }();
    (void)registered;
    return server;
}

} // namespace internal

#ifndef __EMSCRIPTEN__
void startHttpServer(int port, const std::string& host, const std::string& token) {
    // Reject before changing exposure or explicit ownership. A rejected call
    // must not widen a health-only listener or preserve one on Public downgrade.
    if (internal::getHttpServer() && !internal::environmentClosesMcp()) {
        const auto& config = internal::httpListenerConfig();
        if ((port != config.requestedPort && port != getHttpPort()) ||
            host != config.host || internal::effectiveAuthToken(token) != internal::mcpAuthToken()) {
            logError("MCP") << "already listening on " << config.host << ":" << getHttpPort()
                << ", opened by " << config.opener
                << "; call startHttpServer(port, host, token) before setToolLevel() to choose the address";
            return;
        }
    }
    const bool wasFull = internal::getHttpServer() && !internal::healthOnly();
    internal::startHttpServerImpl(port, host, token, false, "startHttpServer()");
    if (internal::getHttpServer()) {
        internal::explicitlyOpened() = true;
        if (!wasFull) internal::logExposure();
    }
}

void stopHttpServer() {
    {
        std::vector<McpRequest> queued;
        {
            std::lock_guard<std::mutex> lock(internal::httpQueueMutex());
            queued = internal::getHttpChannel().receiveAll();
            internal::getHttpChannel().close();
        }
        for (auto& request : queued) {
            internal::completeTerminalResponse(request.response, [&] {
                return internal::normalExitReply(request.body);
            });
        }
    }
    // Unblock any HTTP workers still waiting on a deferred reply — no more frames
    // will be presented, so their producers would never run (and a blocked
    // worker would stall the server shutdown below).
    {
        // Take them out under the lock: another thread may be draining
        // the same list (see deferredResponsesMutex()).
        std::vector<internal::DeferredResponse> list;
        {
            std::lock_guard<std::mutex> lock(internal::deferredResponsesMutex());
            list.swap(internal::deferredResponses());
        }
        for (auto& d : list) {
            // During an app exit, say so (with the reason); otherwise the
            // server was just stopped.
            internal::completeTerminalResponse(d.response, [&] {
                const std::string message = trussc::internal::exitReason().empty()
                    ? std::string("the MCP server shut down before the reply was produced")
                    : internal::normalExitMessage();
                return internal::toolError(d.id, message);
            }, d.id);
        }
        list.clear();
    }

    // A main-thread handler may have removed its request from the channel
    // without publishing a deferral yet. Complete those promises as well.
    {
        std::remove_reference_t<decltype(internal::activeHttpPromises())> active;
        {
            std::lock_guard<std::mutex> lock(internal::httpQueueMutex());
            active.swap(internal::activeHttpPromises());
        }
        for (auto& entry : active) {
            // Queued/deferred completion may already have answered this entry.
            // Avoid rebuilding an error (and charging it) for a ready promise.
            if (entry.future.valid() && entry.future.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
                continue;
            if (auto promise = entry.promise.lock()) {
                internal::completeTerminalResponse(promise, [&] {
                    return internal::normalExitReply(entry.body);
                });
            }
        }
    }

    auto& svr = internal::getHttpServer();
    if (svr) {
        svr->stop();
    }

    internal::getHttpChannel().close();

    auto& t = internal::getHttpThread();
    if (t && t->joinable()) t->join();
    t.reset();
    svr.reset();
    internal::stopLogCapture();
    internal::getHttpPort().store(0);
    internal::explicitlyOpened() = false;
    internal::healthOnlyEndpoint() = false;
}

#endif

// setToolLevel() opens the server for a ReadOnly/Control grant. The deprecated
// register*Tools() aliases keep the v0.7 rule instead (registering does not
// open the server) until they are removed in v1.0.0, so they pass open=false.
static void applyToolLevel(ToolLevel level, bool open) {
    const auto previousLevel = getToolLevel();
#ifndef __EMSCRIPTEN__
    const bool wasFull = internal::getHttpServer() && !internal::healthOnly();
#endif
    // Dev builds stay Control, so the Public downgrade policy never applies.
    internal::grantedToolLevel().store(internal::isDevBuild() ? ToolLevel::Control : level);
    if (internal::environmentClosesMcp()) {
        if (open) internal::startConfiguredServer("the grant");
    } else if (getToolLevel() >= ToolLevel::ReadOnly) {
        // A running health-only listener becomes a full endpoint either way.
        internal::healthOnlyEndpoint() = false;
        if (open) internal::startConfiguredServer("the grant");
    } else if (previousLevel > ToolLevel::Public && !internal::explicitlyOpened()) {
#ifndef __EMSCRIPTEN__
        if (internal::getHttpServer()) {
            if (internal::environmentRequestsMcp()) internal::healthOnlyEndpoint() = true;
            else stopHttpServer();
        }
#endif
    }
#ifndef __EMSCRIPTEN__
    if (!wasFull || getToolLevel() > previousLevel) internal::logExposure();
#endif
}

void setToolLevel(ToolLevel level) { applyToolLevel(level, true); }

void internal::grantToolLevelWithoutOpening(ToolLevel level) { applyToolLevel(level, false); }

ToolLevel getToolLevel() {
    return internal::grantedToolLevel().load();
}

} // namespace mcp
} // namespace trussc
