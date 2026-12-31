// =============================================================================
// tcStandardTools.cpp - the standard MCP tool sets
// =============================================================================
// Core handlers are defined in the host library so input dispatch and window
// state stay shared with hot reload guests. Registration happens once through
// Server::instance(); the granted level controls exposure on every request.
// =============================================================================

#include <TrussC.h>
#include "impl/tcJpegEncode.h"
#include <deque>
#include <mutex>
#include "tcStandardTools.h"
#include "internal/tcProfilerInternal.h"
#include "internal/tcProfileClassify.h"
#include <map>
#include <tuple>
#include <unordered_map>
#include <numeric>
#include "tcAnalyzeImage.h"
#include "tcAudioTools.h"

#include "tcUtils.h"
#include "tcTime.h"
#include "../events/tcCoreEvents.h"
#include "../graphics/tcPixels.h"
#include "stb/stb_image_write.h"
#include <cmath>
#include <charconv>
#include <cstdlib>
#include <cstring>
#include <type_traits>
#include <filesystem>
#include <limits>
#include <optional>
#include <sstream>

// Platform bits for internal process health counters
#if defined(__APPLE__)
#include <mach/mach.h>
#include <pthread.h>
#include <sys/resource.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <processsnapshot.h>
#elif !defined(__EMSCRIPTEN__)
#include <dirent.h>
#include <fstream>
#include <sys/resource.h>
#include <unistd.h>
#endif

// Forward declaration for stbi_write_png_to_mem (missing in older stb_image_write.h headers)
extern "C" unsigned char *stbi_write_png_to_mem(const unsigned char *pixels, int stride_bytes, int x, int y, int n, int *out_len);

namespace trussc {
namespace internal { double measuredWindowRate(const WindowContext&); }
namespace {
template<class T>
void writeMcpMembers(T& object, Json& out, bool includeDerived) {
    JsonWriteReflector writer;
    writer.includeDerived = includeDerived;
    object.reflectMembers(writer);
    if (!writer.members.empty()) out["members"] = std::move(writer.members);
    if (includeDerived && !writer.derived.empty()) out["derived"] = std::move(writer.derived);
}
}

#if TC_PROFILER
Json internal::profileToJson(const Profile& p, bool supported, int top) {
    json functions = json::array(), edges = json::array(), nodes = json::array(), classes = json::array();
    // Keep the union of the self ranking and own ranking, preserving self order.
    std::vector<size_t> byOwn(p.functions.size());
    std::iota(byOwn.begin(), byOwn.end(), size_t{0});
    std::stable_sort(byOwn.begin(), byOwn.end(), [&](size_t a, size_t b) { return p.functions[a].own > p.functions[b].own; });
    std::vector<bool> keep(p.functions.size());
    for (size_t i = 0; i < std::min(p.functions.size(), static_cast<size_t>(top)); ++i) {
        keep[i] = true;
        if (p.functions[byOwn[i]].own) keep[byOwn[i]] = true;
    }
    for (size_t i = 0; i < p.functions.size(); ++i) {
        if (!keep[i]) continue;
        const auto& f = p.functions[i];
        std::ostringstream address; address << "0x" << std::hex << f.address;
        functions.push_back({{"name", f.name}, {"shortName", f.shortName}, {"module", f.module}, {"address", address.str()},
            {"self", f.self}, {"total", f.total}, {"wait", f.wait}, {"own", f.own}});
    }
    for (const auto& e : p.edges) {
        if (edges.size() == static_cast<size_t>(top)) break;
        std::ostringstream callerAddress, calleeAddress;
        callerAddress << "0x" << std::hex << e.callerAddress;
        calleeAddress << "0x" << std::hex << e.calleeAddress;
        edges.push_back({{"caller", e.caller}, {"callerShort", e.callerShort}, {"calleeShort", e.calleeShort}, {"callerAddress", callerAddress.str()},
            {"callee", e.callee}, {"calleeAddress", calleeAddress.str()}, {"samples", e.samples}});
    }
    for (const auto& n : p.nodes) {
        if (nodes.size() == static_cast<size_t>(top)) break;
        nodes.push_back({{"id", std::to_string(n.id)}, {"type", n.type}, {"alive", n.alive},
            {"samples", n.samples}, {"byPhase", n.byPhase}});
    }
    for (const auto& c : p.classes) {
        if (classes.size() == static_cast<size_t>(top)) break;
        classes.push_back({{"type", c.type}, {"instances", c.instances}, {"samples", c.samples}, {"byPhase", c.byPhase}});
    }
    json threads = json::array();
    for (const auto& t : p.threads) {
        // OS labels can contain malformed UTF-8. Sanitize before returning the
        // JSON value too, so direct consumers can serialize it with strict dump.
        const auto name = json::parse(json(t.name).dump(-1, ' ', false, json::error_handler_t::replace));
        threads.push_back({{"id", std::to_string(t.id)}, {"name", name}, {"entry", json::parse(json(t.entry).dump(-1, ' ', false, json::error_handler_t::replace))}, {"samples", t.samples}, {"main", t.main}, {"cpuSeconds", t.cpuSeconds}, {"alive", t.alive}});
    }
    return json{{"threads", threads}, {"status", "ok"}, {"schemaVersion", 1}, {"supported", supported}, {"running", p.running},
        {"frames", p.frames}, {"seconds", p.seconds}, {"sampleHz", p.sampleHz}, {"samples", p.samples}, {"waitSamples", p.waitSamples}, {"dropped", p.dropped},
        {"truncated", p.truncated}, {"unattributed", p.unattributed}, {"functions", functions}, {"edges", edges}, {"nodes", nodes}, {"classes", classes}};
}

Json internal::profileCallTree(const ProfileReadSnapshot& snapshot, uint64_t minSamples) {
    struct TreeNode {
        uint64_t samples = 0, self = 0;
        std::map<uint32_t, TreeNode> children;
    };
    const ProfileDenseFunctions dense(snapshot);
    std::vector<std::string> addresses;
    addresses.reserve(dense.functions.size());
    for (const auto* function : dense.functions) {
        std::ostringstream hex; hex << "0x" << std::hex << function->address;
        addresses.push_back(hex.str());
    }
    TreeNode root;
    for (const auto& stack : snapshot.stacks) {
        auto* node = &root;
        for (auto it = stack.frames.rbegin(); it != stack.frames.rend(); ++it) {
            node = &node->children[dense.indices[*it]];
            node->samples += stack.samples;
        }
        if (!stack.frames.empty()) node->self += stack.samples;
    }
    auto emit = [&](auto&& emit, const TreeNode& parent) -> Json {
        struct Row {
            const TreeNode* node;
            const std::string *name, *module, *address;
        };
        std::vector<Row> rows;
        rows.reserve(parent.children.size() + 1);
        TreeNode other;
        for (const auto& [index, node] : parent.children) {
            if (node.samples < minSamples) {
                other.samples += node.samples;
                other.self += node.self;
            } else {
                const auto* function = dense.functions[index];
                rows.push_back({&node, &function->name, &function->module, &addresses[index]});
            }
        }
        const std::string otherName = "(other)", otherModule, otherAddress = "0x0";
        if (other.samples) rows.push_back({&other, &otherName, &otherModule, &otherAddress});
        std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
            if (a.node->samples != b.node->samples) return a.node->samples > b.node->samples;
            if (*a.name != *b.name) return *a.name < *b.name;
            return *a.address < *b.address;
        });
        Json siblings = Json::array();
        for (const auto& row : rows) {
            Json child{{"name", *row.name}, {"module", *row.module}, {"address", *row.address},
                {"samples", row.node->samples}, {"self", row.node->self}};
            // Emit after ordering lightweight rows, moving children into place.
            // The previous initializer-list form also moved its rvalue children.
            child["children"] = emit(emit, *row.node);
            siblings.push_back(std::move(child));
        }
        return siblings;
    };
    return emit(emit, root);
}

Json internal::profileCallTree(const std::deque<ProfileSample>& samples, const ProfileSymbols& symbols,
    double begin, double end, uint64_t minSamples) {
    return internal::profileCallTree(countProfileSamples(samples, symbols, begin, end), minSamples);
}

Json internal::profileSnapshotToJson(const ProfileReadSnapshot& snapshot, bool supported, int topN,
    bool tree, uint64_t minSamples) {
    auto out = profileToJson(aggregateProfile(snapshot), supported, topN);
    if (tree) out["callTree"] = profileCallTree(snapshot, minSamples);
    // Group by the app-class evidence, not full call stacks. Keep group identities
    // so a file containing several classes still credits each sample only once.
    // This function runs in the second (worker) stage for presenting apps.
    if (snapshot.main && snapshot.lifecycleRequested) {
        using Counts = std::array<uint64_t, 6>;
        using Key = std::tuple<std::vector<std::string>, std::vector<std::pair<std::string, std::string>>,
            std::vector<std::tuple<std::string, std::string, uintptr_t>>>;
        std::map<Key, Counts> groups;
        std::unordered_map<std::string, std::pair<std::string, std::string>> names;
        auto collect = [&](const ProfileReadSnapshot& source, int threadSlot) {
            const size_t phases[] = {static_cast<size_t>(ProfilePhase::Setup),
                static_cast<size_t>(ProfilePhase::Update), static_cast<size_t>(ProfilePhase::Draw),
                static_cast<size_t>(ProfilePhase::Event)};
            for (const auto& stack : source.stacks) {
                Counts counts{};
                if (threadSlot >= 0) counts[threadSlot] = stack.samples;
                else for (size_t slot = 0; slot < 4; ++slot) counts[slot] = stack.byPhase[phases[slot]];
                if (std::all_of(counts.begin(), counts.end(), [](auto n) { return n == 0; })) continue;
                Key key;
                for (size_t index : stack.frames) {
                    const auto& frame = source.functions[index];
                    // macOS can resolve private app symbols later through the Hub's
                    // existing background symbolizer. Retain only those sparse frames.
                    if (frame.name.find("+0x") != std::string::npos) {
                        std::get<2>(key).emplace_back(frame.name, frame.module, frame.address);
                        continue;
                    }
                    auto [found, added] = names.try_emplace(frame.name);
                    if (added) {
                        auto name = profileDemangledName(frame.name);
                        name = profileThreadCallable(name).value_or(name);
                        if (profileCodeSource(name, "", false, "") == ProfileCodeSource::app) {
                            auto owner = profileClassQualifier(name);
                            if (!owner.empty()) found->second = {std::move(owner), std::move(name)};
                        }
                    }
                    const auto& [owner, name] = found->second;
                    if (owner.empty()) continue;
                    std::get<0>(key).push_back(owner);
                    auto bare = owner.substr(owner.rfind("::") == std::string::npos ? 0 : owner.rfind("::") + 2);
                    bare.resize(bare.find('<') == std::string::npos ? bare.size() : bare.find('<'));
                    std::get<0>(key).push_back(std::move(bare));
                    // Preserve legacy specialization matching, including callable
                    // templates; ordinary methods need no function names on the wire.
                    if (name.find('<') != std::string::npos) std::get<1>(key).emplace_back(owner, name);
                }
                auto unique = [](auto& values) {
                    std::sort(values.begin(), values.end());
                    values.erase(std::unique(values.begin(), values.end()), values.end());
                };
                unique(std::get<0>(key)); unique(std::get<1>(key)); unique(std::get<2>(key));
                auto& sum = groups[key];
                for (size_t slot = 0; slot < 6; ++slot) sum[slot] += counts[slot];
            }
        };
        collect(snapshot, -1);
        for (const auto& source : snapshot.lifecycleThreads) collect(source, source.lifecycleThreadSlot);
        auto rows = Json::array();
        for (const auto& [key, counts] : groups) {
            Json row{{"classes", std::get<0>(key)}, {"byPhase", counts}};
            if (!std::get<1>(key).empty()) {
                row["templates"] = Json::array();
                for (const auto& [owner, name] : std::get<1>(key))
                    row["templates"].push_back({{"owner", owner}, {"name", name}});
            }
            if (!std::get<2>(key).empty()) {
                row["unresolved"] = Json::array();
                for (const auto& [name, module, pc] : std::get<2>(key)) {
                    std::ostringstream address; address << "0x" << std::hex << pc;
                    row["unresolved"].push_back({{"name", name}, {"module", module}, {"address", address.str()}});
                }
            }
            rows.push_back(std::move(row));
        }
        out["lifecycleClasses"] = std::move(rows);
    }
    return out;
}

Json internal::readProfileToJson(double seconds, bool supported, int topN, bool tree, uint64_t minSamples, uint64_t thread, bool lifecycle) {
    return profileSnapshotToJson(snapshotProfile(seconds, thread, lifecycle), supported, topN, tree, minSamples);
}

#endif // TC_PROFILER

Json nodeToJson(Node& node, int maxDepth, bool includeDerived) {
    Json j = Json::object();
    j["type"] = node.getTypeName();
    if (node.hasName()) j["name"] = node.getName();
    j["id"] = node.getInstanceId();
    j["members"] = Json::object();
    writeMcpMembers(node, j, includeDerived);
    auto mods = node.getMods();
    if (!mods.empty()) {
        Json jmods = Json::array();
        for (Mod* m : mods) {
            Json jm = Json::object();
            Mod& mod = *m;
            jm["type"] = shortTypeName(typeid(mod));
            writeMcpMembers(mod, jm, includeDerived);
            jmods.push_back(std::move(jm));
        }
        j["mods"] = std::move(jmods);
    }
    if (node.getChildCount() > 0) {
        if (maxDepth == 0) {
            j["childCount"] = node.getChildCount();
        } else {
            Json children = Json::array();
            for (auto& c : node.getChildren()) {
                children.push_back(nodeToJson(*c, maxDepth < 0 ? -1 : maxDepth - 1, includeDerived));
            }
            // Move — an lvalue assignment would deep-copy the whole subtree
            // JSON at every tree level (O(n^2) on deep chains).
            j["children"] = std::move(children);
        }
    }
    return j;
}

} // namespace trussc

