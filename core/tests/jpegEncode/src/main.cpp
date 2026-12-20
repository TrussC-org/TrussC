#include <TrussC.h>
#include "impl/tcJpegEncode.h"
#include "tc/utils/tcFileIO.h"
#include "stb/stb_image.h"
#include "stb/stb_image_write.h"
#include "../../common/tcCoreTest.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#if defined(_WIN32)
#include <objbase.h>
#include <thread>
#endif

namespace {
int failures = 0;
void check(const char* label, bool ok) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
std::vector<unsigned char> image(int width, int height, int channels) {
    std::vector<unsigned char> pixels(size_t(width)*height*channels);
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        auto* p = pixels.data() + (size_t(y)*width+x)*channels;
        p[0] = 30 + x*120/width;
        if (channels > 1) p[1] = channels == 2 ? x % 256 : 50 + y*100/height;
        if (channels > 2) p[2] = 100;
        if (channels == 4) p[3] = (x+y) % 256;
    }
    return pixels;
}
void roundTrip(int channels, int quality) {
    const auto pixels = image(64, 48, channels);
    std::vector<unsigned char> bytes{1, 2, 3};
    check("encode succeeds", tc::internal::encodeJpeg(pixels.data(), 64, 48, channels, quality, bytes));
#if defined(_WIN32)
    if (channels == 3 || channels == 4) {
        std::vector<unsigned char> native{1, 2, 3};
        check("WIC encodes directly", tc::internal::encodeJpegWindows(
            pixels.data(), 64, 48, channels, quality, native));
        check("entry uses WIC output", bytes == native);
    }
#endif
    tc::Pixels decoded;
    check("JPEG decodes", bool(decoded.loadFromMemory(bytes.data(), int(bytes.size()))));
    check("dimensions preserved", decoded.getWidth() == 64 && decoded.getHeight() == 48);
    int largestError = 0;
    if (decoded.getWidth() == 64 && decoded.getHeight() == 48) {
        for (size_t i = 0; i < 64*48; ++i) for (int c = 0; c < 3; ++c) {
            const int expected = pixels[i*channels + (channels < 3 ? 0 : c)];
            largestError = (std::max)(largestError, std::abs(expected - decoded.getData()[i*4+c]));
        }
    }
    check("pixel error <= 15 at q60/q90 (alpha ignored)", largestError <= 15);
    // SOF0 is baseline; SOF2 would indicate progressive output.
    bool baseline = false, progressive = false;
    for (size_t i = 0; i+1 < bytes.size(); ++i) if (bytes[i] == 0xff) {
        baseline |= bytes[i+1] == 0xc0;
        progressive |= bytes[i+1] == 0xc2;
    }
    check("baseline JPEG", baseline && !progressive);
}
#if defined(_WIN32)
void windowsChecks() {
    // A fresh Writer/MCP-style worker must leave COM uninitialized after encoding.
    std::thread([] {
        roundTrip(3, 60);
        roundTrip(4, 90);
        const HRESULT status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        check("WIC balances COM on a fresh worker", status == S_OK);
        if (SUCCEEDED(status)) CoUninitialize();
    }).join();
    for (DWORD mode : {DWORD(COINIT_MULTITHREADED), DWORD(COINIT_APARTMENTTHREADED)}) {
        std::thread([mode] {
            const HRESULT status = CoInitializeEx(nullptr, mode);
            check("worker initializes COM apartment", status == S_OK);
            if (FAILED(status)) return;
            roundTrip(3, 0);
            roundTrip(4, 60);
            const HRESULT probe = CoInitializeEx(nullptr, mode);
            check("WIC preserves caller's COM apartment", probe == S_FALSE);
            if (SUCCEEDED(probe)) CoUninitialize();
            CoUninitialize();
            const DWORD otherMode = mode == COINIT_MULTITHREADED
                ? COINIT_APARTMENTTHREADED : COINIT_MULTITHREADED;
            const HRESULT after = CoInitializeEx(nullptr, otherMode);
            check("WIC leaves no extra COM initialization", after == S_OK);
            if (SUCCEEDED(after)) CoUninitialize();
        }).join();
    }
    const auto pixels = image(64, 48, 4);
    for (const auto& qualities : {std::pair{0, 90}, std::pair{-1, 1}, std::pair{101, 100}}) {
        std::vector<unsigned char> actual, expected;
        check("WIC quality encodes", tc::internal::encodeJpegWindows(
            pixels.data(), 64, 48, 4, qualities.first, actual));
        check("WIC reference quality encodes", tc::internal::encodeJpegWindows(
            pixels.data(), 64, 48, 4, qualities.second, expected));
        check("WIC quality default and clamping match stb", actual == expected);
    }
    std::vector<unsigned char> bytes{1, 2, 3};
    check("WIC rejects non-RGB input", !tc::internal::encodeJpegWindows(
        pixels.data(), 64, 48, 2, 90, bytes) && bytes.empty());
}
#endif
void saveChecks() {
    tc::Pixels pixels;
    pixels.allocate(64, 48, 4);
    const auto source = image(64, 48, 4);
    std::memcpy(pixels.getData(), source.data(), source.size());
    std::vector<unsigned char> expected;
    tc::internal::encodeJpeg(source.data(), 64, 48, 4, 90, expected);
    const auto path = tc::fs::temp_directory_path() / "tc-jpeg-encode-test.jpg";
    auto matches = [&] {
        std::ifstream file(path, std::ios::binary);
        const std::vector<unsigned char> bytes((std::istreambuf_iterator<char>(file)), {});
        return bytes == expected;
    };
    check("Pixels::save succeeds", bool(pixels.save(path)));
    check("Pixels::save uses entry at q90", matches());
    auto* file = std::fopen(path.string().c_str(), "wb");
    check("writer test opens file", file != nullptr);
    if (file) {
        check("writePixelsEncoded succeeds", bool(tc::internal::writePixelsEncoded(file, pixels, "jpg", path)));
        std::fclose(file);
        check("writePixelsEncoded uses entry at q90", matches());
    }
    tc::fs::remove(path);
}
void benchmark() {
    const auto pixels = image(1920, 1080, 4);
    for (int quality : {60, 90}) for (bool platform : {false, true}) {
        std::vector<double> samples;
        for (int i = 0; i < 42; ++i) {
            std::vector<unsigned char> bytes;
            const auto begin = std::chrono::steady_clock::now();
            if (platform) tc::internal::encodeJpeg(pixels.data(), 1920, 1080, 4, quality, bytes);
            else stbi_write_jpg_to_func([](void* ctx, void* data, int count) {
                auto& output = *static_cast<std::vector<unsigned char>*>(ctx);
                auto* p = static_cast<unsigned char*>(data);
                output.insert(output.end(), p, p+count);
            }, &bytes, 1920, 1080, 4, pixels.data(), quality);
            const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now()-begin).count();
            if (i >= 2) samples.push_back(ms);
        }
        std::sort(samples.begin(), samples.end());
        std::printf("1920x1080 RGBA q%d %s median of 40: %.3f ms\n", quality,
            platform ? "internal entry" : "stb before", (samples[19]+samples[20])/2);
    }
}
}
TC_CORE_TEST_MAIN(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--benchmark") { benchmark(); return 0; }
    saveChecks();
    for (int channels : {1, 2, 3, 4}) for (int quality : {60, 90}) roundTrip(channels, quality);
#if defined(_WIN32)
    windowsChecks();
#endif
#if defined(__linux__) && !defined(__ANDROID__)
    // libjpeg's JPEG_MAX_DIMENSION is 65500; baseline JPEG's field supports
    // 65535. This valid wide image naturally exercises the stb fallback.
    const auto pixels = image(65501, 1, 4);
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::vector<unsigned char> bytes;
        check("platform rejects width beyond libjpeg limit", !tc::internal::encodeJpegLinux(pixels.data(), 65501, 1, 4, 90, bytes));
        check("entry falls back successfully", tc::internal::encodeJpeg(pixels.data(), 65501, 1, 4, 90, bytes));
        int width = 0, height = 0, channels = 0;
        auto* decoded = stbi_load_from_memory(bytes.data(), int(bytes.size()), &width, &height, &channels, 4);
        check("fallback JPEG decodes at expected dimensions", decoded && width == 65501 && height == 1);
        stbi_image_free(decoded);
    }
#endif
    return failures ? 1 : 0;
}
