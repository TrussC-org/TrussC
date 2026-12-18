#include <TrussC.h>
#include <tc/gpu/detail/tcTexturePixels.h>
#include "../../common/tcCoreTest.h"
#include "../../common/tcDisplayTest.h"
#include <cmath>
#include <cstdio>
#include <cstring>

#include <cstdlib>
#include <new>

namespace {
thread_local bool trackArrays = false;
thread_local size_t trackedArrayBytes = 0;
}
// Isolated by own-binary: count only CPU pixel arrays during rejection probes.
void* operator new[](size_t size) {
    if (trackArrays) trackedArrayBytes += size;
    if (void* p = std::malloc(size ? size : 1)) return p;
    throw std::bad_alloc();
}
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete[](void* p, size_t) noexcept { std::free(p); }

using namespace tc;
namespace {
int failures = 0;
bool completed = false;
void check(bool ok, const char* label) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
Pixels makePixels(int channels, bool floating) {
    Pixels pixels;
    pixels.allocate(4, 2, channels, floating ? PixelFormat::F32 : PixelFormat::U8);
    for (size_t i = 0; i < size_t(8 * channels); ++i) {
        if (floating) pixels.getDataF32()[i] = float(i % channels + 1) / 4.0f;
        else pixels.getData()[i] = static_cast<unsigned char>(32 * (i % channels + 1));
    }
    return pixels;
}
sg_pixel_format expectedFormat(int channels, bool floating) {
    if (floating) return channels == 1 ? SG_PIXELFORMAT_R32F : channels == 2 ? SG_PIXELFORMAT_RG32F : SG_PIXELFORMAT_RGBA32F;
    return channels == 1 ? SG_PIXELFORMAT_R8 : channels == 2 ? SG_PIXELFORMAT_RG8 : SG_PIXELFORMAT_RGBA8;
}
void checkMetadata(const Texture& texture, int channels, bool floating) {
    check(texture.getPixelFormat() == expectedFormat(channels, floating), "format matches component type and channel count");
    check(texture.getChannels() == (channels == 3 ? 4 : channels), "GPU channel count matches format");
}
template<class F> void checkNoPixelAllocation(F operation, const char* label) {
    trackedArrayBytes = 0;
    trackArrays = true;
    operation();
    trackArrays = false;
    check(trackedArrayBytes == 0, label);
}
void checkHeadless() {
    Pixels rgb = makePixels(3, false);
    checkNoPixelAllocation([&] {
        Texture texture;
        texture.allocate(rgb);
    }, "headless Immutable RGB allocation does not expand pixels");
    for (bool floating : {false, true}) {
        Pixels source = makePixels(3, floating);
        // Simulate a platform where RGB fits but expanded RGBA does not.
        Pixels rejected = internal::expandTextureRGB(source, source.getTotalBytes());
        check(!rejected.isAllocated(), "expanded destination byte limit rejects conversion");
    }
    size_t count = 0;
    check(internal::pixelBufferCount(16384, 16384, 3, sizeof(float), UINT32_MAX, count),
          "32-bit RGB source representation fits");
    check(!internal::pixelBufferCount(16384, 16384, 4, sizeof(float), UINT32_MAX, count),
          "32-bit RGBA destination representation is rejected");
    for (bool floating : {false, true}) for (int channels = 1; channels <= 4; ++channels) {
        Pixels pixels = makePixels(channels, floating);
        for (auto usage : {TextureUsage::Immutable, TextureUsage::Dynamic, TextureUsage::Stream}) {
            Texture texture;
            texture.allocate(pixels, usage);
            checkMetadata(texture, channels, floating);
            check(!texture.isAllocated(), "headless allocation leaves GPU handles empty");
        }
        if (channels == 3) {
            Pixels rgba = internal::expandTextureRGB(pixels);
            bool matches = rgba.getChannels() == 4 && rgba.getFormat() == pixels.getFormat();
            for (size_t i = 0; i < 8; ++i) for (size_t c = 0; c < 4; ++c) {
                if (floating) matches &= rgba.getDataF32()[4 * i + c] == (c == 3 ? 1.0f : pixels.getDataF32()[3 * i + c]);
                else matches &= rgba.getData()[4 * i + c] == (c == 3 ? 255 : pixels.getData()[3 * i + c]);
            }
            check(matches, "RGB expansion preserves every component and adds opaque alpha");
        }
        check(pixels.getChannels() == channels && pixels.getTotalBytes() == size_t(8 * channels * (floating ? 4 : 1)), "source Pixels stays unchanged");
    }
    for (bool floating : {false, true}) {
        Pixels heights = makePixels(1, floating);
        Pixels gray;
        gray.allocate(heights.getWidth(), heights.getHeight(), 4);
        for (int y = 0; y < heights.getHeight(); ++y) {
            for (int x = 0; x < heights.getWidth(); ++x) {
                gray.setColor(x, y, heights.getColor(x, y));
            }
        }
        bool matches = true;
        const unsigned char expected = floating ? 63 : 32; // U8 conversion truncates 0.25 * 255.
        for (size_t i = 0; i < 8; ++i) {
            for (size_t c = 0; c < 3; ++c) matches &= gray.getData()[4 * i + c] == expected;
            matches &= gray.getData()[4 * i + 3] == 255;
        }
        check(matches, "reference grayscale expansion replicates R into RGB with opaque alpha");
    }
    Pixels hdr = makePixels(3, true);
    hdr.getDataF32()[0] = -2.0f;
    hdr.getDataF32()[1] = 8.0f;
    Pixels expanded = internal::expandTextureRGB(hdr);
    check(expanded.getDataF32()[0] == -2.0f && expanded.getDataF32()[1] == 8.0f, "RGB expansion preserves HDR values");
}
class TexturePixelsApp : public App {
    void expectPixels(const Texture& texture, const Pixels& source) {
        const bool floating = source.isFloat();
        const int channels = source.getChannels();
        Fbo target;
        target.allocate(4, 2, 1, floating ? TextureFormat::RGBA32F : TextureFormat::RGBA8);
        target.begin(0, 0, 0, 0);
        setBlendMode(BlendMode::Disabled);
        setColor(1.0f);
        texture.draw(0, 0);
        target.end();
        Pixels output;
        bool read = floating ? target.readPixelsFloat(output) : target.readPixels(output);
        check(read, "GPU readback succeeds");
        if (!read) return;
        bool matches = true;
        for (size_t i = 0; i < 8; ++i) for (size_t c = 0; c < 4; ++c) {
            float expected = c == 3 ? 1.0f : 0.0f;
            if (c < size_t(channels)) expected = floating ? source.getDataF32()[i * channels + c] : source.getData()[i * channels + c] / 255.0f;
            const float actual = floating ? output.getDataF32()[4 * i + c] : output.getData()[4 * i + c] / 255.0f;
            matches &= std::abs(actual - expected) < 0.005f;
        }
        check(matches, "sampled components and alpha match input");
    }
public:
    void draw() override {
        if (completed) return;
        for (bool floating : {false, true}) {
            Pixels mismatch;
            mismatch.allocate(32, 32, 3, floating ? PixelFormat::F32 : PixelFormat::U8);
            for (bool mipmaps : {false, true}) {
                Texture texture;
                texture.allocate(4, 2, TextureFormat::RGBA8, TextureUsage::Dynamic, 1, mipmaps ? 3 : 1);
                checkNoPixelAllocation([&] { texture.loadData(mismatch); },
                                       "mismatched RGB update does not expand pixels");
            }
            Pixels oversized;
            oversized.allocate(sg_query_limits().max_image_size_2d + 1, 1, 3,
                               floating ? PixelFormat::F32 : PixelFormat::U8);
            Texture rejected;
            checkNoPixelAllocation([&] { rejected.allocate(oversized); },
                                   "oversized Immutable RGB allocation does not expand pixels");
            check(!rejected.isAllocated(), "oversized RGB texture remains unallocated");
        }
        for (bool floating : {false, true}) for (int channels = 1; channels <= 4; ++channels) {
            Pixels pixels = makePixels(channels, floating);
            for (auto usage : {TextureUsage::Immutable, TextureUsage::Dynamic, TextureUsage::Stream}) {
                for (bool mipmaps : {false, true}) {
                    Texture texture;
                    texture.setFilter(TextureFilter::Nearest);
                    texture.allocate(pixels, usage, mipmaps);
                    checkMetadata(texture, channels, floating);
                    check(texture.isAllocated(), "GPU allocation succeeds");
                    if (usage != TextureUsage::Immutable) texture.loadData(pixels);
                    expectPixels(texture, pixels);
                }
            }
            Image image;
            image.getTexture().setFilter(TextureFilter::Nearest);
            image.allocate(4, 2, channels);
            image.getPixels() = pixels.clone();
            image.setUsage(TextureUsage::Immutable);
            checkMetadata(image.getTexture(), channels, floating);
            expectPixels(image.getTexture(), pixels);
            image.setUsage(TextureUsage::Dynamic);
            // Upload changed data, so a no-op Image::update cannot pass.
            if (floating) image.getPixels().getDataF32()[0] = 0.75f;
            else image.getPixels().getData()[0] = 192;
            pixels = image.getPixels().clone();
            image.setDirty();
            image.update();
            expectPixels(image.getTexture(), pixels);
        }
        completed = true;
        exitApp();
    }
};
} // namespace
TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--gpu-check") == 0) {
        WindowSettings settings;
        settings.setSize(32, 32);
        settings.setHighDpi(false);
        settings.setResourcePoolSize(2048);
        return tcCoreTest::runDisplayTest<TexturePixelsApp>(settings, failures, [] { check(completed, "all GPU cases completed"); });
    }
    checkHeadless();
    std::printf("GPU readback requires --gpu-check and a display\n");
    return failures ? 1 : 0;
}