namespace trussc::mcp::internal {

namespace {

std::optional<IVec2> windowToolPosition(const Window& w) {
    if constexpr (Platform::isWeb() || Platform::isIOS() || Platform::isAndroid()) return std::nullopt;
    if (headless::isActive()) return std::nullopt;
    const auto* ops = trussc::internal::WindowRequestAccess::binding(w).operations;
    if (!ops || !ops->position) return std::nullopt;
    return w.getPos();
}

IVec2 windowToolReplySize(const Window& w) {
    const auto& b = trussc::internal::WindowRequestAccess::binding(w);
    int width = 0, height = 0;
    if (b.operations && b.operations->readClientSize &&
        b.operations->readClientSize(b.handle, b.user, width, height)) {
        // Match the X11 tick's logical-size conversion using this target's DPI.
        // These observations belong only to the reply, never to drawing metadata.
        const float scale = b.metadata.dpi_scale > 0.0f ? b.metadata.dpi_scale : 1.0f;
        return {int(float(width) / scale + 0.5f), int(float(height) / scale + 0.5f)};
    }
    return {w.getWidth(), w.getHeight()};
}

int inputInteger(const json& a, const char* name, int minimum, int maximum) {
    auto it = a.find(name);
    if (it != a.end() && it->is_number_integer()) {
        if (it->is_number_unsigned()) {
            const auto value = it->get<uint64_t>();
            if ((minimum <= 0 || value >= static_cast<uint64_t>(minimum)) &&
                value <= static_cast<uint64_t>(maximum)) return static_cast<int>(value);
        } else {
            const auto value = it->get<int64_t>();
            if (value >= minimum && value <= maximum) return static_cast<int>(value);
        }
    }
    throw InputArgumentError(std::string(name) + " must be an integer in [" +
        std::to_string(minimum) + ", " + std::to_string(maximum) + "]");
}

int inputKey(const json& a) {
    const int key = inputInteger(a, "key", SAPP_KEYCODE_SPACE, SAPP_KEYCODE_MENU);
    // Match the 120 defined nonzero codes; numeric gaps are not keys.
    if (key == SAPP_KEYCODE_SPACE || key == SAPP_KEYCODE_APOSTROPHE ||
        (key >= SAPP_KEYCODE_COMMA && key <= SAPP_KEYCODE_9) ||
        key == SAPP_KEYCODE_SEMICOLON || key == SAPP_KEYCODE_EQUAL ||
        (key >= SAPP_KEYCODE_A && key <= SAPP_KEYCODE_RIGHT_BRACKET) ||
        key == SAPP_KEYCODE_GRAVE_ACCENT ||
        (key >= SAPP_KEYCODE_WORLD_1 && key <= SAPP_KEYCODE_WORLD_2) ||
        (key >= SAPP_KEYCODE_ESCAPE && key <= SAPP_KEYCODE_END) ||
        (key >= SAPP_KEYCODE_CAPS_LOCK && key <= SAPP_KEYCODE_PAUSE) ||
        (key >= SAPP_KEYCODE_F1 && key <= SAPP_KEYCODE_F25) ||
        (key >= SAPP_KEYCODE_KP_0 && key <= SAPP_KEYCODE_KP_EQUAL) ||
        (key >= SAPP_KEYCODE_LEFT_SHIFT && key <= SAPP_KEYCODE_MENU)) return key;
    throw InputArgumentError("key must be a defined nonzero sokol_app key code");
}

void validateInputModifiers(const json& a) {
    for (const char* flag : {"shift", "ctrl", "alt", "super"}) {
        auto it = a.find(flag);
        if (it != a.end() && !it->is_boolean())
            throw InputArgumentError(std::string(flag) + " must be a boolean");
    }
}

float inputFloat(const json& a, const char* name) {
    auto it = a.find(name);
    if (it != a.end() && it->is_number()) {
        const double value = it->get<double>();
        // Bound (abi): MCP coordinates and scroll deltas must fit finite float event fields. Overflow returns JSON-RPC -32602 before callbacks or state changes.
        if (std::isfinite(value) && std::abs(value) <= std::numeric_limits<float>::max())
            return static_cast<float>(value);
    }
    throw InputArgumentError(std::string(name) + " must be a finite float");
}

int inputMouseButton(const json& a, bool move = false) {
    if (!a.contains("button")) return move ? -1 : SAPP_MOUSEBUTTON_LEFT;
    return inputInteger(a, "button", move ? -1 : SAPP_MOUSEBUTTON_LEFT, SAPP_MOUSEBUTTON_MIDDLE);
}

// Shared by color analysis and stencil capture; resolve again in the deferred
// producer so a moved or destroyed Fbo cannot leave a stale pointer there.
json resolveDebugObject(trussc::internal::DebugObjectKind kind, const json& selector,
                        uint64_t& index, void*& object) {
    auto error = [](const std::string& message) { return json{{"status","error"},{"message",message}}; };
    bool byIndex = selector.is_number_unsigned() || selector.is_number_integer();
    std::string name;
    if (byIndex) {
        if (selector.is_number_integer() && selector.get<int64_t>()<0) return error("negative object index");
        index=selector.get<uint64_t>();
    } else {
        name=selector.get<std::string>();
        if (name.empty()) return error("use an index for unnamed objects");
    }
    std::string matchingIndices;
    size_t matches = 0;
    for (const auto& e : trussc::internal::debugObjects(kind)) {
        if ((byIndex && e.index==index)||(!byIndex && e.name==name)) {
            if (matches++) matchingIndices += ", ";
            matchingIndices += std::to_string(e.index);
            object=e.object; index=e.index;
        }
    }
    if (matches>1) return error("debug name " + json(name).dump() +
        " is ambiguous (indices " + matchingIndices + "); use an index");
    if (!object && !byIndex && name.find_first_not_of("0123456789")==std::string::npos) {
        index=std::stoull(name);
        for (const auto& e : trussc::internal::debugObjects(kind))
            if (e.index==index) object=e.object;
    }
    if (!object) return error("image source no longer exists or was not found");
    return nullptr;
}

} // namespace

namespace {
struct BoxSpan {
    int begin, end;
    uint64_t area[2], reciprocal[2];
};

template<int Channels, typename Sample>
void boxRow(const Sample* row, unsigned char* output, const std::vector<BoxSpan>& spans,
            int heightKind) {
    for (size_t x = 0; x < spans.size(); ++x) {
        const auto& span = spans[x];
        if constexpr (std::is_same_v<Sample, unsigned char>) {
            if (span.area[heightKind] == 1) {
                std::memcpy(output + x * Channels, row + size_t(span.begin) * Channels, Channels);
                continue;
            }
        }
        uint64_t sums[Channels] = {};
        for (int sx = span.begin; sx < span.end; ++sx)
            for (int c = 0; c < Channels; ++c)
                sums[c] += row[size_t(sx) * Channels + c];
        const uint64_t multiplier = span.reciprocal[heightKind];
        if (multiplier) {
            for (int c = 0; c < Channels; ++c)
                output[x * Channels + c] = static_cast<unsigned char>((sums[c] * multiplier) >> 32);
        } else {
            for (int c = 0; c < Channels; ++c)
                output[x * Channels + c] = static_cast<unsigned char>(sums[c] / span.area[heightKind]);
        }
    }
}

template<typename Sample>
void boxRowChannels(const Sample* row, unsigned char* output, const std::vector<BoxSpan>& spans,
                    int heightKind, int channels) {
    switch (channels) {
        case 1: boxRow<1>(row, output, spans, heightKind); break;
        case 2: boxRow<2>(row, output, spans, heightKind); break;
        case 3: boxRow<3>(row, output, spans, heightKind); break;
        case 4: boxRow<4>(row, output, spans, heightKind); break;
    }
}
} // namespace

void downscaleImage(const unsigned char* src, int srcW, int srcH, int channels,
                    std::vector<unsigned char>& dst, int dstW, int dstH) {
    if (dstW <= 0 || dstH <= 0 || channels <= 0) throw std::runtime_error("invalid image dimensions");
    dst.resize(size_t(dstW) * dstH * channels);
    const int shortHeight = std::max(srcH / dstH, 1);
    std::vector<BoxSpan> spans(dstW);
    for (int x = 0; x < dstW; ++x) {
        auto& span = spans[x];
        span.begin = int(size_t(x) * srcW / dstW);
        span.end = std::max(int(size_t(x + 1) * srcW / dstW), span.begin + 1);
        for (int kind = 0; kind < 2; ++kind) {
            const uint64_t n = uint64_t(span.end - span.begin) * (uint64_t(shortHeight) + kind);
            span.area[kind] = n;
            // For n <= 4096 and sum <= 255*n, rounding 2^32/n up adds
            // less than 1/n to sum/n (255*n*n < 2^32). Thus truncation is
            // exact, including at multiples of n; the product fits uint64_t.
            // Larger boxes retain integer division and the original sum range.
            span.reciprocal[kind] = n <= 4096 ? ((uint64_t(1) << 32) + n - 1) / n : 0;
        }
    }
    const size_t rowSize = size_t(srcW) * channels;
    std::vector<uint64_t> row;
    if (srcH > dstH) row.resize(rowSize);
    for (int y = 0; y < dstH; ++y) {
        const int sy0 = int(size_t(y) * srcH / dstH);
        const int sy1 = std::max(int(size_t(y + 1) * srcH / dstH), sy0 + 1);
        auto* output = dst.data() + size_t(y) * dstW * channels;
        if (sy1 - sy0 == 1) {
            boxRowChannels(src + size_t(sy0) * rowSize, output, spans, 0, channels);
        } else {
            std::fill(row.begin(), row.end(), uint64_t(0));
            for (int sy = sy0; sy < sy1; ++sy) {
                const auto* input = src + size_t(sy) * rowSize;
                for (size_t i = 0; i < rowSize; ++i) row[i] += input[i];
            }
            boxRowChannels(row.data(), output, spans, sy1 - sy0 - shortHeight, channels);
        }
    }
}

json pixelsToImageJson(const trussc::Pixels& px, const std::string& format,
                       int reqWidth, int quality) {
    int srcW = px.getWidth(), srcH = px.getHeight();
    int ch   = px.getChannels();
    int dstW = (reqWidth > 0) ? std::min(reqWidth, srcW) : srcW;
    int dstH = std::max(1, (int)std::lround((double)srcH * dstW / srcW));

    const unsigned char* data = px.getData();
    std::vector<unsigned char> scaled;
    if (dstW != srcW) {
        downscaleImage(px.getData(), srcW, srcH, ch, scaled, dstW, dstH);
        data = scaled.data();
    }

    std::vector<unsigned char> out;
    if (format == "png") {
        int len = 0;
        std::unique_ptr<unsigned char, decltype(&std::free)> png(
            stbi_write_png_to_mem(data, 0, dstW, dstH, ch, &len), &std::free);
        // The C encoder returned safely; throw only here, after all C frames ended.
        if (!png) throw std::bad_alloc();
        out.assign(png.get(), png.get() + len);
    } else {
        trussc::internal::encodeJpeg(data, dstW, dstH, ch, quality, out);
    }
    if (out.empty()) {
        return json{{"status", "error"}, {"message", format + " encode failed"}};
    }
    return json{{"mimeType", format == "png" ? "image/png" : "image/jpeg"},
                {"data", trussc::toBase64(out)},
                {"width", dstW},
                {"height", dstH}};
}

json imageContentResult(json img) {
    if (!img.contains("data")) return img;  // error object
    json meta = json::object();
    for (auto& key : {"x", "y", "width", "height", "sourceWidth", "sourceHeight", "format",
                      "encoding", "origin", "interpretation", "frame", "target", "dpiScale"}) {
        if (img.contains(key)) meta[key] = img[key];
    }
    return json::array({
        json{{"type", "image"}, {"data", img["data"]}, {"mimeType", img["mimeType"]}},
        json{{"type", "text"}, {"text", meta.dump()}},
    });
}

void addStatusEntry(StatusEntry entry) {
    if (mcp::internal::refuseRetiringRegistration("status", entry.name)) return;
    entry.owner = mcp::internal::registrationOwner();
    entry.getter = ::trussc::internal::appOwnedCallback(entry.getter);
    auto& reg = statusRegistry();
    for (auto& e : reg) {
        if (e.name == entry.name) { e = std::move(entry); return; }
    }
    reg.push_back(std::move(entry));
}

int64_t currentPid() {
#if defined(_WIN32)
    return (int64_t)GetCurrentProcessId();
#elif defined(__EMSCRIPTEN__)
    return 0;
#else
    return (int64_t)getpid();
#endif
}

// User + system CPU time of the whole process so far, in seconds; nullopt where it
// cannot be read. A monitor turns the change between two polls into a CPU percentage.
std::optional<double> processCpuSeconds() {
#if defined(_WIN32)
    FILETIME created, exited, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) return std::nullopt;
    const auto ticks = [](const FILETIME& t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    return double(ticks(kernel) + ticks(user)) / 1e7;  // 100 ns units
#elif defined(__EMSCRIPTEN__)
    return std::nullopt;
#else
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) return std::nullopt;
    const auto seconds = [](const timeval& t) { return double(t.tv_sec) + double(t.tv_usec) / 1e6; };
    return seconds(usage.ru_utime) + seconds(usage.ru_stime);
#endif
}

// CPU time of each live thread of this process so far, as {id, seconds}. Empty where
// threads cannot be listed. Ids are the OS thread ids (mach thread id, Linux tid,
// Windows thread id), stable for a thread's life.
std::vector<std::pair<uint64_t, double>> threadCpuSeconds() {
    std::vector<std::pair<uint64_t, double>> result;
#if defined(__APPLE__)
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t count = 0;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) return result;
    for (mach_msg_type_number_t i = 0; i < count; ++i) {
        thread_basic_info_data_t basic{};
        mach_msg_type_number_t basicCount = THREAD_BASIC_INFO_COUNT;
        thread_identifier_info_data_t ident{};
        mach_msg_type_number_t identCount = THREAD_IDENTIFIER_INFO_COUNT;
        if (thread_info(threads[i], THREAD_BASIC_INFO, reinterpret_cast<thread_info_t>(&basic), &basicCount) == KERN_SUCCESS &&
            thread_info(threads[i], THREAD_IDENTIFIER_INFO, reinterpret_cast<thread_info_t>(&ident), &identCount) == KERN_SUCCESS) {
            const auto seconds = [](const time_value_t& t) { return double(t.seconds) + double(t.microseconds) / 1e6; };
            result.emplace_back(ident.thread_id, seconds(basic.user_time) + seconds(basic.system_time));
        }
        mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(thread_act_t));
