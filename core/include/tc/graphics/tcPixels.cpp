// =============================================================================
// tcPixels.cpp - Pixels implementation (requires TrussC.h for getDataPath)
// =============================================================================

#include "TrussC.h"
#include "impl/tcImageDecode.h"
#include "impl/tcJpegDecode.h"
#include "impl/tcJpegEncode.h"
#include <atomic>
#include <array>
#include <bit>
#include <climits>
#include <cstdint>
#include <new>
#ifdef __EMSCRIPTEN__
#include <emscripten/console.h>
#endif
#include "stb/stb_image_write.h"

namespace trussc {

namespace internal {
namespace {
std::atomic<int> imageDecodeLimit{0};
std::atomic<uint64_t> imageDecodeRejections{0};
thread_local ImageDecodeAllocationScope* imageDecodeAllocation = nullptr;
thread_local int64_t imageDecodeFailAfter = -1;
thread_local size_t imageDecodeAllocationAttempts = 0;
thread_local size_t imageDecodeLargestAllocation = 0;
}
void recordImageDecodeLimit(int axis) { imageDecodeLimit.store(axis > 0 ? axis : 0, std::memory_order_relaxed); }
int imageDecodeAxisLimit() {
    const int axis = imageDecodeLimit.load(std::memory_order_relaxed);
    return axis > 0 ? axis : 16384;
}
uint64_t imageDecodeRejectionsForTests() { return imageDecodeRejections.load(std::memory_order_relaxed); }
LoadResult rejectImageDecode(LoadError error, const char* message) {
    if (imageDecodeRejections.fetch_add(1, std::memory_order_relaxed) == 0)
        getLogger().log(LogLevel::Warning, std::string("[Pixels] image rejected: ") + message + "; further rejections are counted");
    return LoadResult::fail(error, message);
}
LoadResult imageDecodeOutOfMemory() noexcept {
    LoadResult result;
    result.error = LoadError::Unknown;
#ifdef __EMSCRIPTEN__
    // Keep reporting allocation-free on Web: Logger's timestamp can allocate.
    emscripten_console_error("[Pixels] image allocation failed");
#else
    try { result.message = "image allocation failed"; } catch (...) {}
    // Never use LogStream here: its noexcept destructor allocates.
    try { getLogger().log(LogLevel::Error, "[Pixels] image allocation failed"); } catch (...) {}
#endif
    return result;
}

LoadResult admitImageDimensions(int64_t width, int64_t height, size_t channels, size_t elementBytes) {
    if (width <= 0 || height <= 0 || channels == 0 || elementBytes == 0)
        return LoadResult::fail(LoadError::DecodeFailed, "invalid image dimensions or format");
    // Bound (gpu): decoded axes must fit the recorded GPU texture limit (16384 when unknown). Overflow rejects the whole image and is counted.
    const int axis = imageDecodeAxisLimit();
    if (width > axis || height > axis)
        return rejectImageDecode(LoadError::TooLarge,
            (std::to_string(width) + "x" + std::to_string(height) +
             " exceeds the GPU limit of " + std::to_string(axis) + " per axis").c_str());
    // Bound (abi): all decoded pixel/channel/element products must fit size_t. Overflow rejects the whole image and is counted.
    const size_t available = std::numeric_limits<size_t>::max();
    if (uint64_t(width) > available / uint64_t(height) ||
        size_t(width) * size_t(height) > available / channels ||
        size_t(width) * size_t(height) * channels > available / elementBytes)
        return rejectImageDecode(LoadError::TooLarge,
            ("pixel store " + std::to_string(width) + "x" + std::to_string(height) +
             " x " + std::to_string(channels) + " channels x " + std::to_string(elementBytes) +
             " bytes exceeds size_t capacity " + std::to_string(available)).c_str());
    return LoadResult::success();
}
ImageDecodeAllocationScope::ImageDecodeAllocationScope() : previous_(imageDecodeAllocation) {
    imageDecodeAllocation = this;
}
ImageDecodeAllocationScope::~ImageDecodeAllocationScope() { imageDecodeAllocation = previous_; }
void failImageDecodeAllocationAfterForTests(int64_t count) {
    imageDecodeFailAfter = count;
    imageDecodeAllocationAttempts = 0;
    imageDecodeLargestAllocation = 0;
}
size_t imageDecodeAllocationAttemptsForTests() { return imageDecodeAllocationAttempts; }
size_t imageDecodeLargestAllocationForTests() { return imageDecodeLargestAllocation; }
bool imageDecodeAllocationAllowed(size_t bytes) {
    if (imageDecodeAllocation) imageDecodeLargestAllocation = std::max(imageDecodeLargestAllocation, bytes);
    if (!imageDecodeAllocation) return true;
    ++imageDecodeAllocationAttempts;
    if (imageDecodeFailAfter < 0) return true;
    if (imageDecodeFailAfter > 0) { --imageDecodeFailAfter; return true; }
    imageDecodeAllocation->failed_ = true;
    return false;
}
void imageDecodeAllocationFailed() {
    if (imageDecodeAllocation) imageDecodeAllocation->failed_ = true;
}
LoadResult readEncodedImage(const fs::path& path, std::unique_ptr<unsigned char[]>& bytes, size_t& length) {
    LoadResult entry;
    auto closeFile = [](FILE* handle) { std::fclose(handle); };
    std::unique_ptr<FILE, decltype(closeFile)> file(openLoadFile(path, "Pixels", entry), closeFile);
    if (!file) return entry;
    std::error_code ec;
    const auto fileLength = fs::file_size(path, ec);
    if (ec) return LoadResult::fail(LoadError::DecodeFailed, "cannot determine encoded image size");
    if (fileLength > SIZE_MAX)
        return LoadResult::fail(LoadError::TooLarge, "encoded image length exceeds size_t capacity");
    if (!fileLength) return LoadResult::fail(LoadError::DecodeFailed, "empty encoded image");
    length = size_t(fileLength);
    ImageDecodeAllocationScope allocation;
    try {
        // One immutable snapshot also prevents a path change between
        // metadata inspection and decoding (including the ImageIO fallback).
        if (imageDecodeAllocationAllowed()) bytes.reset(new (std::nothrow) unsigned char[length]);
        else return imageDecodeOutOfMemory();
        if (!bytes && length) return imageDecodeOutOfMemory();
        if (std::fread(bytes.get(), 1, length, file.get()) != length ||
            std::ferror(file.get()))
            return LoadResult::fail(LoadError::DecodeFailed, "cannot read encoded image");
        if (std::fgetc(file.get()) != EOF)
            return LoadResult::fail(LoadError::DecodeFailed, "encoded image changed while reading");
        return LoadResult::success();
    } catch (const std::bad_alloc&) { return imageDecodeOutOfMemory(); }
}
void* ImageCallbackInput::decode(bool asFloat, int& width, int& height, int& channels) {
    const stbi_io_callbacks callbacks{
        [](void* context, char* output, int requested) {
            auto& input = *static_cast<ImageCallbackInput*>(context);
            // Bound (representation): stb counts input with a 32-bit int; reserve its 128-byte refill buffer.
            const size_t remaining = size_t(INT_MAX) - 128 - input.delivered;
            const size_t available = std::min(size_t(requested), input.length - input.position);
            const size_t count = std::min(available, remaining);
            if (available > remaining) input.limitReached = true;
            input.copyAt(input.source, input.position, output, count);
            input.position += count;
            input.delivered += count;
            return int(count);
        },
        [](void* context, int distance) {
            auto& input = *static_cast<ImageCallbackInput*>(context);
            if (distance < 0) input.position -= std::min(input.position, size_t(-int64_t(distance)));
            else input.position += std::min(input.length - input.position, size_t(distance));
        },
        [](void* context) {
            auto& input = *static_cast<ImageCallbackInput*>(context);
            if (input.delivered == size_t(INT_MAX) - 128 && input.position < input.length)
                input.limitReached = true;
            return int(input.limitReached || input.position == input.length);
        }
    };
    return asFloat ? static_cast<void*>(stbi_loadf_from_callbacks(&callbacks, this, &width, &height, &channels, 3)) :
                     static_cast<void*>(stbi_load_from_callbacks(&callbacks, this, &width, &height, &channels, 4));
}
LoadResult ImageCallbackInput::result(const fs::path& path) const {
    if (!limitReached) return LoadResult::success();
    const auto message = "image input over 2 GiB: stb_image counts input with a 32-bit int: " + pathToDisplayUtf8(path);
    getLogger().log(LogLevel::Error, "[Pixels] " + message);
    return LoadResult::fail(LoadError::TooLarge, message);
}
} // namespace internal

LoadResult Pixels::loadEncoded(const unsigned char* buffer, size_t len, bool asFloat, const fs::path& path) {
    if (!buffer || len == 0)
        return LoadResult::fail(LoadError::DecodeFailed, "invalid encoded image data");
    internal::ImageDecodeAllocationScope allocation;
#if defined(__linux__) && !defined(__ANDROID__)
    if (internal::isJpeg(buffer, len)) {
        internal::JpegDecode jpeg;
        if (!jpeg.open(buffer, len)) {
            if (!jpeg.needsStbFallback())
                return LoadResult::fail(LoadError::DecodeFailed, "libjpeg rejected JPEG header");
        } else {
            const int w = jpeg.width(), h = jpeg.height();
            // Bound (stb parity): JPEG output plus its extra byte and HDR RGB float conversion must fit INT_MAX.
            const uint64_t pixels = uint64_t(w) * uint64_t(h);
            if (pixels > uint64_t(INT_MAX - 1) / (asFloat ? 3 : 4) ||
                (asFloat && pixels > uint64_t(INT_MAX) / 3 / sizeof(float)))
                return LoadResult::fail(LoadError::DecodeFailed, "too large");
            size_t elements = 0;
            if (!internal::pixelBufferCount(w, h, 4, asFloat ? sizeof(float) : 1, SIZE_MAX, elements))
                return LoadResult::fail(LoadError::TooLarge, "decoded pixel storage exceeds size_t capacity");
            std::unique_ptr<unsigned char[]> output(internal::imageDecodeAllocationAllowed(elements)
                ? new (std::nothrow) unsigned char[elements] : nullptr);
            if (!output) return internal::imageDecodeOutOfMemory();
            if (!jpeg.decode(output.get(), elements))
                return LoadResult::fail(LoadError::DecodeFailed, "libjpeg rejected JPEG data");
            if (asFloat) {
                std::unique_ptr<float[]> linear(internal::imageDecodeAllocationAllowed(elements * sizeof(float))
                    ? new (std::nothrow) float[elements] : nullptr);
                if (!linear) return internal::imageDecodeOutOfMemory();
                // Match stb's default LDR-to-HDR gamma conversion and opaque alpha.
                for (size_t i = 0; i < elements; ++i)
                    linear[i] = i % 4 == 3 ? 1.0f : std::pow(output[i] / 255.0f, 2.2f);
                data_ = linear.release();
            } else data_ = output.release();
            width_ = w;
            height_ = h;
            channels_ = 4;
            format_ = asFloat ? PixelFormat::F32 : PixelFormat::U8;
            allocated_ = true;
            return LoadResult::success();
        }
    }
#endif
    int decodedW = 0, decodedH = 0, decodedChannels = 0;
    using Decoded = std::unique_ptr<void, decltype(&stbi_image_free)>;
    Decoded decoded(nullptr, &stbi_image_free);
    if (len <= INT_MAX) {
        decoded.reset(asFloat ? static_cast<void*>(stbi_loadf_from_memory(buffer, int(len), &decodedW, &decodedH, &decodedChannels, 3)) :
                                static_cast<void*>(stbi_load_from_memory(buffer, int(len), &decodedW, &decodedH, &decodedChannels, 4)));
    } else {
        internal::ImageCallbackInput input{buffer, len, [](const void* data, size_t position, char* output, size_t count) {
            std::memcpy(output, static_cast<const unsigned char*>(data) + position, count);
        }};
        decoded.reset(input.decode(asFloat, decodedW, decodedH, decodedChannels));
        auto result = input.result(path);
        if (!result) return result;
    }
    if (allocation.failed()) { decoded.reset(); return internal::imageDecodeOutOfMemory(); }
    if (!decoded) return LoadResult::fail(LoadError::DecodeFailed, stbi_failure_reason() ? stbi_failure_reason() : "decoder rejected image data");
    const int w = decodedW, h = decodedH;
    size_t elements = 0;
    if (!internal::pixelBufferCount(w, h, 4, asFloat ? sizeof(float) : 1, SIZE_MAX, elements))
        return LoadResult::fail(LoadError::TooLarge, "decoded pixel storage exceeds size_t capacity");
    try {
        // Allocate first; publish dimensions and storage only after a full copy.
        const size_t count = elements / 4;
        if (asFloat) {
            std::unique_ptr<float[]> output(internal::imageDecodeAllocationAllowed()
                ? new (std::nothrow) float[count * 4] : nullptr);
            if (!output) { decoded.reset(); return internal::imageDecodeOutOfMemory(); }
            const auto* source = static_cast<const float*>(decoded.get());
            for (size_t i = 0; i < count; ++i) {
                for (size_t c = 0; c < 3; ++c) output[i * 4 + c] = source[i * 3 + c];
                output[i * 4 + 3] = 1.0f;
            }
            data_ = output.release();
        } else {
            std::unique_ptr<unsigned char[]> output(internal::imageDecodeAllocationAllowed()
                ? new (std::nothrow) unsigned char[count * 4] : nullptr);
            if (!output) { decoded.reset(); return internal::imageDecodeOutOfMemory(); }
            std::memcpy(output.get(), decoded.get(), count * 4);
            data_ = output.release();
        }
        width_ = w;
        height_ = h;
        channels_ = 4;
        format_ = asFloat ? PixelFormat::F32 : PixelFormat::U8;
        allocated_ = true;
        return LoadResult::success();
    } catch (const std::bad_alloc&) { decoded.reset(); return internal::imageDecodeOutOfMemory(); }
}
LoadResult Pixels::loadFile(const fs::path& filePath, bool asFloat) {
    clear();
    try {
        const auto path = internal::resolveLoadPath(filePath);
        std::unique_ptr<unsigned char[]> bytes;
        size_t length = 0;
        // Bulk decoder I/O can also report allocation failure through a null
        // result; this host TU enables exception cleanup for validation too.
        auto result = internal::readEncodedImage(path, bytes, length);
        if (!result) return result;
        result = loadEncoded(bytes.get(), length, asFloat, path);
#ifdef __APPLE__
        if (!result && result.error == LoadError::DecodeFailed && !asFloat)
            result = internal::decodePlatformImage(*this, bytes.get(), length);
#endif
        return result;
    } catch (const std::bad_alloc&) {
        return internal::imageDecodeOutOfMemory();
    }
}
LoadResult Pixels::load(const fs::path& path) { return loadFile(path, false); }
LoadResult Pixels::loadHDR(const fs::path& path) { return loadFile(path, true); }
LoadResult Pixels::loadFromMemory(const unsigned char* buffer, int len) try {
    clear();
    if (!buffer || len <= 0)
        return LoadResult::fail(LoadError::DecodeFailed, "invalid encoded image data");
    return loadEncoded(buffer, len, false);
} catch (const std::bad_alloc&) {
    clear();
    return internal::imageDecodeOutOfMemory();
}

static SaveResult imageEncodeCallbackFailure(bool report) noexcept {
    SaveResult failure{SaveError::WriteFailed, {}};
    try {
        failure.message = "Image encoding callback failed";
        if (report) return internal::reportSaveFailure(std::move(failure), "Pixels");
        return failure;
    } catch (...) { return SaveResult{SaveError::WriteFailed, {}}; }
}

SaveResult internal::writePixelsEncoded(std::FILE* file, const Pixels& pixels,
                                        const std::string& ext, const fs::path& path) {
    struct Sink { std::FILE* file; const fs::path& path; SaveResult result; bool failed = false; } sink{file, path, {}};
    auto write = [](void* context, void* data, int size) noexcept {
        auto& sink = *static_cast<Sink*>(context);
        if (sink.failed || !sink.result) return;
        try { sink.result = internal::checkedWriteUnflushed(sink.file, data, size, sink.path); }
        catch (...) { sink.failed = true; }
    };
    const int w = pixels.getWidth(), h = pixels.getHeight(), ch = pixels.getChannels();
    const auto* data = pixels.getData();
    int encoded;
    if (ext == "jpg" || ext == "jpeg") {
        std::vector<unsigned char> bytes;
        try {
            encoded = internal::encodeJpeg(data, w, h, ch, 90, bytes);
            if (encoded) sink.result = internal::checkedWriteUnflushed(file, bytes.data(), bytes.size(), path);
        } catch (...) { sink.failed = true; encoded = 0; }
    }
    else if (ext == "bmp") encoded = stbi_write_bmp_to_func(write, &sink, w, h, ch, data);
    else if (ext == "tga") encoded = stbi_write_tga_to_func(write, &sink, w, h, ch, data);
    else encoded = stbi_write_png_to_func(write, &sink, w, h, ch, data, w * ch);
    if (sink.failed) return imageEncodeCallbackFailure(false);
    if (!sink.result) return sink.result;
    return encoded ? SaveResult::success() : internal::saveFailure(path, "Screenshot encoding failed");
}

SaveResult Pixels::save(const fs::path& path) const {
    if (!allocated_ || !data_ || format_ == PixelFormat::F32)
        return internal::reportSaveFailure(SaveResult::fail(SaveError::WriteFailed,
            "Cannot save empty or floating-point pixels"), "Pixels");
    fs::path savePath;
    auto prepared = internal::prepareOutputPath(path, savePath, "Pixels");
    if (!prepared) return prepared;

    // Encode to memory first: an encode error leaves an existing file
    // untouched. The encoder follows the extension, whatever its case
    // (PNG, JPG/JPEG, BMP, TGA); other extensions use PNG.
    // The file is written under the path as given.
    auto ext = toLower(getFileExtension(savePath));
    // Bound (format): TGA axes are unsigned 16-bit fields; reject dimensions above 65535.
    if (ext == "tga" && (width_ > 65535 || height_ > 65535))
        return internal::reportSaveFailure(internal::saveFailure(savePath,
            "TGA dimensions exceed 65535"), "Pixels");
    struct Encoded { std::vector<unsigned char> bytes; bool failed = false; } encoded;
    auto append = [](void* ctx, void* d, int size) noexcept {
        auto& out = *static_cast<Encoded*>(ctx);
        if (out.failed) return;
        auto* bytes = static_cast<unsigned char*>(d);
        try { out.bytes.insert(out.bytes.end(), bytes, bytes + size); }
        catch (...) { out.failed = true; }
    };
    int result = 0;
    if (ext == "jpg" || ext == "jpeg") {
        try { result = internal::encodeJpeg(static_cast<const unsigned char*>(data_), width_, height_, channels_, 90, encoded.bytes); }
        catch (...) { encoded.failed = true; }
    } else if (ext == "bmp") {
        result = stbi_write_bmp_to_func(append, &encoded, width_, height_, channels_, data_);
    } else if (ext == "tga") {
        result = stbi_write_tga_to_func(append, &encoded, width_, height_, channels_, data_);
    } else {
        // PNG is also the fallback for unrecognized or missing extensions.
        result = stbi_write_png_to_func(append, &encoded, width_, height_, channels_, data_, width_ * channels_);
    }
    // stb's void callback cannot cancel encoding. Discard partial bytes and
    // report only after it returns, without unwinding through its C linkage.
    if (encoded.failed) return imageEncodeCallbackFailure(true);
    if (result == 0 || encoded.bytes.empty())
        return internal::reportSaveFailure(internal::saveFailure(savePath, "Cannot encode image"), "Pixels");
    return internal::atomicWrite(savePath, encoded.bytes.data(), encoded.bytes.size(), "Pixels");
}

// Platform-specific image loader fallback (non-Apple stub)
#ifndef __APPLE__
bool Pixels::loadPlatform(const fs::path& path) {
    if (!internal::checkLoadFile(internal::resolveLoadPath(path), "Pixels")) return false;
    return false;
}
#endif

// =============================================================================
// Image operations: halve / resize / crop / mirror
// =============================================================================
//
// Math is done in linear light for U8 buffers. The convention used by the
// gamma helpers (sRGBToLinear / linearToSRGB above in the header) is gamma
// 2.2 — same as the FBO mipmap downsample shader and the rest of the
// gamma-correct paths. F32 buffers are assumed to already be linear (HDR
// sources, intermediate compute), so no conversion is applied.
//
// "isLinearChannel_(c)" decides whether channel `c` needs sRGB
// decode/encode: only R/G/B of a 3- or 4-channel buffer go through the
// curve; alpha and single-/two-channel buffers (masks, normals, etc.)
// stay linear.

namespace {

// Catmull-Rom bicubic kernel weight at signed distance d. The result is
// undefined outside [-2, 2]; callers are expected to only sample within
// that window. Sum of weights over -1, 0, 1, 2 is exactly 1, so the
// caller can skip normalization.
inline float catmullRomWeight(float d) {
    float a = std::abs(d);
    if (a <= 1.0f) return ((1.5f * a - 2.5f) * a) * a + 1.0f;
    if (a <  2.0f) return (((-0.5f * a) + 2.5f) * a - 4.0f) * a + 2.0f;
    return 0.0f;
}

// sRGB <-> linear conversion (gamma 2.2 approximation), same convention
// as the rest of the gamma-correct pipeline.
struct GammaTables {
    std::array<float, 256> decode;
    std::array<float, 255> encodeThreshold;

