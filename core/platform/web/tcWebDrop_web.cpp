#include "TrussC.h"
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <deque>
#include "tc/app/internal/tcWebDrop.h"
#include "tc/app/internal/tcWebDropFiles.h"

extern "C" void tc_fetch_web_drop_snapshot(const sapp_html5_fetch_request*, const void*);
extern "C" void _sapp_tc_js_cancel_dropped_file_reads();

EM_JS(void, tc_capture_web_drop, (const void* source), {
    if (!Module.trussc_drop_sources) Module.trussc_drop_sources = new Map();
    Module.trussc_drop_sources.set(source, Array.from(Module.sokol_dropped_files || []));
});
EM_JS(double, tc_web_drop_size, (const void* source, int index), {
    const files = Module.trussc_drop_sources.get(source);
    return files && files[index] ? files[index].size : NaN;
});
EM_JS(void, tc_release_web_drop, (const void* source), {
    if (Module.trussc_drop_sources) Module.trussc_drop_sources.delete(source);
});

namespace trussc::internal {
namespace {
struct Drop {
    WebDropFiles copies;
    DragDropEventArgs args;
    std::vector<std::string> names;
    std::vector<char> buffer;
    std::function<void(DragDropEventArgs)> completion;
    size_t index = 0;
    bool reading = false;
    ~Drop() { tc_release_web_drop(this); }
    void warn() const {
        logWarning("filesDropped") << "Could not load dropped file '" << names[index]
            << "' (limit: " << webDropContentLimit << " bytes / 256 MiB)";
    }
};
std::deque<std::unique_ptr<Drop>> drops;
uint64_t nextDrop = 0;
}
void beginWebDrop(DragDropEventArgs args, std::function<void(DragDropEventArgs)> completion) {
    auto drop = std::make_unique<Drop>();
    drop->copies.folder = fs::path("/trussc-drop") / std::to_string(++nextDrop);
    for (int i = 0; i < sapp_get_num_dropped_files(); ++i)
        drop->names.emplace_back(sapp_get_dropped_file_path(i));
    drop->args = std::move(args);
    drop->completion = std::move(completion);
    tc_capture_web_drop(drop.get());
    drops.push_back(std::move(drop));
}
void pumpWebDrops() {
    if (drops.empty()) return;
    auto& drop = *drops.front();
    if (drop.reading) return;
    if (drop.index == drop.names.size()) {
        // Pop before calling app code, which may stop the Runtime or trigger another drop.
        auto finished = std::move(drops.front());
        drops.pop_front();
        finished->args.files = std::move(finished->copies.files);
        finished->completion(std::move(finished->args));
        return;
    }
    const double size = tc_web_drop_size(&drop, static_cast<int>(drop.index));
    if (!std::isfinite(size) || size < 0 || std::floor(size) != size || size > webDropContentLimit) {
        drop.warn();
        ++drop.index;
        return;
    }
    try {
        // Empty files still need a nonempty destination buffer for the fetch API.
        drop.buffer.resize(static_cast<size_t>(size) ? static_cast<size_t>(size) : 1);
    } catch (const std::bad_alloc&) {
        drop.warn();
        ++drop.index;
        return;
    }
    drop.reading = true;
    sapp_html5_fetch_request request{};
    request.dropped_file_index = static_cast<int>(drop.index);
    request.buffer = {drop.buffer.data(), drop.buffer.size()};
    request.user_data = &drop;
    request.callback = [](const sapp_html5_fetch_response* response) {
        auto& item = *static_cast<Drop*>(response->user_data);
        bool stored = false;
        if (response->succeeded) {
            try {
                stored = item.copies.store(item.index, item.names[item.index],
                    response->data.ptr, response->data.size);
            } catch (const std::exception&) {
                // Allocation/path errors fail this file, without crossing the JS callback boundary.
            }
        }
        if (!stored) item.warn();
        item.reading = false;
        ++item.index;
        std::vector<char>().swap(item.buffer);
    };
    tc_fetch_web_drop_snapshot(&request, &drop);
}
void shutdownWebDrops() {
    // Runtime quit may precede native cleanup: stop JS writes before releasing buffers.
    _sapp_tc_js_cancel_dropped_file_reads();
    drops.clear();
    std::error_code error;
    fs::remove_all("/trussc-drop", error);
    nextDrop = 0;
}
}
#endif