#elif defined(_WIN32)
    // Capture only this process: Toolhelp snapshots every thread on the machine.
    struct Snapshot {
        HANDLE process = GetCurrentProcess();
        HPSS snapshot = nullptr;
        HPSSWALK walk = nullptr;
        ~Snapshot() {
            if (walk) PssWalkMarkerFree(walk);
            if (snapshot) PssFreeSnapshot(process, snapshot);
        }
    } captured;
    if (PssCaptureSnapshot(captured.process, PSS_CAPTURE_THREADS, 0, &captured.snapshot) != ERROR_SUCCESS)
        return result;
    if (PssWalkMarkerCreate(nullptr, &captured.walk) != ERROR_SUCCESS) return result;
    const auto ticks = [](const FILETIME& t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
    PSS_THREAD_ENTRY entry{};
    DWORD status;
    while ((status = PssWalkSnapshot(captured.snapshot, PSS_WALK_THREADS, captured.walk, &entry, sizeof(entry))) == ERROR_SUCCESS) {
        if (entry.Flags & PSS_THREAD_FLAGS_TERMINATED) continue;
        result.emplace_back(entry.ThreadId, double(ticks(entry.KernelTime) + ticks(entry.UserTime)) / 1e7);
    }
    if (status != ERROR_NO_MORE_ITEMS) result.clear();
#elif !defined(__EMSCRIPTEN__)
    const long ticksPerSecond = sysconf(_SC_CLK_TCK);
    DIR* dir = opendir("/proc/self/task");
    if (!dir || ticksPerSecond <= 0) { if (dir) closedir(dir); return result; }
    while (const dirent* item = readdir(dir)) {
        char* end = nullptr;
        const unsigned long long tid = std::strtoull(item->d_name, &end, 10);
        if (end == item->d_name || *end) continue;
        std::ifstream stat(std::string("/proc/self/task/") + item->d_name + "/stat");
        std::string line;
        if (!std::getline(stat, line)) continue;
        // Fields after the ")" that closes the name: state is field 3, utime 14, stime 15.
        const auto close = line.rfind(')');
        if (close == std::string::npos) continue;
        std::istringstream fields(line.substr(close + 2));
        std::string field;
        unsigned long long utime = 0, stime = 0;
        bool ok = true;
        for (int index = 3; index <= 15 && ok; ++index) {
            ok = static_cast<bool>(fields >> field);
            if (ok && index == 14) utime = std::strtoull(field.c_str(), nullptr, 10);
            if (ok && index == 15) stime = std::strtoull(field.c_str(), nullptr, 10);
        }
        if (ok) result.emplace_back(tid, double(utime + stime) / double(ticksPerSecond));
    }
    closedir(dir);
#endif
    return result;
}

} // namespace trussc::mcp::internal

namespace trussc::mcp {

void status(const std::string& name, std::function<double()> getter) {
    internal::addStatusEntry({name, [getter]() { return json(getter()); }, false});
}

void status(const std::string& name, std::function<std::string()> getter) {
    internal::addStatusEntry({name, [getter]() { return json(getter()); }, false});
}

void statusGraph(const std::string& name, std::function<double()> getter) {
    internal::addStatusEntry({name, [getter]() { return json(getter()); }, true});
}

void statusImage(const std::string& name, std::function<trussc::Pixels()> getter) {
    if (internal::refuseRetiringRegistration("status image", name)) return;
    getter = ::trussc::internal::appOwnedCallback(std::move(getter));
    auto& reg = internal::statusImageRegistry();
    const void* owner = mcp::internal::registrationOwner();
    for (auto& e : reg) {
        if (e.name == name) { e.getter = getter; e.owner = owner; return; }
    }
    reg.push_back({name, getter, owner});
}

void alert(const std::string& msg) {
    trussc::logWarning("alert") << msg;
    std::lock_guard<std::mutex> lock(internal::alertMutex());
    auto& q = internal::alertQueue();
    q.push_back(json{{"at", trussc::getTimestampString("%Y-%m-%dT%H:%M:%S")},
                     {"text", msg}});
    if (q.size() > 100) q.pop_front();
}

// v0.7 rule kept until removal in v1.0.0: the alias grants but does not open the server.
void registerInspectionTools() { internal::grantToolLevelWithoutOpening(ToolLevel::ReadOnly); }

} // namespace trussc::mcp

namespace trussc::mcp::internal {

// A whole input call targets one explicit Window, including both halves of a click.
struct InputTarget {
    static trussc::Window& targetWindow(const json& args) {
        const auto windows = trussc::internal::openWindows();
        json ids = json::array();
        trussc::Window* target = nullptr;
        uint64_t id = 0;
        if (args.contains("window")) {
            const auto& value = args.at("window");
            if (!value.is_number_integer() || value < 1 || value > UINT32_MAX)
                throw InputArgumentError("window must be a positive Window ID");
            id = value.get<uint64_t>();
        }
        for (auto* window : windows) {
            auto candidate = trussc::internal::WindowRequestAccess::creationId(*window);
            ids.push_back(candidate);
            if (candidate == id || (!args.contains("window") && windows.size() == 1)) target = window;
        }
        if (!target) throw InputArgumentError((args.contains("window") ?
            "no Window " + std::to_string(id) : "Specify a Window ID") + "; available IDs: " + ids.dump());
        return *target;
    }
    trussc::Window& window;
    std::optional<trussc::internal::WindowEntryScope> entry;
    sapp_tc_window_metadata snapshot{};
    trussc::internal::WindowContext& ctx = trussc::internal::WindowRequestAccess::context(window);
    explicit InputTarget(const json& args) : window(targetWindow(args)) {
        if (!window.isOpen()) throw InputArgumentError("target window is not available for input");
        const auto& b = trussc::internal::WindowRequestAccess::binding(window);
        snapshot = b.metadata;
        if (b.operations && b.operations->readMetadata && !b.operations->readMetadata(b.handle, b.user, snapshot))
            throw InputArgumentError("target window is not available for input");
    }
    void begin() {
        if (!entry) {
            entry.emplace(window, false, false, false);
            if (!*entry) throw InputArgumentError("target window is not available for input");
        }
        const auto& b = trussc::internal::WindowRequestAccess::binding(window);
        if (b.operations && b.operations->readMetadata && !b.operations->readMetadata(b.handle, b.user, snapshot))
            throw InputArgumentError("target window is not available for input");
    }
    uint32_t modifiers(int key = -1, bool down = false) const {
        const auto held = [&](int code) { return code == key ? down : ctx.keysPressed.contains(code); };
        uint32_t result = 0;
        if (held(SAPP_KEYCODE_LEFT_SHIFT) || held(SAPP_KEYCODE_RIGHT_SHIFT)) result |= SAPP_MODIFIER_SHIFT;
        if (held(SAPP_KEYCODE_LEFT_CONTROL) || held(SAPP_KEYCODE_RIGHT_CONTROL)) result |= SAPP_MODIFIER_CTRL;
        if (held(SAPP_KEYCODE_LEFT_ALT) || held(SAPP_KEYCODE_RIGHT_ALT)) result |= SAPP_MODIFIER_ALT;
        if (held(SAPP_KEYCODE_LEFT_SUPER) || held(SAPP_KEYCODE_RIGHT_SUPER)) result |= SAPP_MODIFIER_SUPER;
        if (ctx.pressedMouseButtons & 1) result |= SAPP_MODIFIER_LMB;
        if (ctx.pressedMouseButtons & 2) result |= SAPP_MODIFIER_RMB;
        if (ctx.pressedMouseButtons & 4) result |= SAPP_MODIFIER_MMB;
        return result;
    }
    sapp_event pointer(sapp_event_type type, float x, float y, int button = -1) {
        // Validate the original transform before entry can call App code, then
        // rebuild from the current native revision after pending requests.
        buildPointer(type, x, y, button);
        begin();
        return buildPointer(type, x, y, button);
    }
    sapp_event buildPointer(sapp_event_type type, float x, float y, int button) const {
        sapp_event event{}; event.type = type; event.modifiers = modifiers();
        event.mouse_button = button >= 0 ? static_cast<sapp_mousebutton>(button) : SAPP_MOUSEBUTTON_INVALID;
        if (type == SAPP_EVENTTYPE_MOUSE_DOWN && button >= 0) event.modifiers |= SAPP_MODIFIER_LMB << button;
        if (type == SAPP_EVENTTYPE_MOUSE_UP && button >= 0) event.modifiers &= ~(SAPP_MODIFIER_LMB << button);
        const double dpi = snapshot.dpi_scale > 0 ? snapshot.dpi_scale : ctx.dpiScale;
        const double factor = trussc::internal::pixelPerfectMode() ? 1 : dpi;
        const double nx = double(x) * factor, ny = double(y) * factor;
        const double basis = trussc::internal::pixelPerfectMode() ? dpi : 1;
        const double dx = ctx.pointerValid ? double(x) - double(ctx.pointerLogicalX) * basis : 0;
        const double dy = ctx.pointerValid ? double(y) - double(ctx.pointerLogicalY) * basis : 0;
        // Bound (abi): transformed positions and differences must fit finite float event fields; reject before injection.
        for (double value : {nx, ny, dx, dy, dx * factor, dy * factor})
            if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
                throw InputArgumentError("transformed pointer position or delta is out of range");
        event.mouse_x = float(nx); event.mouse_y = float(ny);
        event.mouse_dx = float(dx * factor); event.mouse_dy = float(dy * factor);
        return event;
    }
    void send(sapp_event event, const void* pressOwner = nullptr, bool heldButtonSnapshot = false) {
        begin();
        struct PressOwnerScope {
            trussc::internal::WindowContext& ctx;
            const void* previous;
            ~PressOwnerScope() { ctx.pendingMousePressOwner = previous; }
        } ownerScope{ctx, ctx.pendingMousePressOwner};
        ctx.pendingMousePressOwner = pressOwner;
        const bool delivered = trussc::internal::injectWindowEvent(window, &event, heldButtonSnapshot, "mcp");
        if (!delivered) throw InputArgumentError("target window rejected input");
    }
    void key(int key, bool down) {
        sapp_event event{};
        event.type = down ? SAPP_EVENTTYPE_KEY_DOWN : SAPP_EVENTTYPE_KEY_UP;
        event.key_code = static_cast<sapp_keycode>(key); event.modifiers = modifiers(key, down);
        send(event);
    }
};

json heldKeysJson(const ::trussc::internal::WindowContext& ctx) {
    std::vector<int> held(ctx.keysPressed.begin(), ctx.keysPressed.end());
    std::sort(held.begin(), held.end());
    return json(held);
}

} // namespace trussc::mcp::internal

namespace trussc::mcp {

// v0.7 rule kept until removal in v1.0.0: the aliases grant but do not open the server.
void registerControlTools() { internal::grantToolLevelWithoutOpening(ToolLevel::Control); }

void registerDebuggerTools() { internal::grantToolLevelWithoutOpening(ToolLevel::Control); }

} // namespace trussc::mcp

