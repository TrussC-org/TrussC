#include "TrussC.h"
#include "tcxCurl.h"
#ifdef TCX_HTTP_EMSCRIPTEN
#include <emscripten.h>
#include <cstdlib>

namespace tcx::curl {
namespace {
EM_JS_DEPS(curlWebDeps, "$UTF8ToString,$lengthBytesUTF8,$FS,$Asyncify,malloc,free");
// Also catches callbacks entered during another subsystem's Asyncify sleep.
EM_JS(bool, webWaitActive, (), {
    return !!Asyncify.currData || Asyncify.state !== 0;
});

// All JS state belongs to this invocation. No singleton completion slot can be
// overwritten by a callback while the C++ stack is suspended.
EM_JS(void, startWebRequest, (const char* options, void* state, double timeout, size_t limit), {
    // wasm32 imports arrive as signed i32 even for size_t.
    limit = limit >>> 0;
    const config = JSON.parse(UTF8ToString(options));
    const controller = new AbortController();
    const entry = {done: false, status: 0, data: 0, size: 0, failure: 0};
    (Module['tcCurlRequests'] ||= new Map()).set(state, entry);
    let timedOut = false;
    const timer = timeout > 0 ? setTimeout(() => {
        timedOut = true; controller.abort();
    }, Math.min(timeout, 2147483647)) : null;
    (async () => {
        let reader;
        const blocks = [];
        try {
            const headers = new Headers(config.headers);
            let body;
            if (config.file !== undefined) {
                body = new FormData();
                let bytes;
                try { bytes = FS.readFile(config.file); }
                catch (error) { entry.failure = 5; throw error; }
                body.append('file', new Blob([bytes]), config.file.split('/').pop());
            } else if (config.body.length) {
                body = new Uint8Array(config.body);
                headers.append('Content-Type', config.contentType);
            }
            const response = await fetch(config.url, {
                method: config.method, headers, body, signal: controller.signal,
                redirect: 'follow', credentials: 'omit'
            });
            // Browser-exposed metadata only. HttpResponse has no header accessor.
            let metadata = 0;
            for (const [key, value] of response.headers) {
                metadata += lengthBytesUTF8(key) + lengthBytesUTF8(value) + 4;
                if (metadata > 65536) { entry.failure = 3; throw new Error(); }
            }
            if (response.body) {
                reader = response.body.getReader();
                for (;;) {
                    const chunk = await reader.read();
                    if (chunk.done) break;
                    if (chunk.value.byteLength > limit - entry.size) {
                        entry.failure = 2; throw new Error();
                    }
                    // Fixed blocks prevent tiny chunks retaining large backing
                    // buffers or creating an unbounded list of per-chunk objects.
                    let consumed = 0;
                    while (consumed < chunk.value.byteLength) {
                        const offset = entry.size % 65536;
                        if (!offset) blocks.push(new Uint8Array(Math.min(65536, limit - entry.size)));
                        const count = Math.min(chunk.value.byteLength - consumed, blocks[blocks.length - 1].length - offset);
                        blocks[blocks.length - 1].set(chunk.value.subarray(consumed, consumed + count), offset);
                        consumed += count; entry.size += count;
                    }
                }
            }
            entry.data = _malloc(entry.size || 1);
            if (!entry.data) { entry.failure = 6; throw new Error(); }
            let offset = entry.data;
            for (const block of blocks) {
                const count = Math.min(block.length, entry.data + entry.size - offset);
                HEAPU8.set(block.subarray(0, count), offset); offset += count;
            }
            entry.status = response.status;
        } catch (_) {
            entry.failure ||= timedOut ? 4 : 1;
            if (entry.data) _free(entry.data);
            entry.data = 0; entry.size = 0;
        } finally {
            if (timer !== null) clearTimeout(timer);
            controller.abort();
            // Never wait for cancellation of a broken stream to publish failure.
            if (reader) reader.cancel().catch(() => {});
            blocks.length = 0;
            entry.done = true;
        }
    })();
});
EM_JS(bool, webRequestDone, (void* state), {
    return Module['tcCurlRequests'].get(state).done;
});
EM_JS(void, takeWebResponse, (void* state, unsigned* result), {
    const entry = Module['tcCurlRequests'].get(state);
    HEAPU32[result >>> 2] = entry.status;
    HEAPU32[(result >>> 2) + 1] = entry.data;
    HEAPU32[(result >>> 2) + 2] = entry.size;
    HEAPU32[(result >>> 2) + 3] = entry.failure;
    Module['tcCurlRequests'].delete(state);
});

HttpResponse performWebRequest(const nlohmann::json& config, long timeout, size_t limit) {
    HttpResponse response;
    if (webWaitActive()) {
        response.error = "HTTP request refused: an Asyncify wait is already active; retry after the callback returns";
        return response;
    }
    unsigned result[4] = {};
    const auto options = config.dump();
    startWebRequest(options.c_str(), result, timeout > 0 ? static_cast<double>(timeout) * 1000 : 0, limit);
    while (!webRequestDone(result)) emscripten_sleep(10);
    takeWebResponse(result, result);
    const auto failure = result[3];
    if (failure) {
        if (failure == 2 || failure == 3) {
            const bool body = failure == 2;
            const size_t bound = body ? limit : detail::metadataByteLimit;
            detail::reportResponseLoss(body ? detail::ResponseLoss::Body : detail::ResponseLoss::Metadata,
                bound == SIZE_MAX ? bound : bound + 1, bound);
            response.error = "HTTP response exceeded its memory limit";
        } else if (failure == 4) response.error = "HTTP request timed out";
        else if (failure == 5) response.error = "HTTP upload file could not be read";
        else if (failure == 6) response.error = "HTTP response allocation failed";
        else response.error = "HTTP fetch failed; CORS, mixed content, network failure, or browser request restrictions may be the cause";
        return response;
    }
    auto* data = reinterpret_cast<char*>(static_cast<uintptr_t>(result[1]));
    try {
        response.body.assign(data, result[2]);
        response.statusCode = static_cast<int>(result[0]);
    } catch (...) { response.error = "HTTP response allocation failed"; }
    std::free(data);
    return response;
}

bool unsupportedWebOptions(bool customCa, bool verbose, bool follow, HttpResponse& response) {
    const bool rejected = customCa || !follow;
    std::string warning;
    if (verbose) warning = "verbose mode has no effect on Web";
    if (rejected) {
        response.error = "Web HTTP does not support:";
        if (customCa) response.error += " custom CA certificate;";
        if (!follow) response.error += " setFollowRedirects(false);";
        if (!warning.empty()) warning += "; ";
        warning += response.error + " request rejected before sending";
    }
    if (!warning.empty()) trussc::logWarning("tcxCurl") << warning;
    return rejected;
}
} // namespace

HttpResponse HttpClient::request(const std::string& method, const std::string& path,
                               const std::string& body, const std::string& contentType) {
    HttpResponse response;
    if (unsupportedWebOptions(!tlsCaPem_.empty(), verbose_, followRedirects_, response)) return response;
    std::vector<std::pair<std::string, std::string>> headers;
    if (!prepareHeaders(headers, response, body.empty() ? nullptr : &contentType)) return response;
    // Byte array preserves binary bodies including embedded NULs.
    const std::vector<unsigned char> bytes(body.begin(), body.end());
    return performWebRequest({{"url", baseUrl_ + path}, {"method", method}, {"headers", headers},
        {"body", bytes}, {"contentType", contentType}}, timeoutSeconds_, responseLimit_);
}
HttpResponse HttpClient::uploadFile(const std::string& path, const std::string& filePath) {
    HttpResponse response;
    if (unsupportedWebOptions(!tlsCaPem_.empty(), verbose_, followRedirects_, response)) return response;
    std::vector<std::pair<std::string, std::string>> headers;
    if (!prepareHeaders(headers, response)) return response;
    return performWebRequest({{"url", baseUrl_ + path}, {"method", "POST"}, {"headers", headers},
        {"file", filePath}}, 600, responseLimit_);
}
} // namespace tcx::curl
#endif
