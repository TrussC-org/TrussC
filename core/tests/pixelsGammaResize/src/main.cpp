#include <TrussC.h>
#include "../../common/tcCoreTest.h"
#include <cstdio>
#include <cstring>
#include <random>
#include <thread>

using namespace tc;

namespace {
int failures = 0;
void check(bool ok, const char* label) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", label);
    if (!ok) ++failures;
}
float decode(unsigned char v, int channels, int c) {
    float f = v / 255.0f;
    return channels >= 3 && c < 3 ? std::pow(f, 2.2f) : f;
}
unsigned char encode(float f, int channels, int c) {
    f = std::clamp(f, 0.0f, 1.0f);
    if (channels >= 3 && c < 3) f = std::pow(f, 1.0f / 2.2f);
    return static_cast<unsigned char>(std::lround(f * 255.0f));
}
float kernel(float d) {
    float a = std::abs(d);
    if (a <= 1.0f) return ((1.5f * a - 2.5f) * a) * a + 1.0f;
    if (a < 2.0f) return (((-0.5f * a) + 2.5f) * a - 4.0f) * a + 2.0f;
    return 0;
}
template<class Fetch>
float resample(int pos, int count, int destCount, Fetch fetch) {
    float scale = float(count) / float(destCount);
    float sum = 0;
    if (destCount < count) {
        float start = pos * scale, end = (pos + 1) * scale, total = 0;
        for (int i = int(std::floor(start)); i < std::min(int(std::ceil(end)), count); ++i) {
            float weight = std::min(end, float(i + 1)) - std::max(start, float(i));
            if (weight <= 0) continue;
            sum += fetch(i) * weight;
            total += weight;
        }
        return sum / total;
    }
    float center = (pos + 0.5f) * scale - 0.5f;
    int cf = int(std::floor(center));
    float t = center - float(cf);
    for (int k = -1; k <= 2; ++k)
        sum += fetch(std::clamp(cf + k, 0, count - 1)) * kernel(float(k) - t);
    return sum;
}
void testPixels() {
    bool identical = true;
    // Every U8 value paired with every other RGB value, with opaque alpha.
    Pixels pairs;
    pairs.allocate(512, 512, 4);
    for (int a = 0; a < 256; ++a) for (int b = 0; b < 256; ++b)
        for (int y = 0; y < 2; ++y) for (int c = 0; c < 4; ++c) {
            size_t i = (size_t(2 * a + y) * 512 + 2 * b) * 4 + c;
            pairs.getData()[i] = static_cast<unsigned char>(c == 3 ? 255 : a);
            pairs.getData()[i + 4] = static_cast<unsigned char>(c == 3 ? 255 : b);
        }
    Pixels resized = pairs.clone();
    resized.resize(256,512);
    pairs.halve();
    bool resizePairsOK = true;
    for (int a = 0; a < 256; ++a) for (int b = 0; b < 256; ++b)
        for (int c = 0; c < 4; ++c) {
            float av = c == 3 ? 1.0f : decode(a, 4, c), bv = c == 3 ? 1.0f : decode(b, 4, c);
            auto expected = encode((av + bv + av + bv) * 0.25f, 4, c);
            for (int row=0;row<2;++row)
                resizePairsOK &= resized.getData()[(size_t(2*a+row)*256+b)*4+c] == encode((av+bv)/2.0f,4,c);
            identical &= pairs.getData()[(size_t(a) * 256 + b) * 4 + c] == expected;
        }
    check(identical, "halve: exhaustive U8 pairs equal old pow path");
    check(resizePairsOK, "resize: exhaustive U8 pairs equal one-axis old pow path");
    std::mt19937 random(1360);
    bool resizeOK = true, halveOK = true, floatOK = true, floatHalveOK = true;
    for (int ch = 1; ch <= 4; ++ch) {
        Pixels source;
        source.allocate(17, 13, ch);
        for (size_t i = 0; i < size_t(17 * 13 * ch); ++i) source.getData()[i] = random() & 255;
        if (ch == 4) for (int i = 0; i < 17*13; ++i) source.getData()[i*4+3] = 255;
        Pixels half = source.clone(); half.halve();
        for (int y = 0; y < 6; ++y) for (int x = 0; x < 8; ++x) for (int c = 0; c < ch; ++c) {
            auto f = [&](int dx, int dy) { return decode(source.getData()[((y*2+dy)*17+x*2+dx)*ch+c],ch,c); };
            halveOK &= half.getData()[(y*8+x)*ch+c] == encode((f(0,0)+f(1,0)+f(0,1)+f(1,1))*0.25f,ch,c);
        }
        for (auto size : {std::pair{9, 7}, {31, 23}, {9, 23}, {31, 7}, {1, 1}, {17, 29}, {29, 13}}) {
            int dw = size.first, dh = size.second;
            std::vector<float> mid(size_t(dw * 13 * ch));
            for (int y = 0; y < 13; ++y) for (int x = 0; x < dw; ++x) for (int c = 0; c < ch; ++c)
                mid[(y*dw+x)*ch+c] = std::clamp(resample(x,17,dw,[&](int i) {return decode(source.getData()[(y*17+i)*ch+c],ch,c);}),0.0f,1.0f);
            Pixels actual = source.clone(); actual.resize(dw,dh);
            for (int y = 0; y < dh; ++y) for (int x = 0; x < dw; ++x) for (int c = 0; c < ch; ++c) {
                float f = resample(y,13,dh,[&](int i) {return mid[(i*dw+x)*ch+c];});
                resizeOK &= actual.getData()[(y*dw+x)*ch+c] == encode(f,ch,c);
            }
            Pixels linear; linear.allocate(17,13,ch,PixelFormat::F32);
            auto data = static_cast<float*>(linear.getDataVoid());
            for (int i = 0; i < 17*13*ch; ++i) data[i] = (float(source.getData()[i])-64.0f)/100.0f;
            if (ch == 4) for (int i = 0; i < 17*13; ++i) data[i*4+3] = 1.0f;
            Pixels linearHalf = linear.clone();
            linearHalf.halve();
            const auto* halfData = static_cast<const float*>(linearHalf.getDataVoid());
            for (int y = 0; y < 6; ++y) for (int x = 0; x < 8; ++x) for (int c = 0; c < ch; ++c) {
                auto fetch = [&](int dx, int dy) { return data[((y*2+dy)*17+x*2+dx)*ch+c]; };
                float expected = (fetch(0,0)+fetch(1,0)+fetch(0,1)+fetch(1,1))*0.25f;
                floatHalveOK &= std::memcmp(&expected, halfData+(y*8+x)*ch+c, sizeof(float)) == 0;
            }
            for (int y = 0; y < 13; ++y) for (int x = 0; x < dw; ++x) for (int c = 0; c < ch; ++c)
                mid[(y*dw+x)*ch+c] = resample(x,17,dw,[&](int i) {return data[(y*17+i)*ch+c];});
            linear.resize(dw,dh); data=static_cast<float*>(linear.getDataVoid());
            for (int y = 0; y < dh; ++y) for (int x = 0; x < dw; ++x) for (int c = 0; c < ch; ++c) {
                float expected=resample(y,13,dh,[&](int i) {return mid[(i*dw+x)*ch+c];});
                floatOK &= std::memcmp(&expected, data+(y*dw+x)*ch+c, sizeof(float)) == 0;
            }
        }
    }
    check(halveOK,"halve: random RGB, opaque RGBA and linear masks equal old pow path");
    check(resizeOK,"resize: up/down/mixed/odd sizes equal pow with float intermediate");
    check(floatHalveOK,"halve: F32 non-RGBA and opaque HDR RGBA remain byte-identical");
    check(floatOK,"resize: F32 remains byte-identical, including opaque HDR RGB outside 0..1");
}
void testFloatAlphaRange() {
    for (float rgb : {4.0f, -2.0f}) {
        Pixels source;
        source.allocate(4, 4, 4, PixelFormat::F32);
        auto* data = static_cast<float*>(source.getDataVoid());
        for (int i = 0; i < 16; ++i) {
            for (int c = 0; c < 3; ++c) data[i * 4 + c] = 7.0f;
            data[i * 4 + 3] = 0.0f;
        }
        for (int c = 0; c < 3; ++c) data[5 * 4 + c] = rgb;
        data[5 * 4 + 3] = 0.5f;
        for (int operation = 0; operation < 3; ++operation) {
            Pixels actual = source.clone();
            if (operation == 0) actual.resize(8, 8);
            if (operation == 1) actual.resize(2, 2);
            if (operation == 2) actual.halve();
            const auto* result = static_cast<const float*>(actual.getDataVoid());
            bool correct = true, hasAlpha = false;
            for (int i = 0; i < actual.getWidth() * actual.getHeight(); ++i) {
                const float alpha = result[i * 4 + 3];
                correct &= alpha >= 0.0f && alpha <= 1.0f;
                hasAlpha |= alpha > 0.0f;
                for (int c = 0; c < 3; ++c)
                    correct &= std::abs(result[i * 4 + c] - (alpha > 0.0f ? rgb : 0.0f)) < 1e-6f;
            }
            check(correct && hasAlpha, rgb > 0 ?
                "F32: partial-alpha HDR RGB 4 survives resize/halve beside alpha zero" :
                "F32: partial-alpha negative RGB survives resize/halve beside alpha zero");
        }
    }
}
void testAlphaEdges() {
    for (bool floating : {false, true}) {
        for (bool hiddenColor : {false, true}) {
            Pixels source;
            source.allocate(4, 4, 4, floating ? PixelFormat::F32 : PixelFormat::U8);
            for (int y = 0; y < 4; ++y) for (int x = 0; x < 4; ++x)
                source.setColor(x, y, Color(hiddenColor ? 1.0f : 0.0f, 0, 0, 0));
            source.setColor(1, 1, Color(1, 1, 1, 1));
            for (int operation = 0; operation < 4; ++operation) {
                Pixels actual = source.clone();
                if (operation == 0) actual.resize(8, 8);
                if (operation == 1) actual.resize(2, 2);
                if (operation == 2) actual.halve();
                if (operation == 3) { actual.halve(); actual.halve(); }
                bool correct = true;
                for (int y = 0; y < actual.getHeight(); ++y) for (int x = 0; x < actual.getWidth(); ++x) {
                    const Color color = actual.getColor(x, y);
                    correct &= color.a >= 0 && color.a <= 1;
                    if (color.a > 0) correct &= std::abs(color.r-1) < 1e-6f &&
                        std::abs(color.g-1) < 1e-6f && std::abs(color.b-1) < 1e-6f;
                    else if (floating) correct &= color.r == 0 && color.g == 0 && color.b == 0;
                }
                check(correct, floating ? "F32: white transparent edge / hidden red / mip chain" :
                    "U8: white transparent edge / hidden red / mip chain");
                if (!floating && !hiddenColor && (operation == 1 || operation == 2))
                    std::printf("transparent edge %s: old RGBA=(%u,%u,%u,64), new RGBA=(%u,%u,%u,%u)\n",
                        operation == 1 ? "resize" : "halve", encode(0.25f,4,0), encode(0.25f,4,1),
                        encode(0.25f,4,2), actual.getData()[0], actual.getData()[1], actual.getData()[2], actual.getData()[3]);
            }
        }
        // Unequal alpha and color: a straight average would incorrectly mix
        // the fully transparent green sample into red and blue.
        Pixels mixed;
        mixed.allocate(2, 2, 4, floating ? PixelFormat::F32 : PixelFormat::U8);
        mixed.setColor(0, 0, Color(1, 0, 0, 1));
        mixed.setColor(1, 0, Color(0, 0, 1, floating ? 0.5f : 128.0f / 255.0f));
        mixed.setColor(0, 1, Color(0, 1, 0, 0));
        mixed.setColor(1, 1, Color(0, 1, 0, 0));
        const float blueAlpha = floating ? 0.5f : 128.0f / 255.0f;
        for (bool useResize : {false, true}) {
            Pixels actual = mixed.clone();
            if (useResize) actual.resize(1, 1);
            else actual.halve();
            const float red = 1.0f / (1.0f + blueAlpha);
            const float blue = blueAlpha / (1.0f + blueAlpha);
            const float alpha = (1.0f + blueAlpha) * 0.25f;
            if (floating) {
                const auto* data = static_cast<const float*>(actual.getDataVoid());
                check(data[0] == red && data[1] == 0 && data[2] == blue && data[3] == alpha,
                      "F32: partial alpha weights color before division (resize/halve)");
            } else {
                const auto* data = actual.getData();
                check(data[0] == encode(red,4,0) && data[1] == 0 && data[2] == encode(blue,4,2) && data[3] == encode(alpha,4,3),
                      "U8: partial alpha weights linear color before encoding (resize/halve)");
            }
        }
    }
}
} // namespace

TC_CORE_TEST_MAIN() {
    testPixels();
    testFloatAlphaRange();
    testAlphaEdges();
    return failures ? 1 : 0;
}