namespace trussc {
namespace mcp {

namespace internal {

namespace {
void addHealthDiskSpace(json& health) {
#ifndef __EMSCRIPTEN__
    // The data folder may not exist yet; use its nearest existing parent's volume.
    std::error_code ec;
    std::filesystem::path path = trussc::getDataPath("");
    while (path.has_relative_path() && !std::filesystem::exists(path, ec)) path = path.parent_path();
    const auto space = std::filesystem::space(path, ec);
    if (!ec) {
        health["diskFreeBytes"] = space.available;
        health["diskTotalBytes"] = space.capacity;
    }
#else
    (void)health;
#endif
}
} // namespace

void registerStandardTools(Server& server) {
    // Use the public registration path; select the matching guidance at initialize.
    for (auto level : {ToolLevel::ReadOnly, ToolLevel::Control}) {
        std::string text =
            "TrussC app (C++ creative-coding framework, openFrameworks-like, namespace tc). Tool results are JSON text or image content; failures carry isError and a message.\n"
            "Look: tc_get_screenshot returns the next rendered frame as an image (use width=512, format \"jpg\" while iterating). tc_save_screenshot only writes a file. tc_get_node_tree shows the live scene: the default depth is 2; drill in by id. tc_get_logs shows errors the screen can't (shader compile errors, missing files).\n";
        if (level == ToolLevel::Control) {
            text += "Act: tc_mouse_*, tc_key_* and tc_type_text inject real input events; tc_set_node_members changes a node's live values without a rebuild (not saved to source). After each action take tc_get_screenshot again; it captures the next rendered frame.\n";
        }
        text += "Units: input coordinates and tc_list_windows width/height use app window units, origin top-left (points by default, pixels in pixel-perfect mode); rotation in radians (rotationDeg in degrees); colors RGBA 0-1.\n"
                "Nothing here edits source code. If a trussc_search tool is available, use it for TrussC API questions instead of guessing from openFrameworks.";
        addInstructions(text);
        instructionSections().back().standardLevel = level;
    }

    // Resolve the optional positive Window ID. Omission requires one open
    // Window. Returns its WindowContext, or null on an invalid ID or a hidden
    // window (error filled in).
    // Resolved when the request is handled; the capture itself then runs in
    // that window's own tick (deferral target), see drainPendingScreenshots().
    auto resolveWindowCtx = [](int64_t windowIdx, json& err, bool omitted = false, bool requireVisible = true) -> trussc::internal::WindowContext* {
        auto wins = trussc::internal::openWindows();
        json ids = json::array();
        trussc::Window* win = nullptr;
        for (auto* candidate : wins) {
            const auto id = trussc::internal::WindowRequestAccess::creationId(*candidate);
            ids.push_back(id);
            if (windowIdx > 0 && id == static_cast<uint64_t>(windowIdx)) win = candidate;
        }
        if (omitted && wins.size() == 1) win = wins.front();
        if (!win) {
            err = json{{"status", "error"}, {"message", "Specify a positive window ID from tc_list_windows; omission requires exactly one open window"}, {"windows", ids}};
            return nullptr;
        }
        // The OS reports the window hidden, and a hidden Window
        // runs no tick, so a capture deferred to it could only time out after
        // kTargetedDeferralTimeout (#347). Only this direct signal fails fast;
        // a window that turns hidden later still gets the timeout.
        if (requireVisible && win->isOccluded()) {
            err = json{{"status", "error"},
                       {"message", "window " + std::to_string(trussc::internal::WindowRequestAccess::creationId(*win)) +
                                   " is not visible (the OS reports it hidden: minimized, "
                                   "covered, on another Space, or the screen locked or "
                                   "off), so it renders no frames: make it visible and "
                                   "retry"}};
            return nullptr;
        }
        return &trussc::internal::WindowRequestAccess::context(*win);
    };


    Tool screenshot;
    screenshot.name = "tc_get_screenshot";
    screenshot.description = "Returns the image to you as PNG/JPEG. Defaults to full-resolution PNG; pass width for a downscaled monitoring thumbnail (aspect preserved, never upscales) and format 'jpg' for small payloads. GPU downscale and asynchronous readback share one capture per window/frame; replies can arrive one or more frames later. A capture can still delay the frame that follows it on slow machines. A Window is captured only while visible: one tc_list_windows reports occluded fails at once, and one that renders no frame within 5 s fails then. Optional crop appends an unscaled region and its pixel metadata from the same rendered frame; cropQuality overrides JPEG quality for that region only.";
    screenshot.level = ToolLevel::ReadOnly;
    screenshot.args = {
        {"format", "string", "'png' (default, lossless) or 'jpg'", false},
        {"width", "integer", "Target width in pixels, aspect preserved (clamped 16-4096; never upscales; omit = full resolution)", false},
        {"quality", "integer", "JPEG quality 1-100 (default 75; ignored for png)", false},
        {"cropQuality", "integer", "Crop JPEG quality 1-100 (clamped; defaults to quality; ignored for png)", false},
        {"window", "integer", "Positive window ID from tc_list_windows; omit only with exactly one open window; target must be visible", false},
        {"crop", "array", "Optional [x,y,w,h] in window points, top-left origin. Four finite numbers; w,h > 0. Clipped to the window (empty is an error). Appends a full-resolution crop image and pixel metadata from the same frame; width scales only the whole image, format applies to both; cropQuality overrides quality for the crop only.", false, {{"type", "number"}}}
    };
    screenshot.handler = [resolveWindowCtx](const json& args) -> json {
            std::string format = "png";
            if (args.contains("format") && args.at("format").is_string()) {
                format = args.at("format").get<std::string>();
                if (format != "png" && format != "jpg" && format != "jpeg") {
                    return json{{"status", "error"},
                                {"message", "format must be 'png' or 'jpg'"}};
                }
                if (format == "jpeg") format = "jpg";
            }
            int reqWidth = 0;  // 0 = full resolution
            int quality  = 75;
            if (args.contains("width") && args.at("width").is_number())
                reqWidth = std::clamp(args.at("width").get<int>(), 16, 4096);
            if (args.contains("quality") && args.at("quality").is_number())
                quality = std::clamp(args.at("quality").get<int>(), 1, 100);
            int cropQuality = quality;
            if (args.contains("cropQuality") && args.at("cropQuality").is_number())
                cropQuality = std::clamp(args.at("cropQuality").get<int>(), 1, 100);
            const int64_t windowIdx = args.value("window", int64_t(0));

            std::optional<std::array<double, 4>> crop;
            if (args.contains("crop")) {
                const auto& value = args.at("crop");
                if (!value.is_array() || value.size() != 4)
                    return json{{"status", "error"}, {"message", "crop must be [x,y,w,h]: four finite numbers with w,h > 0"}};
                crop.emplace();
                for (size_t i = 0; i < 4; ++i) {
                    if (!value[i].is_number() || !std::isfinite((*crop)[i] = value[i].get<double>()))
                        return json{{"status", "error"}, {"message", "crop must contain four finite numbers"}};
                }
                if ((*crop)[2] <= 0 || (*crop)[3] <= 0)
                    return json{{"status", "error"}, {"message", "crop width and height must be greater than zero"}};
            }

            json err;
            auto* ctx = resolveWindowCtx(windowIdx, err, !args.contains("window"));
            if (!ctx) return err;

            const float dpiScale = ctx->dpiScale;
            auto request = trussc::internal::queueWindowCapture(*ctx, reqWidth, acquireScreenshotCredit());
            request->crop = crop;
            mcp::deferToolResultTwoStage([request, format, reqWidth, quality, cropQuality, dpiScale]() -> std::function<json()> {
                return [request, format, reqWidth, quality, cropQuality, dpiScale]() -> json {
                    if (request->cropEmpty)
                        return json{{"status", "error"}, {"message", "crop does not intersect the window"}};
                    if (!request->image) {
                        return json{{"status", "error"}, {"message", "Failed to grab screen (window hidden, closed, reloaded or device unavailable)"}};
                    }
                    auto& image = *request->image;
                    trussc::internal::prepareWindowCapture(image);
                    auto result = internal::pixelsToImageJson(*image.pixels, format, reqWidth, quality);
                    result["dpiScale"] = request->crop ? request->dpiScale : dpiScale;
                    result["sourceWidth"] = request->sourceWidth;
                    result["sourceHeight"] = request->sourceHeight;
                    auto content = internal::imageContentResult(std::move(result));
                    if (!request->crop || !content.is_array()) return content;
                    auto& cropped = *request->cropped.image;
                    trussc::internal::prepareWindowCapture(cropped);
                    auto cropResult = internal::pixelsToImageJson(*cropped.pixels, format, 0, cropQuality);
                    cropResult["x"] = request->cropped.region.x;
                    cropResult["y"] = request->cropped.region.y;
                    cropResult["sourceWidth"] = request->sourceWidth;
                    cropResult["sourceHeight"] = request->sourceHeight;
                    cropResult["dpiScale"] = request->dpiScale;
                    auto cropContent = internal::imageContentResult(std::move(cropResult));
                    if (!cropContent.is_array()) return cropContent;
                    for (auto& block : cropContent) content.push_back(std::move(block));
                    return content;
                };
            }, ctx);
            mcp::internal::deferralState().ready = [request] { return request->done; };
            return json(nullptr);  // ignored — deferred result is sent instead
    };
    server.registerTool(screenshot);

    coreTool(server, "tc_get_node_tree", "Live node tree: per node {type, name, id, members, derived, mods, children}. depth limits child levels (0 = node only, omitted = 2, -1 = unlimited); childCount counts omitted children. Drill in with a node id. includeClasses adds exact live dynamic-type counts and recursive direct bases for the entire selected subtree, independent of depth; inheritanceAvailable=false means unavailable.")
        .level(ToolLevel::ReadOnly)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<int>("id", "Subtree root instance id (omit for the whole tree)", false)
        .arg<int>("depth", "Max child depth (default 2, -1 = unlimited, 0 = the node only)", false)
        .arg<bool>("includeClasses", "Include observed classes for all descendants (default false)", false)
        .bind([](const json& args) -> json {
            if (args.contains("includeClasses") && !args.at("includeClasses").is_boolean())
                return json{{"status", "error"}, {"message", "includeClasses must be a boolean"}};
            auto& window = internal::InputTarget::targetWindow(args);
            auto rootOwner = trussc::internal::WindowRequestAccess::context(window).rootNode.lock();
            Node* root = rootOwner.get();
            if (!root) {
                return json{{"status", "error"}, {"message", "App is not running"}};
            }
            if (args.contains("id") && !args.at("id").is_null()) {
                uint64_t id = args.at("id").get<uint64_t>();
                root = root->findByInstanceId(id);
                if (!root) {
                    return json{{"status", "error"}, {"message", "No node with id " + std::to_string(id)}};
                }
            }
            int depth = 2;
            if (args.contains("depth") && args.at("depth").is_number()) {
                depth = args.at("depth").get<int>();
            }
            json result{{"status", "ok"}, {"tree", nodeToJson(*root, depth, true)}};
            if (args.value("includeClasses", false)) {
                result["classes"] = json::array();
                for (const auto& row : getObservedClasses(*root))
                    result["classes"].push_back({{"type", row.type}, {"instances", row.instances},
                        {"bases", row.bases}, {"inheritanceAvailable", row.inheritanceAvailable}});
            }
            return result;
        });

    coreTool(server, "tc_get_profile", "Main-thread sampling profile (macOS or Linux desktop arm64/x86-64, Windows x64). Control grant required for every action. Returns top functions (self, then total descending), nodes and classes (samples descending).")
        .level(ToolLevel::Control)
        .arg<std::string>("action", "read (default), start, stop, or reset", false)
        .arg<double>("seconds", "Trailing snapshot seconds (default 0: retained window)", false)
        .arg<std::string>("thread", "Read/stop only: decimal profiler thread ID (omitted: main)", false)
        .arg<double>("sampleHz", "Start only: rate (default 1000, positive, max 1000 Hz)", false)
        .arg<double>("windowSeconds", "Start only: retention (default 60, positive, max 3600 seconds)", false)
        .arg<int>("topN", "Rows per list (default 20, range 1-1000)", false)
        .arg<bool>("tree", "Read/stop only: include callTree (default false)", false)
        .arg<bool>("lifecycle", "Read/stop only: include compact lifecycleClasses phase counts (default false)", false)
        .arg<int>("treeMinSamples", "Read/stop only: fold smaller siblings (default 2, minimum 1)", false)
        .bind([](const json& args) -> json {
            const bool supported = isProfilingSupported();
            auto error = [=](const std::string& message) -> json {
                return json{{"status", "error"}, {"message", message}, {"supported", supported}, {"running", isProfiling()}};
            };
            if (!args.is_object()) return error("Expected an object");
            for (auto it = args.begin(); it != args.end(); ++it)
                if (it.key() != "action" && it.key() != "seconds" && it.key() != "sampleHz" &&
                    it.key() != "windowSeconds" && it.key() != "topN" &&
                    it.key() != "tree" && it.key() != "lifecycle" && it.key() != "treeMinSamples" && it.key() != "thread") return error("Unknown field: " + it.key());
            if (args.contains("action") && !args["action"].is_string()) return error("action must be a string");
            const std::string action = args.value("action", "read");
            if (action != "read" && action != "start" && action != "stop" && action != "reset") return error("Unknown action");
            if (action != "start" && (args.contains("sampleHz") || args.contains("windowSeconds")))
                return error("sampleHz and windowSeconds apply only to start");
            if (action != "read" && action != "stop" && (args.contains("tree") || args.contains("treeMinSamples")))
                return error("tree and treeMinSamples apply only to read and stop");
            if (args.contains("lifecycle") && action != "read" && action != "stop")
                return error("lifecycle applies only to read and stop");
            if (args.contains("lifecycle") && !args["lifecycle"].is_boolean()) return error("lifecycle must be a boolean");
            const bool lifecycle = args.value("lifecycle", false);
            uint64_t thread = 0;
            if (args.contains("thread")) {
                if (action != "read" && action != "stop") return error("thread applies only to read and stop");
                if (!args["thread"].is_string()) return error("thread must be a decimal string");
                const auto& text = args["thread"].get_ref<const std::string&>();
                const auto parsed = std::from_chars(text.data(), text.data() + text.size(), thread);
                if (text.empty() || parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size() || !thread)
                    return error("thread must be a positive decimal profiler ID");
            }
            if (args.contains("tree") && !args["tree"].is_boolean()) return error("tree must be a boolean");
            if (args.contains("treeMinSamples") &&
                (!args["treeMinSamples"].is_number_integer() || args["treeMinSamples"] < 1))
                return error("treeMinSamples must be an integer at least 1");
            for (const char* key : {"seconds", "sampleHz", "windowSeconds"}) {
                if (!args.contains(key)) continue;
                if (!args[key].is_number()) return error(std::string(key) + " must be a number");
                const double value = args[key].get<double>();
                if (!std::isfinite(value) || (std::string(key) == "seconds" ? value < 0 : value <= 0))
                    return error(std::string(key) + " is outside its valid range");
                if (std::string(key) != "seconds" && value > (std::string(key) == "sampleHz" ? 1000 : 3600))
                    return error(std::string(key) + " exceeds the MCP budget");
            }
            if (args.contains("topN") && (!args["topN"].is_number_integer() || args["topN"] < 1 || args["topN"] > 1000))
                return error("topN must be an integer from 1 to 1000");
            const int top = args.value("topN", 20);
#if TC_PROFILER
            if (!supported) return error("Profiling is supported only on macOS or Linux desktop (arm64/x86-64) and Windows x64");
            if (action == "start" && !startProfiling(args.value("sampleHz", 1000.0), args.value("windowSeconds", 60.0)))
                return error("Could not start profiling; check rate and clock interval");
            try { trussc::internal::validateProfileThread(thread); }
            catch (const std::invalid_argument& e) { return error(e.what()); }
            if (action == "stop") stopProfiling();
            if (action == "reset") resetProfiling();
            if (action == "read" || action == "stop") {
                // Resolving a target may fail in headless/unowned multiwindow use.
                // Preserve the synchronous tool path there, including direct tests.
                const void* target = nullptr;
                try { target = mcp::internal::resolveDeferredTarget(nullptr); }
                catch (const std::runtime_error&) {}
                if (target) {
                    const auto& ctx = *static_cast<const trussc::internal::WindowContext*>(target);
                    // A known non-presenting Window cannot reach afterFrame.
                    if ((ctx.hostWindow->isOccluded() && !ctx.drawWhileHidden) ||
                        ctx.lifecycleSuspended || ctx.fbWidth <= 0 || ctx.fbHeight <= 0) target = nullptr;
                }
                if (target) {
                    mcp::deferToolResultTwoStage([seconds = args.value("seconds", 0.0), top,
                        tree = args.value("tree", false), min = args.value("treeMinSamples", uint64_t{2}), supported, thread, lifecycle] {
                        auto snapshot = trussc::internal::snapshotProfile(seconds, thread, lifecycle);
                        return [snapshot = std::move(snapshot), top, tree, min, supported] {
                            return trussc::internal::profileSnapshotToJson(snapshot, supported, top, tree, min);
                        };
                    }, target);
                    return nullptr;
                }
            }
            return trussc::internal::readProfileToJson(args.value("seconds", 0.0), supported, top,
                args.value("tree", false), args.value("treeMinSamples", uint64_t{2}), thread, lifecycle);
#else
            (void)top; (void)thread; (void)lifecycle;
            return error("Profiler is not available in this build; build with RelWithDebInfo (or Debug)");
#endif
        });

    coreTool(server, "tc_get_logs", "Recent app log lines (newest last). Filter by level/module/contains, add grep-like context, page with since. Shader compile errors and missing files show up here.")
        .level(ToolLevel::ReadOnly)
        .arg<std::string>("level", "Minimum level: error, warning, notice (default), or verbose", false)
        .arg<std::string>("module", "Exact module name", false)
        .arg<std::string>("contains", "Case-insensitive substring of module + message (no regex)", false)
        .arg<int>("context", "Lines before and after each match, ignoring filters (default 0, max 20)", false)
        .arg<int>("last", "Newest matching lines (default 50, max 500)", false)
        .arg<uint64_t>("since", "Only entries with seq greater than this value", false)
        .bind([](const json& args) -> json { return internal::recentLogs(args); });

    coreTool(server, "tc_list_windows", "List open windows with positive IDs (use id as the window argument). Width/height are logical window units (points) in all modes, including pixel-perfect mode. Position x/y are null when unavailable (Web, iOS, Android, headless or a binding without a position query). Each window has 'occluded': true while the OS reports it hidden (minimized, covered, on another Space, or the screen locked or off); it then renders no frames and cannot be captured.")
        .level(ToolLevel::ReadOnly)
        .bind(std::function<json()>([]() -> json {
            json arr = json::array();
            for (auto* w : trussc::internal::openWindows()) {
                const auto position = windowToolPosition(*w);
                arr.push_back(json{{"id", trussc::internal::WindowRequestAccess::creationId(*w)},
                                   {"title", w->getTitle()},
                                   {"x", position ? json(position->x) : json(nullptr)},
                                   {"y", position ? json(position->y) : json(nullptr)},
                                   {"fullscreen", w->isFullscreen()},
                                   {"width", w->getWidth()}, {"height", w->getHeight()},
                                   {"dpiScale", trussc::internal::WindowRequestAccess::context(*w).dpiScale},
                                   {"occluded", w->isOccluded()}});
            }
            return json{{"windows", arr}};
        }));

    coreTool(server, "tc_set_window", "Move, resize or change fullscreen on a Window. Returns observed logical size (points in all modes, including pixel-perfect mode), OS screen position and fullscreen after three target frames or 250 ms from when the app's main loop handles the request, including any WM clamping. A blocked main loop can delay handling and the reply beyond that bound. Position x/y in applied are null when unavailable (Web, iOS, Android, headless or a binding without a position query). On Windows 10/11, x/y refer to the frame rect including the invisible resize border (about 7-8 px at 100%), so the visible left edge starts a few pixels right of x. Unsupported fields have individual reasons. Geometry is ignored during fullscreen transitions; leave fullscreen and call again once windowed.")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<int>("x", "Decorated frame left where the WM exposes frame extents, otherwise client origin; OS screen coordinates (physical pixels on Windows, points on macOS, pixels on X11); integer value -32768..32767", false)
        .arg<int>("y", "Decorated frame top where the WM exposes frame extents, otherwise client origin; OS screen coordinates (physical pixels on Windows, points on macOS, pixels on X11); integer value -32768..32767", false)
        .arg<int>("width", "Width in logical window units (points) in all modes, including pixel-perfect mode; 1..32767", false)
        .arg<int>("height", "Height in logical window units (points) in all modes, including pixel-perfect mode; 1..32767", false)
        .arg<bool>("fullscreen", "Requested fullscreen state", false)
        .bind([](const json& a) -> json {
            // Validate the entire external request before applying any field.
            for (const char* field : {"x", "y", "width", "height"}) {
                if (!a.contains(field)) continue;
                // Bound (native window extents): positions fit signed 16-bit
                // coordinates; logical sizes stay within 1..32767 on every platform.
                inputInteger(a, field, (field[0] == 'x' || field[0] == 'y') ? -32768 : 1, 32767);
            }
            if (a.contains("fullscreen") && !a["fullscreen"].is_boolean())
                throw InputArgumentError("fullscreen must be a boolean");
            auto& w = InputTarget::targetWindow(a);
            // A synchronous native resize callback can close this Window.
            const auto keepAlive = trussc::internal::WindowRequestAccess::retainHostOwner(w);
            const auto id = trussc::internal::WindowRequestAccess::creationId(w);
            const auto& binding = trussc::internal::WindowRequestAccess::binding(w);
            const auto* ops = binding.operations;
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__EMSCRIPTEN__)
            // Bound (X11 protocol): the current Linux backend accepts INT16
            // positions and CARD16 pixel extents (including the DPI conversion).
            for (const char* field : {"x", "y"})
                if (a.contains(field)) inputInteger(a, field, INT16_MIN, INT16_MAX);
            const auto scale = trussc::internal::WindowRequestAccess::context(w).dpiScale;
            for (const char* field : {"width", "height"}) {
                if (!a.contains(field)) continue;
                const double pixels = std::trunc(float(a[field].get<int>()) * scale);
                if (!std::isfinite(pixels) || pixels < 1 || pixels > UINT16_MAX)
                    throw InputArgumentError(std::string(field) + " exceeds X11 pixel extent range");
            }
#endif
            json unsupported = json::object();
            const char* geometryReason = trussc::internal::windowGeometryIgnoredReason(trussc::internal::WindowRequestAccess::fullscreenPhase(w));
            for (const char* field : {"x", "y", "width", "height", "fullscreen"}) {
                if (!a.contains(field)) continue;
                const bool position = field[0] == 'x' || field[0] == 'y';
                const bool full = field[0] == 'f';
                const char* reason = nullptr;
                if constexpr (Platform::isIOS() || Platform::isAndroid()) {
                    reason = "The mobile window fills the screen; move, resize and fullscreen changes are unavailable";
                } else if constexpr (Platform::isWeb()) {
                    if (!full) reason = "The browser owns window position and canvas page layout";
                    else if (a[field].get<bool>())
                        reason = "Entering browser fullscreen requires a user gesture; MCP cannot supply one";
                } else if (headless::isActive()) {
                    reason = "Headless mode has no movable or resizable desktop window";
                } else if (!ops && trussc::internal::supportsSecondaryWindows()) {
                    reason = "The window has no native control backend";
                } else if (ops && (full ? !ops->setFullscreen : position ? (!ops->setPosition || !ops->position) : !ops->setSize)) {
                    reason = "The window backend does not support this field";
                }
                // The shared log suffix starts with a separator after the API name.
                if (!reason && !full && geometryReason) reason = geometryReason + 1;
                if (reason) unsupported[field] = reason;
            }
            {
                // Apply geometry first, so a combined enter-fullscreen call can
                // set its windowed restore geometry with the existing APIs.
                if ((a.contains("x") && !unsupported.contains("x")) ||
                    (a.contains("y") && !unsupported.contains("y"))) {
                    const auto position = w.getPos();
                    // Same dispatch as setWindowPos(), explicitly addressed:
                    // global APIs select the App owner, not a WindowEntryScope.
                    trussc::internal::WindowRequestAccess::setPosition(w, a.value("x", position.x),
                        a.value("y", position.y), trussc::internal::WindowGeometryCall::GlobalPosition);
                }
                if ((a.contains("width") && !unsupported.contains("width")) ||
                    (a.contains("height") && !unsupported.contains("height")))
                    // Same logical-size dispatch as setWindowSizeLogical().
                    trussc::internal::WindowRequestAccess::setSize(w, a.value("width", w.getWidth()),
                        a.value("height", w.getHeight()), trussc::internal::WindowGeometryCall::GlobalLogicalSize);
                if (a.contains("fullscreen") && !unsupported.contains("fullscreen"))
                    w.setFullscreen(a["fullscreen"].get<bool>());
            }
            mcp::deferToolResultUntilAfterFrame([id, unsupported]() -> json {
                // Do not retain a Window pointer across the wait: it may close.
                for (auto* target : trussc::internal::openWindows()) {
                    if (trussc::internal::WindowRequestAccess::creationId(*target) != id) continue;
                    if (!trussc::internal::refreshWindowMetadata(*target))
                        return json{{"status", "error"}, {"message", "window backend is no longer available"}};
                    const auto position = windowToolPosition(*target);
                    const auto size = windowToolReplySize(*target);
                    json result{{"status", "ok"}, {"window", id},
                        {"applied", {{"x", position ? json(position->x) : json(nullptr)},
                                     {"y", position ? json(position->y) : json(nullptr)},
                                     {"width", size.x}, {"height", size.y},
                                     {"fullscreen", target->isFullscreen()}}}};
                    if (!unsupported.empty()) result["unsupported"] = unsupported;
                    return result;
                }
                return json{{"status", "error"}, {"message", "window closed before its state could be observed"}};
            }, &trussc::internal::WindowRequestAccess::context(w));
            deferralState().observeWindow = true;
            return nullptr;
        });

