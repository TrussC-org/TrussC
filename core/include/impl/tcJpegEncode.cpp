#include "impl/tcJpegEncode.h"
#if (defined(__linux__) && !defined(__ANDROID__)) || defined(_WIN32)
#include "tc/utils/tcLog.h"
#include <atomic>
#endif
#include "stb/stb_image_write.h"
#include <new>

namespace trussc::internal {
bool encodeJpeg(const unsigned char* pixels, int width, int height, int channels,
                int quality, std::vector<unsigned char>& output) {
    output.clear();
    if (!pixels || width <= 0 || height <= 0 || channels < 1 || channels > 4) return false;
#if defined(__linux__) && !defined(__ANDROID__)
    if (channels == 3 || channels == 4) {
        if (encodeJpegLinux(pixels, width, height, channels, quality, output)) return true;
        static std::atomic_flag warned = ATOMIC_FLAG_INIT;
        if (!warned.test_and_set(std::memory_order_relaxed))
            getLogger().log(LogLevel::Warning, "[JPEG] Linux encoder failed; falling back to stb_image_write");
    }
#endif
#if defined(_WIN32)
    if (channels == 3 || channels == 4) {
        if (encodeJpegWindows(pixels, width, height, channels, quality, output)) return true;
        static std::atomic_flag warned = ATOMIC_FLAG_INIT;
        if (!warned.test_and_set(std::memory_order_relaxed))
            getLogger().log(LogLevel::Warning, "[JPEG] Windows encoder failed; falling back to stb_image_write");
    }
#endif
    struct Sink { std::vector<unsigned char>& bytes; bool failed = false; } sink{output};
    const int result = stbi_write_jpg_to_func(
        [](void* context, void* data, int size) noexcept {
            auto& sink = *static_cast<Sink*>(context);
            if (sink.failed) return;
            auto* bytes = static_cast<unsigned char*>(data);
            try { sink.bytes.insert(sink.bytes.end(), bytes, bytes + size); }
            catch (...) { sink.failed = true; }
        }, &sink, width, height, channels, pixels, quality);
    if (sink.failed) { output.clear(); throw std::bad_alloc(); }
    if (!result) output.clear();
    return !output.empty();
}
} // namespace trussc::internal
