#include "impl/tcJpegEncode.h"

#if defined(__linux__) && !defined(__ANDROID__)
#include <cstddef>
#include <cstdio>
#include <csetjmp>
#include <new>
#include <jpeglib.h>

namespace trussc::internal {
namespace {
// State is outside the setjmp function's automatic locals, so mutations made
// by libjpeg remain defined after longjmp. Cleanup also covers vector throws.
struct Encoder {
    struct Error { jpeg_error_mgr manager; std::jmp_buf jump; } error{};
    jpeg_compress_struct info{};
    struct Destination {
        jpeg_destination_mgr manager{};
        Encoder* owner = nullptr;
        JOCTET buffer[16384];
    } destination;
    std::vector<unsigned char>& output;
    bool allocationFailed = false;
    explicit Encoder(std::vector<unsigned char>& bytes) : output(bytes) {
        info.err = jpeg_std_error(&error.manager);
        error.manager.error_exit = [](j_common_ptr info) noexcept {
            std::longjmp(reinterpret_cast<Error*>(info->err)->jump, 1);
        };
        error.manager.emit_message = [](j_common_ptr, int) noexcept {};
        destination.owner = this;
        destination.manager.init_destination = [](j_compress_ptr info) noexcept {
            auto* dest = reinterpret_cast<Destination*>(info->dest);
            dest->manager.next_output_byte = dest->buffer;
            dest->manager.free_in_buffer = sizeof(dest->buffer);
        };
        destination.manager.empty_output_buffer = [](j_compress_ptr info) noexcept -> boolean {
            auto* dest = reinterpret_cast<Destination*>(info->dest);
            if (!dest->owner->append(sizeof(dest->buffer))) return FALSE;
            dest->manager.next_output_byte = dest->buffer;
            dest->manager.free_in_buffer = sizeof(dest->buffer);
            return TRUE;
        };
        destination.manager.term_destination = [](j_compress_ptr info) noexcept {
            auto* dest = reinterpret_cast<Destination*>(info->dest);
            dest->owner->append(sizeof(dest->buffer) - dest->manager.free_in_buffer);
        };
    }
    bool append(size_t count) noexcept {
        try { output.insert(output.end(), destination.buffer, destination.buffer + count); }
        catch (...) { allocationFailed = true; }
        return !allocationFailed;
    }
    ~Encoder() { jpeg_destroy_compress(&info); }
    bool encode(const unsigned char* pixels, int width, int height, int channels, int quality) {
        if (setjmp(error.jump)) return false;
        jpeg_create_compress(&info);
        info.dest = &destination.manager;
        info.image_width = width;
        info.image_height = height;
        info.input_components = channels;
        info.in_color_space = channels == 4 ? JCS_EXT_RGBA : JCS_RGB;
        jpeg_set_defaults(&info);
        // Match stb's quality-zero default and quality clamping.
        jpeg_set_quality(&info, quality == 0 ? 90 : quality, TRUE);
        info.optimize_coding = FALSE;
        jpeg_start_compress(&info, TRUE);
        while (info.next_scanline < info.image_height) {
            auto* row = const_cast<JSAMPLE*>(pixels + size_t(info.next_scanline) * width * channels);
            if (jpeg_write_scanlines(&info, &row, 1) != 1) return false;
        }
        jpeg_finish_compress(&info);
        return true;
    }
};
}
bool encodeJpegLinux(const unsigned char* pixels, int width, int height, int channels,
                     int quality, std::vector<unsigned char>& output) {
    Encoder encoder(output);
    const bool result = encoder.encode(pixels, width, height, channels, quality);
    if (encoder.allocationFailed) { output.clear(); throw std::bad_alloc(); }
    if (!result) output.clear();
    return result && !output.empty();
}
} // namespace trussc::internal
#endif