    // --- Mouse Tools ---

    coreTool(server, "tc_mouse_move", "Move mouse cursor (with a button held, emits a drag). x,y are window points, origin top-left; the same space as tc_list_windows width/height (full-resolution screenshot pixels / dpiScale; pixel-perfect mode uses pixels).")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<float>("x", "X coordinate")
        .arg<float>("y", "Y coordinate")
        .arg<int>("button", "Button held during the move (0:left, 1:right, 2:middle; omit or -1 for a plain move)", false)
        .bind([](const json& a) -> json {
            // json bind, not the typed one — the typed bind requires every
            // declared arg, which contradicted "button" being optional.
            float x = internal::inputFloat(a, "x");
            float y = internal::inputFloat(a, "y");
            int button = internal::inputMouseButton(a, true);
            internal::InputTarget target(a);
            auto event = target.pointer(SAPP_EVENTTYPE_MOUSE_MOVE, x, y);
            event.modifiers &= ~(SAPP_MODIFIER_LMB | SAPP_MODIFIER_RMB | SAPP_MODIFIER_MMB);
            if (button >= 0) event.modifiers |= SAPP_MODIFIER_LMB << button;
            target.send(event, nullptr, true);

            return json{{"status", "ok"}, {"window", trussc::internal::WindowRequestAccess::creationId(target.window)}, {"x", x}, {"y", y}, {"button", button}};
        });

    // Split press/release. A drag gesture is press → tc_mouse_move(button) × N →
    // release; tc_mouse_click fires press+release back-to-back, so drag consumers
    // (e.g. EasyCam orbit) never see an open gesture. Anchoring the global
    // mouse position at press keeps the first drag delta sane.
    coreTool(server, "tc_mouse_press", "Press and hold a mouse button (start of a drag; pair with tc_mouse_move + tc_mouse_release). x,y are window points, origin top-left; the same space as tc_list_windows width/height (full-resolution screenshot pixels / dpiScale; pixel-perfect mode uses pixels).")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<float>("x", "X coordinate")
        .arg<float>("y", "Y coordinate")
        .arg<int>("button", "Button (0:left, 1:right, 2:middle)", false)
        .bind([](const json& a) -> json {
            const float x = internal::inputFloat(a, "x"), y = internal::inputFloat(a, "y");
            const int button = internal::inputMouseButton(a);
            internal::InputTarget target(a);
            target.send(target.pointer(SAPP_EVENTTYPE_MOUSE_DOWN, x, y, button));

            return json{{"status", "ok"}, {"window", trussc::internal::WindowRequestAccess::creationId(target.window)}, {"x", x}, {"y", y}, {"button", button}};
        });

    coreTool(server, "tc_mouse_release", "Release a mouse button (end of a drag). x,y are window points, origin top-left; the same space as tc_list_windows width/height (full-resolution screenshot pixels / dpiScale; pixel-perfect mode uses pixels).")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<float>("x", "X coordinate")
        .arg<float>("y", "Y coordinate")
        .arg<int>("button", "Button (0:left, 1:right, 2:middle)", false)
        .bind([](const json& a) -> json {
            const float x = internal::inputFloat(a, "x"), y = internal::inputFloat(a, "y");
            const int button = internal::inputMouseButton(a);
            internal::InputTarget target(a);
            target.send(target.pointer(SAPP_EVENTTYPE_MOUSE_UP, x, y, button));

            return json{{"status", "ok"}, {"window", trussc::internal::WindowRequestAccess::creationId(target.window)}, {"x", x}, {"y", y}, {"button", button}};
        });