    GammaTables() {
        for (size_t i = 0; i < decode.size(); ++i)
            decode[i] = std::pow(static_cast<float>(i) / 255.0f, 2.2f);
        // Find the first float that rounds up at each U8 boundary using
        // the original float pow/multiply expression. Inverting the curve
        // analytically would move some boundaries by a few float ULPs.
        for (size_t i = 0; i < encodeThreshold.size(); ++i) {
            uint32_t lo = 0, hi = std::bit_cast<uint32_t>(1.0f);
            while (lo < hi) {
                uint32_t mid = lo + (hi - lo) / 2;
                float v = std::pow(std::bit_cast<float>(mid), 1.0f / 2.2f) * 255.0f;
                if (v >= static_cast<float>(i) + 0.5f) hi = mid;
                else lo = mid + 1;
            }
            encodeThreshold[i] = std::bit_cast<float>(lo);
        }
    }
};

const GammaTables& gammaTables() {
    static const GammaTables tables;
    return tables;
}

inline float sRGBToLinear(unsigned char s) { return gammaTables().decode[s]; }
inline unsigned char linearToSRGBByte(float v) {
    const auto& thresholds = gammaTables().encodeThreshold;
    // 255 boundaries form a complete binary-search tree. Avoid data-dependent
    // branches at its eight levels, where U8 image noise defeats prediction.
    size_t index = 0;
    for (size_t step = 128; step != 0; step >>= 1)
        index += step * static_cast<size_t>(v >= thresholds[index + step - 1]);
    return static_cast<unsigned char>(index);
}

// For 3- and 4-channel buffers, the R/G/B channels are sRGB-encoded;
// alpha (channel 3 in RGBA) and anything in a single-/two-channel buffer
// (masks, normals, etc.) stays linear.
inline bool isLinearChannel(int channels, int c) {
    if (channels <= 2) return true;
    return c == 3;
}

inline float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// Keep the original arithmetic for opaque RGBA, including F32 HDR values.
// Other channel counts never enter the alpha-weighted path.
bool needsAlphaWeights(const Pixels& pixels) {
    if (pixels.getChannels() != 4) return false;
    const size_t count = size_t(pixels.getWidth()) * pixels.getHeight();
    if (pixels.isFloat()) {
        const auto* data = static_cast<const float*>(pixels.getDataVoid());
        for (size_t i = 0; i < count; ++i) if (data[i * 4 + 3] != 1.0f) return true;
    } else {
        const auto* data = pixels.getData();
        for (size_t i = 0; i < count; ++i) if (data[i * 4 + 3] != 255) return true;
    }
    return false;
}

float premultipliedChannel(const Pixels& pixels, size_t base, int c) {
    if (pixels.isFloat()) {
        const auto* data = static_cast<const float*>(pixels.getDataVoid());
        return c == 3 ? data[base + 3] : data[base + c] * data[base + 3];
    }
    const auto* data = pixels.getData();
    const float alpha = data[base + 3] / 255.0f;
    return c == 3 ? alpha : sRGBToLinear(data[base + c]) * alpha;
}

void storeStraightRGBA(Pixels& pixels, size_t base, const float* rgba) {
    const float alpha = clampf(rgba[3], 0.0f, 1.0f);
    if (pixels.isFloat()) {
        auto* data = static_cast<float*>(pixels.getDataVoid()) + base;
        for (int c = 0; c < 3; ++c)
            data[c] = alpha > 0.0f ? rgba[c] / alpha : 0.0f;
        data[3] = alpha;
        return;
    }
    for (int c = 0; c < 4; ++c) {
        // U8 bicubic lobes can overshoot. Clamp in premultiplied space before
        // division. F32 above preserves HDR and negative RGB values.
        const float value = c == 3 ? alpha :
            (alpha > 0.0f ? clampf(rgba[c], 0.0f, alpha) / alpha : 0.0f);
        pixels.getData()[base + c] = c == 3 ?
            static_cast<unsigned char>(std::lround(value * 255.0f)) : linearToSRGBByte(value);
    }
}

} // anonymous namespace

void Pixels::halve() {
    if (!allocated_) return;
    int newW = std::max(width_ / 2, 1);
    int newH = std::max(height_ / 2, 1);

    Pixels dst;
    dst.allocate(newW, newH, channels_, format_);

    halveInto(dst);
    *this = std::move(dst);
}

// Both normal transforms and image-load mips use the same sampling math.
void Pixels::halveInto(Pixels& dst) const {
    const int newW = dst.width_, newH = dst.height_;
    const bool isF32 = (format_ == PixelFormat::F32);
    const int   ch    = channels_;
    const int   sw    = width_;
    const int   sh    = height_;
    const bool alphaWeighted = needsAlphaWeights(*this);

    auto srcF = static_cast<const float*>(data_);
    auto srcU = static_cast<const unsigned char*>(data_);
    auto dstF = static_cast<float*>(dst.data_);
    auto dstU = static_cast<unsigned char*>(dst.data_);

    for (int y = 0; y < newH; y++) {
        int sy0 = std::min(2 * y,     sh - 1);
        int sy1 = std::min(2 * y + 1, sh - 1);
        for (int x = 0; x < newW; x++) {
            int sx0 = std::min(2 * x,     sw - 1);
            int sx1 = std::min(2 * x + 1, sw - 1);
            if (alphaWeighted) {
                float rgba[4];
                for (int c = 0; c < 4; ++c) {
                    auto fetch = [&](int sx, int sy) {
                        return premultipliedChannel(*this, internal::pixelOffset(sx, sy, sw, 4), c);
                    };
                    rgba[c] = (fetch(sx0, sy0) + fetch(sx1, sy0) +
                               fetch(sx0, sy1) + fetch(sx1, sy1)) * 0.25f;
                }
                storeStraightRGBA(dst, internal::pixelOffset(x, y, newW, 4), rgba);
                continue;
            }
            for (int c = 0; c < ch; c++) {
                const size_t i00 = internal::pixelOffset(sx0, sy0, sw, ch) + c;
                const size_t i01 = internal::pixelOffset(sx1, sy0, sw, ch) + c;
                const size_t i10 = internal::pixelOffset(sx0, sy1, sw, ch) + c;
                const size_t i11 = internal::pixelOffset(sx1, sy1, sw, ch) + c;
                const size_t di  = internal::pixelOffset(x, y, newW, ch) + c;
                if (isF32) {
                    // F32 = already linear, average directly.
                    float avg = (srcF[i00] + srcF[i01] + srcF[i10] + srcF[i11]) * 0.25f;
                    dstF[di] = avg;
                } else {
                    bool linear = isLinearChannel(ch, c);
                    auto fetch = [&](size_t i) -> float {
                        return linear ? srcU[i] / 255.0f : sRGBToLinear(srcU[i]);
                    };
                    float avg = (fetch(i00) + fetch(i01) + fetch(i10) + fetch(i11)) * 0.25f;
                    avg = clampf(avg, 0.0f, 1.0f);
                    dstU[di] = linear ? static_cast<unsigned char>(std::lround(avg * 255.0f))
                                        : linearToSRGBByte(avg);
                }
            }
        }
    }

}

bool internal::ImageLoadAccess::allocate(Pixels& pixels, int width, int height, bool asFloat) {
    size_t count = 0;
    if (!pixelBufferCount(width, height, 4, asFloat ? sizeof(float) : 1, SIZE_MAX, count)) return false;
    void* data = nullptr;
    if (imageDecodeAllocationAllowed(count * (asFloat ? sizeof(float) : 1))) {
        if (asFloat) data = new (std::nothrow) float[count];
        else data = new (std::nothrow) unsigned char[count];
    }
    if (!data) { imageDecodeAllocationFailed(); return false; }
    pixels.clear();
    pixels.data_ = data;
    pixels.width_ = width;
    pixels.height_ = height;
    pixels.channels_ = 4;
    pixels.format_ = asFloat ? PixelFormat::F32 : PixelFormat::U8;
    pixels.allocated_ = true;
    return true;
}

bool internal::ImageLoadAccess::mipLevel(Pixels& destination, const Pixels& source) {
    if (!allocate(destination, std::max(source.width_ / 2, 1),
                  std::max(source.height_ / 2, 1), source.isFloat())) return false;
    source.halveInto(destination);
    return true;
}

void Pixels::crop(int x, int y, int w, int h) {
    if (!allocated_ || w <= 0 || h <= 0) return;

    Pixels dst;
    dst.allocate(w, h, channels_, format_);
    if (!dst.isAllocated()) return;

    const size_t bpp = (format_ == PixelFormat::F32)
                       ? (size_t)channels_ * sizeof(float)
                       : (size_t)channels_;
    auto srcBytes = static_cast<const unsigned char*>(data_);
    auto dstBytes = static_cast<unsigned char*>(dst.data_);

    const int sw = width_;
    const int sh = height_;

    for (int dy = 0; dy < h; dy++) {
        // clamp-to-edge: rows outside the source repeat the nearest in-bounds row.
        int64_t sy = int64_t(y) + dy;
        if (sy < 0) sy = 0;
        else if (sy >= sh) sy = sh - 1;
        for (int dx = 0; dx < w; dx++) {
            int64_t sx = int64_t(x) + dx;
            if (sx < 0) sx = 0;
            else if (sx >= sw) sx = sw - 1;
            std::memcpy(dstBytes + ((size_t)dy * w + dx) * bpp,
                        srcBytes + ((size_t)sy * sw + sx) * bpp,
                        bpp);
        }
    }

    *this = std::move(dst);
}

void Pixels::mirror(bool horizontal, bool vertical) {
    if (!allocated_ || (!horizontal && !vertical)) return;

    const size_t bpp = (format_ == PixelFormat::F32)
                       ? (size_t)channels_ * sizeof(float)
                       : (size_t)channels_;
    auto bytes = static_cast<unsigned char*>(data_);
    std::vector<unsigned char> tmp(bpp);

    if (horizontal) {
        for (int yy = 0; yy < height_; yy++) {
            unsigned char* row = bytes + (size_t)yy * width_ * bpp;
            for (int a = 0, b = width_ - 1; a < b; a++, b--) {
                std::memcpy(tmp.data(),   row + (size_t)a * bpp, bpp);
                std::memcpy(row + (size_t)a * bpp, row + (size_t)b * bpp, bpp);
                std::memcpy(row + (size_t)b * bpp, tmp.data(),   bpp);
            }
        }
    }
    if (vertical) {
        const size_t rowBytes = (size_t)width_ * bpp;
        std::vector<unsigned char> rowTmp(rowBytes);
        for (int a = 0, b = height_ - 1; a < b; a++, b--) {
            std::memcpy(rowTmp.data(),                    bytes + (size_t)a * rowBytes, rowBytes);
            std::memcpy(bytes + (size_t)a * rowBytes,     bytes + (size_t)b * rowBytes, rowBytes);
            std::memcpy(bytes + (size_t)b * rowBytes,     rowTmp.data(),                rowBytes);
        }
    }
}

// One-axis resample helper for Pixels::resize.
//
// Resamples `src` along the X axis only into `dst`. Both buffers must
// match in height and channels; only the widths differ. A U8 source
// can write a linear F32 intermediate, which the Y pass encodes once. Picks
// BoxArea when downscaling (`dstW < srcW`) and Catmull-Rom bicubic when
// upscaling. For U8 buffers, RGB channels run through the gamma 2.2
// curve so the average lives in linear light; alpha and non-RGB buffers
// stay linear.
static void resample1D_X(const Pixels& src, Pixels& dst, bool alphaWeighted) {
    const int sw = src.getWidth();
    const int sh = src.getHeight();
    const int dw = dst.getWidth();
    const int ch = src.getChannels();
    const bool isF32 = src.isFloat();
    const bool downscale = dw < sw;
    const float scale = (float)sw / (float)dw;  // > 1 downscale, < 1 upscale

    const float* srcF = isF32 ? static_cast<const float*>(src.getDataVoid()) : nullptr;
    const unsigned char* srcU = isF32 ? nullptr : static_cast<const unsigned char*>(src.getDataVoid());
    float* dstF = dst.isFloat() ? static_cast<float*>(dst.getDataVoid()) : nullptr;
    unsigned char* dstU = dst.isFloat() ? nullptr : static_cast<unsigned char*>(dst.getDataVoid());

    auto fetchLinear = [&](int y, int x, int c, bool isLinearCh) -> float {
        if (alphaWeighted) return premultipliedChannel(src, ((size_t)y * sw + x) * ch, c);
        if (isF32) return srcF[((size_t)y * sw + x) * ch + c];
        unsigned char v = srcU[((size_t)y * sw + x) * ch + c];
        return isLinearCh ? v / 255.0f : sRGBToLinear(v);
    };
    auto storeLinear = [&](int y, int x, int c, bool isLinearCh, float v) {
        if (dstF) {
            // Preserve the U8 pass's range clipping, without its quantization.
            // F32 sources remain unclipped linear data.
            dstF[((size_t)y * dw + x) * ch + c] = isF32 ? v : clampf(v, 0.0f, 1.0f);
            return;
        }
        if (v < 0.0f) v = 0.0f;
        else if (v > 1.0f) v = 1.0f;
        dstU[((size_t)y * dw + x) * ch + c] = isLinearCh ? static_cast<unsigned char>(std::lround(v * 255.0f))
                                                : linearToSRGBByte(v);
    };

    auto isLinearChannel = [&](int c) -> bool {
        if (ch <= 2) return true;
        return c == 3;  // alpha
    };

    for (int y = 0; y < sh; y++) {
        for (int x = 0; x < dw; x++) {
            for (int c = 0; c < ch; c++) {
                bool linCh = isLinearChannel(c);
                float v = 0.0f;
                if (downscale) {
                    // BoxArea — every source texel inside [startF, endF) contributes
                    // proportional to its overlap with that interval.
                    float startF = x * scale;
                    float endF   = (x + 1) * scale;
                    int startI = (int)std::floor(startF);
                    int endI   = std::min((int)std::ceil(endF), sw);
                    float sum = 0.0f, total = 0.0f;
                    for (int si = startI; si < endI; si++) {
                        float w = std::min(endF, (float)(si + 1)) - std::max(startF, (float)si);
                        if (w <= 0.0f) continue;
                        sum   += fetchLinear(y, si, c, linCh) * w;
                        total += w;
                    }
                    v = (total > 0.0f) ? (sum / total) : fetchLinear(y, std::min(startI, sw - 1), c, linCh);
                } else {
                    // Catmull-Rom bicubic — 4 neighbors of the sub-pixel position
                    // in source space, clamped to source bounds.
                    float center = (x + 0.5f) * scale - 0.5f;
                    int cf = (int)std::floor(center);
                    float t = center - (float)cf;
                    float sum = 0.0f;
                    for (int k = -1; k <= 2; k++) {
                        int si = cf + k;
                        if (si < 0) si = 0;
                        else if (si >= sw) si = sw - 1;
                        sum += fetchLinear(y, si, c, linCh) * catmullRomWeight((float)k - t);
                    }
                    v = sum;
                }
                storeLinear(y, x, c, linCh, v);
            }
        }
    }
}

// One-axis resample helper for Pixels::resize.
//
// Resamples `src` along the Y axis only into `dst`. Mirrors `resample1D_X`;
// only width is shared between buffers, heights differ.
static void resample1D_Y(const Pixels& src, Pixels& dst) {
    const int sw = src.getWidth();
    const int sh = src.getHeight();
    const int dh = dst.getHeight();
    const int ch = src.getChannels();
    const bool isF32 = src.isFloat();
    const bool downscale = dh < sh;
    const float scale = (float)sh / (float)dh;

    const float* srcF = isF32 ? static_cast<const float*>(src.getDataVoid()) : nullptr;
    const unsigned char* srcU = isF32 ? nullptr : static_cast<const unsigned char*>(src.getDataVoid());
    float* dstF = dst.isFloat() ? static_cast<float*>(dst.getDataVoid()) : nullptr;
    unsigned char* dstU = dst.isFloat() ? nullptr : static_cast<unsigned char*>(dst.getDataVoid());

    auto fetchLinear = [&](int y, int x, int c, bool isLinearCh) -> float {
        if (isF32) return srcF[((size_t)y * sw + x) * ch + c];
        unsigned char v = srcU[((size_t)y * sw + x) * ch + c];
        return isLinearCh ? v / 255.0f : sRGBToLinear(v);
    };
    auto storeLinear = [&](int y, int x, int c, bool isLinearCh, float v) {
        if (dstF) {
            dstF[((size_t)y * sw + x) * ch + c] = v;
            return;
        }
        if (v < 0.0f) v = 0.0f;
        else if (v > 1.0f) v = 1.0f;
        dstU[((size_t)y * sw + x) * ch + c] = isLinearCh ? static_cast<unsigned char>(std::lround(v * 255.0f))
                                                : linearToSRGBByte(v);
    };

    auto isLinearChannel = [&](int c) -> bool {
        if (ch <= 2) return true;
        return c == 3;
    };

    for (int y = 0; y < dh; y++) {
        for (int c = 0; c < ch; c++) {
            // weights / indices for this destination row, reused across all x.
            int wIndex[4];
            float wValue[4];
            int wCount = 0;
            float startF = 0.0f, endF = 0.0f;

            if (downscale) {
                startF = y * scale;
                endF   = (y + 1) * scale;
            } else {
                float center = (y + 0.5f) * scale - 0.5f;
                int cf = (int)std::floor(center);
                float t = center - (float)cf;
                for (int k = -1; k <= 2; k++) {
                    int si = cf + k;
                    if (si < 0) si = 0;
                    else if (si >= sh) si = sh - 1;
                    wIndex[wCount] = si;
                    wValue[wCount] = catmullRomWeight((float)k - t);
                    wCount++;
                }
            }

            for (int x = 0; x < sw; x++) {
                bool linCh = isLinearChannel(c);
                float v = 0.0f;
                if (downscale) {
                    int startI = (int)std::floor(startF);
                    int endI   = std::min((int)std::ceil(endF), sh);
                    float sum = 0.0f, total = 0.0f;
                    for (int si = startI; si < endI; si++) {
                        float w = std::min(endF, (float)(si + 1)) - std::max(startF, (float)si);
                        if (w <= 0.0f) continue;
                        sum   += fetchLinear(si, x, c, linCh) * w;
                        total += w;
                    }
                    v = (total > 0.0f) ? (sum / total) : fetchLinear(std::min(startI, sh - 1), x, c, linCh);
                } else {
                    float sum = 0.0f;
                    for (int k = 0; k < wCount; k++) {
                        sum += fetchLinear(wIndex[k], x, c, linCh) * wValue[k];
                    }
                    v = sum;
                }
                storeLinear(y, x, c, linCh, v);
            }
        }
    }
}

void Pixels::resize(int newW, int newH) {
    if (!allocated_ || newW <= 0 || newH <= 0) return;
    if (newW == width_ && newH == height_) return;

    // 2-pass separable: horizontal first into an intermediate of size
    // (newW x height_), then vertical into the final (newW x newH).
    // Keep linear floats between passes, without U8 rounding.
    Pixels intermediate;
    intermediate.allocate(newW, height_, channels_, PixelFormat::F32);
    if (!intermediate.isAllocated()) return;
    const bool alphaWeighted = needsAlphaWeights(*this);
    resample1D_X(*this, intermediate, alphaWeighted);

    Pixels final;
    final.allocate(newW, newH, channels_, format_);
    if (!final.isAllocated()) return;
    if (alphaWeighted) {
        // The intermediate stays premultiplied and linear through both axes.
        Pixels linear;
        linear.allocate(newW, newH, 4, PixelFormat::F32);
        if (!linear.isAllocated()) return;
        resample1D_Y(intermediate, linear);
        const auto* data = static_cast<const float*>(linear.getDataVoid());
        for (size_t base = 0; base < size_t(newW) * newH * 4; base += 4)
            storeStraightRGBA(final, base, data + base);
    } else {
        resample1D_Y(intermediate, final);
    }

    *this = std::move(final);
}

} // namespace trussc