    coreTool(server, "tc_mouse_click", "Click mouse button (optionally with modifier keys held). x,y are window points, origin top-left; the same space as tc_list_windows width/height (full-resolution screenshot pixels / dpiScale; pixel-perfect mode uses pixels).")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<float>("x", "X coordinate")
        .arg<float>("y", "Y coordinate")
        .arg<int>("button", "Button (0:left, 1:right, 2:middle)", false)
        .arg<bool>("shift", "Hold Shift", false)
        .arg<bool>("ctrl", "Hold Ctrl", false)
        .arg<bool>("alt", "Hold Alt", false)
        .arg<bool>("super", "Hold Cmd/Super", false)
        .bind([](const json& a) -> json {
            internal::validateInputModifiers(a);
            const float x = internal::inputFloat(a, "x"), y = internal::inputFloat(a, "y");
            const int button = internal::inputMouseButton(a);
            internal::InputTarget target(a);
            auto press = target.pointer(SAPP_EVENTTYPE_MOUSE_DOWN, x, y, button);
            target.begin();
            // Prepare modifier nodes before changing held input. Restoration uses
            // those nodes without allocation and preserves callback changes to other keys.
            constexpr std::array<int, 8> modifierKeys{SAPP_KEYCODE_LEFT_SHIFT, SAPP_KEYCODE_RIGHT_SHIFT,
                SAPP_KEYCODE_LEFT_CONTROL, SAPP_KEYCODE_RIGHT_CONTROL, SAPP_KEYCODE_LEFT_ALT,
                SAPP_KEYCODE_RIGHT_ALT, SAPP_KEYCODE_LEFT_SUPER, SAPP_KEYCODE_RIGHT_SUPER};
            std::unordered_set<int> saved, requested;
            for (int code : modifierKeys) if (target.ctx.keysPressed.contains(code)) saved.insert(code);
            for (auto [name, code] : {std::pair{"shift", SAPP_KEYCODE_LEFT_SHIFT},
                 {"ctrl", SAPP_KEYCODE_LEFT_CONTROL}, {"alt", SAPP_KEYCODE_LEFT_ALT}, {"super", SAPP_KEYCODE_LEFT_SUPER}})
                if (a.value(name, false)) requested.insert(code);
            // Native key codes fit the SDK domain; later callbacks cannot exhaust this capacity.
            target.ctx.keysPressed.reserve(SAPP_MAX_KEYCODES);
            struct RestoreModifiers {
                std::unordered_set<int>& held;
                const std::array<int, 8>& codes;
                std::array<std::unordered_set<int>::node_type, 8> nodes;
                RestoreModifiers(std::unordered_set<int>& held, const std::array<int, 8>& codes,
                                 std::unordered_set<int>& saved) : held(held), codes(codes) {
                    for (size_t i = 0; i < codes.size(); ++i) nodes[i] = saved.extract(codes[i]);
                }
                ~RestoreModifiers() {
                    for (int code : codes) held.erase(code);
                    for (auto& node : nodes) if (node) held.insert(std::move(node));
                }
            } restore{target.ctx.keysPressed, modifierKeys, saved};
            for (int code : modifierKeys) target.ctx.keysPressed.erase(code);
            while (!requested.empty()) target.ctx.keysPressed.insert(requested.extract(requested.begin()));
            constexpr uint32_t keyboardModifiers = SAPP_MODIFIER_SHIFT | SAPP_MODIFIER_CTRL |
                SAPP_MODIFIER_ALT | SAPP_MODIFIER_SUPER;
            const uint32_t clickModifiers = target.modifiers() & keyboardModifiers;
            press.modifiers = (press.modifiers & ~keyboardModifiers) | clickModifiers;
            auto release = target.pointer(SAPP_EVENTTYPE_MOUSE_UP, x, y, button);
            struct ReleaseRecovery {
                trussc::internal::WindowContext& ctx;
                int button;
                uint64_t epoch;
                ~ReleaseRecovery() {
                    // A delivered UP retires the ledger; a newer DOWN replaces this owner.
                    // Only a remaining grab from this gesture still needs cleanup after UP.
                    if (ctx.mousePressGenerations[button] != epoch) return;
                    if (ctx.mousePressOwners[button] != this) return;
                    ctx.mousePressOwners[button] = nullptr;
                    ctx.pressedMouseButtons &= ~(1u << button);
                    ctx.snapshotMouseButtons &= ~(1u << button);
                    if (ctx.mouseButton == button) { ctx.mouseButton = -1; ctx.mousePressed = false; }
                    if (ctx.grabbedButton == button) { ctx.grabbedNode.reset(); ctx.grabbedButton = -1; }
                }
            } recovery{target.ctx, button, target.ctx.mousePressGenerations[button] + 1};
            target.send(press, &recovery);
            if (target.ctx.mousePressGenerations[button] != recovery.epoch) return json{{"status", "ok"}, {"window", trussc::internal::WindowRequestAccess::creationId(target.window)}, {"x", x}, {"y", y}, {"button", button}, {"shift", a.value("shift", false)}, {"ctrl", a.value("ctrl", false)}, {"alt", a.value("alt", false)}, {"super", a.value("super", false)}};
            try {
                release = target.pointer(SAPP_EVENTTYPE_MOUSE_UP, x, y, button);
            } catch (const internal::InputArgumentError&) {
                // A press callback may change DPI. Keep the release representable
                // in the current native basis even if the requested position no longer fits.
                const double factor = trussc::internal::pixelPerfectMode() ? 1 : target.snapshot.dpi_scale;
                // Bound (abi): clamp recovery coordinates to finite native floats so UP can complete after a DPI change.
                const double limit = std::nextafter(float(std::numeric_limits<float>::max() / std::max(1.0, factor)), 0.0f);
                release = target.pointer(SAPP_EVENTTYPE_MOUSE_UP,
                    float(std::clamp(double(x), -limit, limit)),
                    float(std::clamp(double(y), -limit, limit)), button);
            }
            release.modifiers = (release.modifiers & ~keyboardModifiers) | clickModifiers;
            target.send(release, &recovery);

            return json{{"status", "ok"}, {"window", trussc::internal::WindowRequestAccess::creationId(target.window)}, {"x", x}, {"y", y}, {"button", button}, {"shift", a.value("shift", false)}, {"ctrl", a.value("ctrl", false)}, {"alt", a.value("alt", false)}, {"super", a.value("super", false)}};
        });

    coreTool(server, "tc_mouse_scroll", "Scroll mouse wheel")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<float>("dx", "Horizontal scroll delta")
        .arg<float>("dy", "Vertical scroll delta")
        .bind([](const json& a) -> json {
            const float dx = internal::inputFloat(a, "dx");
            const float dy = internal::inputFloat(a, "dy");
            internal::InputTarget target(a);
            sapp_event event{}; event.type = SAPP_EVENTTYPE_MOUSE_SCROLL;
            event.scroll_x = dx; event.scroll_y = dy; event.modifiers = target.modifiers();
            target.send(event);

            return json{{"status", "ok"}, {"window", trussc::internal::WindowRequestAccess::creationId(target.window)}, {"dx", dx}, {"dy", dy}};
        });

    // --- Key Tools ---

    // The modifier flags are shorthand for pressing/releasing the modifier
    // KEY ITSELF (the LEFT_* keycode), like a real keyboard does — so both
    // e.shift on the callback and isShiftPressed() in update() see it. Hold a
    // modifier across several keys by pressing its keycode explicitly
    // (tc_key_press 340), then plain presses inherit it.
    coreTool(server, "tc_key_press",
         "Press a key (updates the held-key set that isKeyPressed() reads). "
         "A modifier flag also presses that modifier's own key first (shift -> keycode 340, "
         "ctrl -> 341, alt -> 342, super -> 343) and reports it in modifiersPressed; "
         "pair it with the same flag on tc_key_release, or hold a modifier across several "
         "keys by pressing/releasing its keycode explicitly")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<int>("key", "Common codes: Space 32, digits 48-57, letters 65-90, Esc 256, Enter 257, Tab 258, Backspace 259, Right/Left/Down/Up 262-265")
        .arg<bool>("shift", "Hold Shift for this press", false)
        .arg<bool>("ctrl", "Hold Ctrl for this press", false)
        .arg<bool>("alt", "Hold Alt for this press", false)
        .arg<bool>("super", "Hold Super/Command for this press", false)
        .bind([](const json& a) -> json {
            const int key = internal::inputKey(a);
            internal::validateInputModifiers(a);
            internal::InputTarget target(a); target.begin();

            // Press the requested modifiers first (skip any already held —
            // whichever side, so an explicit RIGHT_SHIFT hold is respected).
            // Held keys are read from the target Window: the ambient
            // isShiftPressed() family cannot pick a Window here (#1226).
            json pressedMods = json::array();
            auto holdMod = [&](const char* flag, int left, int right) {
                if (a.value(flag, false) && !target.ctx.keysPressed.contains(left) &&
                    !target.ctx.keysPressed.contains(right)) {
                    target.key(left, true);
                    pressedMods.push_back(left);
                }
            };
            holdMod("shift", SAPP_KEYCODE_LEFT_SHIFT,   SAPP_KEYCODE_RIGHT_SHIFT);
            holdMod("ctrl",  SAPP_KEYCODE_LEFT_CONTROL, SAPP_KEYCODE_RIGHT_CONTROL);
            holdMod("alt",   SAPP_KEYCODE_LEFT_ALT,     SAPP_KEYCODE_RIGHT_ALT);
            holdMod("super", SAPP_KEYCODE_LEFT_SUPER,   SAPP_KEYCODE_RIGHT_SUPER);

            target.key(key, true);

            return json{{"status", "ok"}, {"window", trussc::internal::WindowRequestAccess::creationId(target.window)}, {"key", key},
                        {"modifiersPressed", pressedMods},
                        {"heldKeys", internal::heldKeysJson(target.ctx)}};
        });

    coreTool(server, "tc_key_release",
         "Release a key (updates the held-key set that isKeyPressed() reads). "
         "A modifier flag also releases that modifier's own key afterwards "
         "(shift -> keycode 340, ctrl -> 341, alt -> 342, super -> 343), "
         "mirroring tc_key_press")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<int>("key", "Common codes: Space 32, digits 48-57, letters 65-90, Esc 256, Enter 257, Tab 258, Backspace 259, Right/Left/Down/Up 262-265")
        .arg<bool>("shift", "Also release Shift after this key", false)
        .arg<bool>("ctrl", "Also release Ctrl after this key", false)
        .arg<bool>("alt", "Also release Alt after this key", false)
        .arg<bool>("super", "Also release Super/Command after this key", false)
        .bind([](const json& a) -> json {
            const int key = internal::inputKey(a);
            internal::validateInputModifiers(a);
            internal::InputTarget target(a); target.begin();

            // The key goes up first — while the modifiers are still held, so
            // this event still carries them (as it does on a real keyboard).
            target.key(key, false);

            json releasedMods = json::array();
            auto dropMod = [&](const char* flag, int code) {
                if (a.value(flag, false) && target.ctx.keysPressed.contains(code)) {
                    target.key(code, false);
                    releasedMods.push_back(code);
                }
            };
            dropMod("shift", SAPP_KEYCODE_LEFT_SHIFT);
            dropMod("ctrl",  SAPP_KEYCODE_LEFT_CONTROL);
            dropMod("alt",   SAPP_KEYCODE_LEFT_ALT);
            dropMod("super", SAPP_KEYCODE_LEFT_SUPER);

            return json{{"status", "ok"}, {"window", trussc::internal::WindowRequestAccess::creationId(target.window)}, {"key", key},
                        {"modifiersReleased", releasedMods},
                        {"heldKeys", internal::heldKeysJson(target.ctx)}};
        });

    coreTool(server, "tc_type_text", "Deliver UTF-8 text as charInput events, one per codepoint (up to 4096); no key press or release events.")
        .level(ToolLevel::Control)
        .arg<std::string>("text", "UTF-8 text, up to 4096 codepoints")
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .bind([](const json& a) -> json {
            const auto text = a.find("text");
            if (text == a.end() || !text->is_string())
                throw internal::InputArgumentError("text must be a string");
            // Bound (network input): cap each request at 4096 character events before delivering any input.
            constexpr size_t maxCodepoints = 4096;
            const auto& utf8 = text->get_ref<const std::string&>();
            std::vector<uint32_t> codepoints;
            // The JSON parser has already validated UTF-8.
            for (size_t i = 0; i < utf8.size();) {
                if (codepoints.size() == maxCodepoints)
                    throw internal::InputArgumentError("text exceeds 4096 codepoints");
                const auto lead = static_cast<unsigned char>(utf8[i++]);
                const int extra = lead < 0x80 ? 0 : lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
                uint32_t cp = lead & (extra == 0 ? 0x7f : (0x7f >> (extra + 1)));
                for (int n = 0; n < extra; ++n)
                    cp = (cp << 6) | (static_cast<unsigned char>(utf8[i++]) & 0x3f);
                codepoints.push_back(cp);
            }
            internal::InputTarget target(a);
            target.begin();
            for (auto cp : codepoints) {
                if (!target.window.injectInput(InputEvent::charInput(cp), "mcp"))
                    throw internal::InputArgumentError("target window rejected input");
            }
            return json{{"status", "ok"}, {"window", trussc::internal::WindowRequestAccess::creationId(target.window)}, {"text", utf8}};
        });

    coreTool(server, "tc_set_node_members", "Set reflected members of a node — or one of its mods — from a JSON object (same encoding as tc_get_node_tree: Vec3 [x,y,z], Color [r,g,b,a], rotation in radians, derived rotationDeg in degrees, enums by label string). A derived member (e.g. globalPos or rotationDeg) is applied before its canonical member (pos or rotation), so when both are given the canonical one wins. Derived values are editable but not saved")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<int>("id", "Instance id from tc_get_node_tree")
        .arg<json>("members", "Member values to apply, e.g. {\"pos\":[10,20,0],\"visible\":true}")
        .arg<std::string>("mod", "Mod short type name (e.g. \"LayoutMod\") to target a mod attached to the node instead of the node itself", false)
        .bind([](const json& args) -> json {
            auto& window = internal::InputTarget::targetWindow(args);
            auto rootOwner = trussc::internal::WindowRequestAccess::context(window).rootNode.lock();
            Node* root = rootOwner.get();
            uint64_t id = args.at("id").get<uint64_t>();
            Node* n = root ? root->findByInstanceId(id) : nullptr;
            if (!n) {
                return json{{"status", "error"}, {"message", "No node with id " + std::to_string(id)}};
            }

            JsonReadReflector r(args.at("members"));
            json after;
            if (args.contains("mod") && args.at("mod").is_string()) {
                std::string modName = args.at("mod").get<std::string>();
                Mod* mod = n->getModByTypeName(modName);
                if (!mod) {
                    return json{{"status", "error"},
                                {"message", "No mod \"" + modName + "\" on node " + std::to_string(id)}};
                }
                mod->reflectMembers(r);
                after = reflectToJson(*mod, true);
            } else {
                n->reflectMembers(r);
                after = reflectToJson(*n, true);
            }

            json result{
                {"status", "ok"},
                {"applied", r.applied},
                {"members", std::move(after)}
            };
            if (!r.skipped.empty()) result["skipped"] = r.skipped;
            if (!r.readOnly.empty()) result["readOnly"] = r.readOnly;
            auto unknown = r.unknownKeys();
            if (!unknown.empty()) result["unknown"] = unknown;
            return result;
        });

    registerAudioTools(server);

    // Lists and source lookup use the same process-wide lifetime registry.
    auto listImages = []() -> json {
        json arr = json::array();
        for (const auto& e : trussc::internal::debugObjects(trussc::internal::DebugObjectKind::Image)) {
            const auto& p = static_cast<Image*>(e.object)->getPixels();
            arr.push_back({{"index",e.index},{"name",e.name},{"width",p.getWidth()},
                           {"height",p.getHeight()},{"format",p.isFloat()?"float":"RGBA8"}});
        }
        json result = json::object();
        result["images"] = std::move(arr);
        return result;
    };
    auto listFbos = []() -> json {
        json arr = json::array();
        for (const auto& e : trussc::internal::debugObjects(trussc::internal::DebugObjectKind::Fbo)) {
            const auto& f = *static_cast<Fbo*>(e.object);
            arr.push_back({{"index",e.index},{"name",e.name},{"width",f.getWidth()},
                           {"height",f.getHeight()},{"format",isFloatFormat(f.getTextureFormat())?"float":"RGBA8"}});
        }
        json result = json::object();
        result["fbos"] = std::move(arr);
        return result;
    };
    coreTool(server, "tc_list_images", "List live Images: index, name, width, height, format (RGBA8 or float).")
        .level(ToolLevel::ReadOnly)
        .bind(std::function<json()>(listImages));
    coreTool(server, "tc_list_fbos", "List live Fbos: index, name, width, height, format (RGBA8 or float).")
        .level(ToolLevel::ReadOnly)
        .bind(std::function<json()>(listFbos));

    Tool analyze;
    analyze.level = ToolLevel::ReadOnly;
    analyze.name = "tc_analyze_image";
    analyze.description = "Analyze pixels without returning an image. Source: exactly one of {window:positiveID}, {fbo:name or index}, {image:name or index}, {path:file}. Returns width, height, format (RGBA8/float), colorSpace (sRGB/linear), results in ops order. Colors are RGBA, 0-1 for bytes; float values are unchanged. Ops: pixel(x,y)->color; histogram(bins)->histogram[RGBA][bin] (0-1, outliers in end bins); count(color,tolerance OR min,max)->count,bbox,centroid; stats()->mean,min,max; grid(cols,rows)->colors[row][col]; diff(path,threshold,save optional)->count,bbox,maxDifference; line(x0,y0,x1,y1)->colors. Every op accepts rect:[x,y,w,h], default whole image. Coordinates are top-left, line includes endpoints and clips to rect. Bbox is [x,y,w,h]; empty matches give null bbox/centroid. Diff uses max absolute RGBA difference, compares raw values and counts strictly above threshold. Save paths follow tc_save_screenshot; float file output is clamped to 0-1, analysis is unchanged. Fbo/window capture runs after frame completion.";
    analyze.args = {{"source","object","Image source (exactly one selector)",true},
                    {"save","string|null","Optional capture file path; omitted/null writes nothing",false},
                    {"ops","array","Each op is an object keyed by 'op'; example: [{\"op\":\"pixel\",\"x\":10,\"y\":20},{\"op\":\"stats\"}]",true, {{"type", "object"}}}};
    analyze.handler = [resolveWindowCtx](const json& args) -> json {
        auto error = [](const std::string& message) { return json{{"status","error"},{"message",message}}; };
        try {
            internal::validateAnalyzeArguments(args);
            const auto& source = args.at("source");
            if (!source.is_object() || source.size()!=1) return error("source must contain exactly one selector");
            if (source.contains("path")) {
                Pixels p;
                if (!internal::loadMcpImage(p, trussc::internal::utf8ToPath(source.at("path").get<std::string>()))) return error("failed to load source image");
                return internal::analyzeImage(p,args,(p.isFloat()||p.getChannels()<=2)?"linear":"sRGB");
            }
            if (source.contains("image") || source.contains("fbo")) {
                const bool fbo = source.contains("fbo");
                const auto kind = fbo ? trussc::internal::DebugObjectKind::Fbo : trussc::internal::DebugObjectKind::Image;
                const auto& selector = source.at(fbo?"fbo":"image");
                uint64_t index = 0;
                void* object = nullptr;
                auto lookupError = internal::resolveDebugObject(kind, selector, index, object);
                if (!lookupError.is_null()) return lookupError;
                if (!fbo) {
                    const auto& p=static_cast<Image*>(object)->getPixels();
                    return internal::analyzeImage(p,args,(p.isFloat()||p.getChannels()<=2)?"linear":"sRGB");
                }
#ifdef __EMSCRIPTEN__
                return error("Fbo readback is unavailable on web");
#else
                auto* f=static_cast<Fbo*>(object);
                // Fbo::readPixels converts every non-float format to RGBA8 bytes.
#if defined(__APPLE__) && TARGET_OS_IPHONE
                if (isFloatFormat(f->getTextureFormat())) return error("float Fbo readback is unavailable on iOS");
#endif
                (void)f;
                // Resolve again after the frame: destruction or a move must not
                // leave a dangling pointer captured in the deferred producer.
                mcp::deferToolResultTwoStage([index,args,error]() -> std::function<json()> {
                    Fbo* current=nullptr;
                    for(const auto& e:trussc::internal::debugObjects(trussc::internal::DebugObjectKind::Fbo))
                        if(e.index==index) current=static_cast<Fbo*>(e.object);
                    auto p=std::make_shared<Pixels>();
                    bool ok=false;
                    const char* colorSpace="sRGB";
                    if(current && current->isAllocated()) {
                        bool floating=isFloatFormat(current->getTextureFormat());
                        if (floating || channelCount(current->getTextureFormat())<=2) colorSpace="linear";
                        p->allocate(current->getWidth(),current->getHeight(),4,floating?PixelFormat::F32:PixelFormat::U8);
                        if(floating) {
#if !defined(__APPLE__) || !TARGET_OS_IPHONE
                            int ch=channelCount(current->getTextureFormat());
                            Pixels raw;
                            raw.allocate(current->getWidth(),current->getHeight(),ch,PixelFormat::F32);
                            ok=current->readPixelsFloat(raw.getDataF32());
                            if(ok) {
                                const size_t count=size_t(p->getWidth())*p->getHeight();
                                for(size_t i=0;i<count;++i) for(int k=0;k<4;++k)
                                    p->getDataF32()[i*4+k]=k<ch?raw.getDataF32()[i*ch+k]:(k==3?1.0f:0.0f);
                            }
#endif
                        } else ok=current->readPixels(p->getData());
                    }
                    return [p,args,ok,error,colorSpace]() -> json {
                        if(!ok) return error("Fbo disappeared or readback failed");
                        return internal::analyzeImage(*p,args,colorSpace);
                    };
                });
                return nullptr;
#endif
            }
            if(source.contains("window")) {
                if (!source.at("window").is_number_integer()) return error("window must be an integer");
                json err;
                auto* ctx=resolveWindowCtx(source.at("window").get<int64_t>(),err);
                if(!ctx) return err;
                mcp::deferToolResultTwoStage([args,error]() -> std::function<json()> {
                    auto p=std::make_shared<Pixels>();
                    bool ok=captureWindow(*p);
                    return [p,args,ok,error]() -> json {
                        if(!ok) return error("failed to grab screen");
                        return internal::analyzeImage(*p,args,"sRGB");
                    };
                },ctx);
                return nullptr;
            }
            return error("unknown image source");
        } catch(const std::exception& e) { return error(e.what()); }
    };
    server.registerTool(analyze);


    Tool stencil;
    stencil.level = ToolLevel::ReadOnly;
    stencil.name = "tc_get_stencil";
    stencil.description = "Fbo stencil as a lossless grayscale PNG image plus metadata. Select a registered Fbo by name or index from tc_list_fbos. Optional width downsizes with nearest-neighbor sampling (aspect preserved, never upscales); full resolution is exact, resized output is preview. Window/main targets and MSAA Fbos are unsupported; failed backend readback returns an error. Capture runs after the frame on the render thread; PNG encoding runs on the HTTP worker.";
    stencil.args = {{"fbo","string|integer","Registered Fbo name or index from tc_list_fbos",true},
                    {"width","integer","Positive preview width; omit for full resolution",false}};
    stencil.handler = [](const json& args) -> json {
        auto error = [](const std::string& message) { return json{{"status","error"},{"message",message}}; };
        try {
            if (args.contains("window")) return error("window/main stencil capture is not supported; select an Fbo with fbo");
            if (!args.contains("fbo")) return error("fbo is required; window/main stencil capture is not supported");
            // Bound (MCP input): preview width in [1, INT_MAX]; never larger than the source.
            const int reqWidth = args.contains("width") ?
                internal::inputInteger(args, "width", 1, std::numeric_limits<int>::max()) : 0;
            uint64_t index = 0;
            void* object = nullptr;
            auto lookupError = internal::resolveDebugObject(trussc::internal::DebugObjectKind::Fbo,
                                                            args.at("fbo"), index, object);
            if (!lookupError.is_null()) return lookupError;
            mcp::deferToolResultTwoStage([index,reqWidth,error]() -> std::function<json()> {
                Fbo* current = nullptr;
                for (const auto& e : trussc::internal::debugObjects(trussc::internal::DebugObjectKind::Fbo))
                    if (e.index == index) current = static_cast<Fbo*>(e.object);
                auto pixels = std::make_shared<Pixels>();
                std::string failure;
                if (!current || !current->isAllocated()) failure = "Fbo disappeared or is not allocated";
                else if (current->getSampleCount() != 1) failure = "MSAA Fbo stencil capture is not supported";
                else if (!current->readStencil(*pixels)) failure = "Fbo stencil readback failed or is unsupported on this backend";
                const auto frame = getFrameCount();
                return [pixels,index,reqWidth,frame,failure,error]() -> json {
                    if (!failure.empty()) return error(failure);
                    const int sourceWidth = pixels->getWidth(), sourceHeight = pixels->getHeight();
                    const int width = reqWidth > 0 ? std::min(reqWidth, sourceWidth) : sourceWidth;
                    Pixels preview;
                    if (width != sourceWidth) {
                        const int height = std::max(1, int(std::lround(double(sourceHeight) * width / sourceWidth)));
                        preview.allocate(width, height, 1);
                        for (int y = 0; y < height; ++y)
                            for (int x = 0; x < width; ++x)
                                preview.getData()[size_t(y) * width + x] = pixels->getData()[
                                    (size_t(y) * sourceHeight / height) * sourceWidth + size_t(x) * sourceWidth / width];
                    }
                    auto image = internal::pixelsToImageJson(width == sourceWidth ? *pixels : preview, "png", 0, 0);
                    image.update(json{{"sourceWidth",sourceWidth},{"sourceHeight",sourceHeight},
                                      {"format","R8"},{"encoding","png"},{"origin","top-left"},
                                      {"interpretation",width == sourceWidth ? "exact" : "preview"},
                                      {"frame",frame},{"target",{{"fbo",index}}}});
                    return internal::imageContentResult(std::move(image));
                };
            });
            return nullptr;
        } catch (const std::exception& e) { return error(e.what()); }
    };
    server.registerTool(std::move(stencil));

    coreTool(server, "tc_save_screenshot", "Writes a full-resolution image through asynchronous desktop readback and the file Writer; replies with the path and status after writing. A Window is captured only while visible: one tc_list_windows reports occluded fails at once, and one that renders no frame within 5 s fails then.")
        .level(ToolLevel::ReadOnly)
        .arg<std::string>("path", "File path")
        .arg<int>("window", "Positive window ID from tc_list_windows; omit only with exactly one open window; target must be visible", false)
        .bind([resolveWindowCtx](const json& args) -> json {
            // JSON strings are UTF-8 — convert explicitly (fs::path(string)
            // would interpret them in the ACP on Windows)
            const std::string path = args.at("path").get<std::string>();
            const int64_t windowIdx = args.value("window", int64_t(0));
            json err;
            auto* ctx = resolveWindowCtx(windowIdx, err, !args.contains("window"));
            if (!ctx) return err;
            auto credit = acquireScreenshotCredit();
            auto saved = trussc::internal::submitScreenshot(ctx,
                trussc::internal::utf8ToPath(path), credit);
            // Report the resolved id, also when the caller omitted "window".
            const auto windowId = ctx->hostWindow ? trussc::internal::WindowRequestAccess::creationId(*ctx->hostWindow) : uint64_t(windowIdx);
            mcp::deferToolResultUntilAfterFrame([saved, windowId, credit]() -> json {
                if (saved->result) return json{{"status", "ok"}, {"path", trussc::internal::pathToUtf8(saved->path)}, {"window", windowId}};
                return json{{"status", "error"}, {"message", saved->result.message}};
            }, ctx);
            mcp::internal::deferralState().ready = [saved] { return saved->done.load(std::memory_order_acquire); };
            return json(nullptr);  // deferred result is sent instead
        });

    coreTool(server, "tc_get_status", "App-published ops status: values registered via mcp::status()/mcp::statusGraph() plus the names of mcp::statusImage() images. mode 'graph' means the value wants to be plotted over time. Empty when the app publishes nothing.")
        .level(ToolLevel::ReadOnly)
        .bind(std::function<json()>([]() -> json {
            json values = json::array();
            for (auto& e : internal::statusRegistry()) {
                json v;
                try {
                    v = e.getter();
                } catch (...) {
                    continue;  // a throwing getter drops its entry, not the tool
                }
                values.push_back({{"name", e.name},
                                  {"value", v},
                                  {"mode", e.graph ? "graph" : "status"}});
            }
            json images = json::array();
            for (auto& e : internal::statusImageRegistry()) images.push_back(e.name);
            return json{{"values", values}, {"images", images}};
        }));

    coreTool(server, "tc_get_alerts", "Consumes the pending alerts (each alert is returned once); meant for a monitoring supervisor.")
        .level(ToolLevel::ReadOnly)
        .bind(std::function<json()>([]() -> json {
            std::deque<json> drained;
            {
                std::lock_guard<std::mutex> lock(internal::alertMutex());
                drained.swap(internal::alertQueue());
            }
            json arr = json::array();
            for (auto& a : drained) arr.push_back(std::move(a));
            return json{{"alerts", arr}};
        }));

    coreTool(server, "tc_get_status_image", "Fetch an app-published image registered via mcp::statusImage(), downscaled + JPEG-encoded like tc_get_screenshot.")
        .level(ToolLevel::ReadOnly)
        .arg<std::string>("name", "Image name as listed by tc_get_status")
        .arg<int>("width", "Target width in pixels, aspect preserved (default 512, clamped 16-4096; never upscales)", false)
        .arg<int>("quality", "JPEG quality 1-100 (default 75)", false)
        .bind([](const json& args) -> json {
            std::string name = args.value("name", "");
            int reqWidth = 512;
            int quality  = 75;
            if (args.contains("width") && args.at("width").is_number())
                reqWidth = std::clamp(args.at("width").get<int>(), 16, 4096);
            if (args.contains("quality") && args.at("quality").is_number())
                quality = std::clamp(args.at("quality").get<int>(), 1, 100);

            std::function<trussc::Pixels()> getter;
            const void* getterOwner = nullptr;
            for (auto& e : internal::statusImageRegistry()) {
                if (e.name == name) { getter = e.getter; getterOwner = e.owner; break; }
            }
            if (!getter) {
                return json{{"status", "error"},
                            {"message", "unknown image '" + name + "' (see tc_get_status)"}};
            }
            // The registry is process-wide. A Window only supplies the main-loop
            // safe point; callers need not select one as they do for screenshots.
            const auto windows = trussc::internal::openWindows();
            const void* target = windows.empty() ? nullptr :
                &trussc::internal::WindowRequestAccess::context(*windows.front());
            mcp::deferToolResultTwoStage([getter, reqWidth, quality]() -> std::function<json()> {
                auto px = std::make_shared<trussc::Pixels>();
                bool ok = true;
                try {
                    *px = getter();  // app getter runs on the main loop
                } catch (...) {
                    ok = false;
                }
                if (ok && (px->getWidth() <= 0 || px->getHeight() <= 0 || !px->getData())) ok = false;
                return [px, ok, reqWidth, quality]() -> json {
                    if (!ok) {
                        return json{{"status", "error"},
                                    {"message", "image getter returned no pixels"}};
                    }
                    return internal::imageContentResult(internal::pixelsToImageJson(*px, "jpg", reqWidth, quality));
                };
            }, target);
            // The getter is the registering app's code (a hot reload guest's):
            // unloading it answers this reply with an error instead of running it.
            mcp::internal::setDeferralOwner(getterOwner);
            return json(nullptr);  // ignored — deferred result is sent instead
        });

    coreTool(server, "tc_get_health", "Liveness snapshot: fps, frame count, uptime seconds, window size, TrussC version, pid, rssBytes (process resident bytes), privateBytes (private memory: Windows Private Bytes, Linux/Android RssAnon, macOS/iOS footprint incl. GPU memory the app owns; omitted on Web or read failure; the value to graph for leaks), diskFreeBytes (space available to this process), diskTotalBytes (capacity of the volume holding the data folder; both disk fields cover the whole volume, omitted on Web or read failure), mainQueuePending, memoryBytes (sokol-tracked allocation bytes), cpuSeconds (process user + system CPU time so far; the change between two polls over the time between them is the CPU share, 1.0 per busy core; omitted on Web or read failure). With threads=true also threadCpuSeconds: [{id, cpuSeconds}] for each live thread (OS thread ids; omitted on Web).")
        .level(ToolLevel::Public)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<bool>("threads", "Also list each thread's CPU time as threadCpuSeconds (default false)", false)
        .bind([resolveWindowCtx](const json& args) -> json {
            json error;
            const bool specified = args.is_object() && args.contains("window");
            auto* target = resolveWindowCtx(specified ? args.at("window").get<int64_t>() : 0, error, !specified, false);
            if (!target && (!trussc::headless::isActive() || specified)) {
                error["buildKind"] = internal::isDevBuild() ? "dev" : "default";
                error["toolLevel"] = internal::toolLevelName(getToolLevel());
                error["pid"] = internal::currentPid();
                error["uptimeSec"] = trussc::internal::getUptimeSeconds();
                return error;
            }
            const auto& ctx = target ? *target : trussc::internal::nonWindowContext();
            const auto dimensions = trussc::internal::windowDimensions(ctx);
            const auto size = trussc::internal::framebufferResizeArgs(dimensions.fbWidth, dimensions.fbHeight,
                trussc::internal::appSizeDpi(dimensions.dpiScale));
            json health{{"status", "ok"},
                        {"buildKind", internal::isDevBuild() ? "dev" : "default"},
                        {"toolLevel", internal::toolLevelName(getToolLevel())},
                        {"fps", static_cast<float>(trussc::internal::measuredWindowRate(ctx))},
                        {"frameCount", ctx.updateCount},
                        // Process uptime: the framework clock, which
                        // resetElapsedTimeCounter() does not touch (#229).
                        {"uptimeSec", trussc::internal::getUptimeSeconds()},
                        {"width", size.width},
                        {"height", size.height},
                        {"version", trussc::getVersion()},
                        {"pid", internal::currentPid()},
                        {"rssBytes", trussc::getResidentMemoryUsage()},
                        {"mainQueuePending", trussc::internal::getMainThreadQueuePending()},
                        {"memoryBytes", trussc::getSokolMemoryBytes()}};
            if (const auto bytes = trussc::getMemoryUsage()) health["privateBytes"] = bytes;
            addHealthDiskSpace(health);
            // Threads first, then the process total, so the total read afterwards already
            // covers the CPU time the threads used while they were being listed.
            if (args.is_object() && args.contains("threads") && args.at("threads").is_boolean() && args.at("threads").get<bool>()) {
#ifndef __EMSCRIPTEN__
                json threads = json::array();
                for (const auto& [id, seconds] : internal::threadCpuSeconds())
                    threads.push_back({{"id", id}, {"cpuSeconds", seconds}});
                health["threadCpuSeconds"] = std::move(threads);
#endif
            }
            if (const auto cpu = internal::processCpuSeconds()) health["cpuSeconds"] = *cpu;
            return health;
        });

    coreTool(server, "tc_get_audio_state", "Audio diagnostics: running, initFailure, stalled, underrunFrames, voicesStoppedByReinit, output/input devices, playingSounds (position/duration in seconds), master peak/RMS/clippedSamples, dropped plays by reason, thread cpuUsage/cpuUsagePeak. Never starts the engine. Pass devices=false to skip device enumeration when polling.")
        .level(ToolLevel::ReadOnly)
        .arg<bool>("devices", "Enumerate playback / capture devices (default true)", false)
        .bind([](const json& args) -> json {
            bool enumerate = true;
            if (args.contains("devices") && args.at("devices").is_boolean())
                enumerate = args.at("devices").get<bool>();

            auto& engine = trussc::AudioEngine::getInstance();
            const trussc::AudioStats st = engine.getStats();
            const auto dev = trussc::internal::audioDeviceReport(enumerate);

            json playingSounds = json::array();
            for (const auto& v : engine.getPlayingSounds()) {
                playingSounds.push_back({{"slot", v.slot}, {"path", trussc::internal::pathToDisplayUtf8(v.path)},
                                  {"streaming", v.streaming},
                                  {"position", v.position}, {"duration", v.duration},
                                  {"volume", v.volume}, {"pan", v.pan}, {"speed", v.speed},
                                  {"loop", v.loop}, {"paused", v.paused},
                                  {"level", st.stalled ? 0.0f : v.level}});
            }

            auto& mic = trussc::getMicInput();
            json r{{"status", "ok"},
                   {"running", engine.isInitialized()},
                   {"stalled", st.stalled},
                   {"underrunFrames", st.underrunFrames},
                   {"voicesStoppedByReinit", st.voicesStoppedByReinit},
                   {"output", {{"device", dev.outputDevice},
                               {"default", dev.outputIsDefault},
                               {"backend", dev.backend},
                               {"sampleRate", engine.getSampleRate()},
                               {"channels", engine.getChannels()},
                               {"requestedBufferSize", engine.getBufferSize()},  // 0 = backend default; the granted size is periodFrames
                               {"periodFrames", dev.periodFrames},
                               {"deviceSampleRate", dev.deviceSampleRate},
                               {"deviceChannels", dev.deviceChannels},
                               {"maxPolyphony", engine.getMaxPolyphony()}}},
                   {"input", {{"running", mic.isRunning()},
                              {"device", mic.getDeviceName()},
                              {"sampleRate", mic.getSampleRate()}}},
                   {"playingSounds", playingSounds},
                   {"master", {{"peak", st.peak}, {"rms", st.rms},
                               {"clippedSamples", st.clippedSamples}}},
                   {"dropped", {{"total", st.droppedPlays},
                                {"polyphonyLimit", st.droppedPolyphonyLimit},
                                {"streamLimit", st.droppedStreamLimit},
                                {"decoderError", st.droppedDecoderError},
                                {"notRunning", st.droppedNotRunning}}},
                   {"thread", {{"cpuUsage", st.cpuUsage}, {"cpuUsagePeak", st.cpuUsagePeak}}}};
            if (st.initFailure != trussc::AudioInitFailure::None) {
                const char* reason = "noBackend";
                if (st.initFailure == trussc::AudioInitFailure::DeviceOpen) reason = "deviceOpen";
                if (st.initFailure == trussc::AudioInitFailure::DeviceStart) reason = "deviceStart";
                r["initFailure"] = {{"reason", reason}, {"result", st.initFailureResult},
                                    {"backend", st.initFailureBackend}, {"device", dev.initFailureDevice}};
            }
            if (dev.enumerated) {
                auto list = [](const std::vector<trussc::AudioDeviceInfo>& in) {
                    json a = json::array();
                    for (const auto& d : in) a.push_back({{"name", d.name}, {"default", d.isDefault}});
                    return a;
                };
                r["devices"] = {{"playback", list(dev.playbackDevices)},
                                {"capture", list(dev.captureDevices)}};
            }
            return r;
        });

    // --- Recording tools (native encoder, no ffmpeg) ---

    coreTool(server, "tc_start_recording", "Start recording the window to a video file (the screenshot's video counterpart). Omit path for a timestamped file in the data dir; give duration for a fixed-length clip that auto-stops and finalizes itself.")
        .level(ToolLevel::ReadOnly)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<std::string>("path", "Output file path (relative paths resolve to the data dir). Omit for recording-<timestamp>.mp4/.mov in the data dir.", false)
        .arg<float>("duration", "Fixed length in seconds; the file auto-stops & finalizes at that length. Omit or 0 = unlimited (tc_stop_recording to end).", false)
        .arg<float>("fps", "Target frame rate (default 60; ProMotion frames are decimated to it)", false)
        .arg<std::string>("codec", "h264 (default) | hevc | prores422 | prores4444 (.mov, macOS)", false)
        .bind([resolveWindowCtx](const json& args) -> json {
            json error;
            auto* context = resolveWindowCtx(args.value("window", int64_t(0)), error, !args.contains("window"));
            if (!context) return error;
            trussc::internal::WindowContextScope selected(context);
            trussc::VideoRecordSettings settings;
            if (args.contains("fps") && args.at("fps").is_number()) {
                settings.fps = args.at("fps").get<float>();
            }
            if (args.contains("duration") && args.at("duration").is_number()) {
                settings.duration = args.at("duration").get<float>();
            }
            std::string codec = args.value("codec", std::string());
            if      (codec == "hevc")       settings.codec = trussc::VideoCodec::HEVC;
            else if (codec == "prores422")  settings.codec = trussc::VideoCodec::ProRes422;
            else if (codec == "prores4444") settings.codec = trussc::VideoCodec::ProRes4444;
            else if (!codec.empty() && codec != "h264") {
                return json{{"status", "error"}, {"message", "unknown codec: " + codec}};
            }
            // Default output: recording-<timestamp> in the data dir. ProRes is a
            // .mov container; everything else is .mp4. startRecording() resolves
            // the relative path via getDataPath(); recordingPath() returns it.
            std::string path = args.value("path", std::string());
            if (path.empty()) {
                bool isProRes = settings.codec == trussc::VideoCodec::ProRes422 ||
                                settings.codec == trussc::VideoCodec::ProRes4444;
                path = "recording-" + trussc::getTimestampString("%Y-%m-%d-%H-%M-%S")
                     + (isProRes ? ".mov" : ".mp4");
            }
            auto ok = trussc::internal::ScreenRecorderWindowAccess::start(*context, trussc::internal::utf8ToPath(path), settings);
            json r{{"status", ok ? "ok" : "error"},
                   {"path", trussc::internal::pathToUtf8(trussc::recordingPath())},
                   {"fps", settings.fps},
                   {"codec", trussc::videoCodecName(settings.codec)}};
            if (settings.duration > 0.0f) r["duration"] = settings.duration;
            return r;
        });

    coreTool(server, "tc_stop_recording", "Stop the current recording and finalize the file. Wins over a pending fixed duration (finalizes immediately at the current length); a no-op if nothing is recording.")
        .level(ToolLevel::ReadOnly)
        .bind(std::function<json()>([]() -> json {
            if (!trussc::isRecording()) {
                // Retain an automatic stop's finalization failure too.
                auto result = trussc::stopRecording();
                return json{{"status", result ? "ok" : "error"}, {"recording", false},
                            {"message", result ? "not recording" : result.message}};
            }
            std::string path = trussc::internal::pathToUtf8(trussc::recordingPath());
            int frames = trussc::recordingFrameCount();
            float fps  = trussc::internal::globalScreenRecorder().writer().getFps();
            auto result = trussc::stopRecording();
            json r{{"status", result ? "ok" : "error"}, {"recording", false},
                   {"path", path}, {"frames", frames}};
            if (!result) r["message"] = result.message;
            if (fps > 0.0f) r["length"] = frames / fps;   // measured output length (s)
            return r;
        }));

    // --- Node tree tools ---


    coreTool(server, "tc_get_selected_node", "Get the currently selected node (type, name, id, reflected members), or null if nothing is selected")
        .level(ToolLevel::ReadOnly)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .bind([](const json& args) -> json {
            auto& window = internal::InputTarget::targetWindow(args);
            auto selected = trussc::internal::WindowRequestAccess::context(window).selectedNode.lock();
            Node* n = selected.get();
            if (!n) {
                return json{{"status", "ok"}, {"selected", nullptr}};
            }
            return json{{"status", "ok"}, {"selected", nodeToJson(*n, 0, true)}};
        });

    coreTool(server, "tc_quit", "Quit the application gracefully")
        .level(ToolLevel::Control)
        .bind([]() -> json {
            trussc::internal::requestNormalQuit("tc-quit");
            return json{{"status", "ok"}};
        });

    // --- Node Tools ---

    coreTool(server, "tc_select_node", "Select a node by instance id (0 clears the selection); drives the same selection an inspector shows")
        .level(ToolLevel::Control)
        .arg<int>("window", "Positive Window ID; omit only with exactly one open window", false)
        .arg<int>("id", "Instance id from tc_get_node_tree (0 to clear)")
        .bind([](const json& args) -> json {
            const auto id = args.at("id").get<uint64_t>();
            auto& window = internal::InputTarget::targetWindow(args);
            if (id == 0) {
                trussc::internal::WindowRequestAccess::context(window).selectedNode.reset();
                return json{{"status", "ok"}, {"selected", nullptr}};
            }
            auto rootOwner = trussc::internal::WindowRequestAccess::context(window).rootNode.lock();
            Node* root = rootOwner.get();
            Node* n = root ? root->findByInstanceId(static_cast<uint64_t>(id)) : nullptr;
            if (!n) {
                return json{{"status", "error"}, {"message", "No node with id " + std::to_string(id)}};
            }
            trussc::internal::WindowRequestAccess::context(window).selectedNode = n->weak_from_this();
            return json{{"status", "ok"}, {"selected", nodeToJson(*n, 0, true)}};
        });


}

} // namespace internal

} // namespace mcp
} // namespace trussc
