#include <tcMath.h>
#define STB_PERLIN_IMPLEMENTATION
#include <tc/math/tcNoise.h>
#include <cstdio>

namespace {
// Exercise compatibility deliberately, without hiding warnings in the header.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4996)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
float legacySigned(float x, float y, float z, int seed) {
    return trussc::signedNoise(x, y, z, seed);
}
float legacyNormalized(float x, float y, float z, int seed) {
    return trussc::noise(x, y, z, seed);
}
#if defined(_MSC_VER)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif

int failures = 0;
void check(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}
} // namespace

int main() {
    using namespace trussc;
    // Binary fractions keep x + seed exact, including negative coordinates.
    for (float x : {-2.25f, 0.125f, 7.75f}) {
        for (int seed : {-257, -1, 0, 1, 7, 255, 256, 257}) {
            constexpr float y = 0.375f, z = -0.625f;
            const float value = legacySigned(x, y, z, seed);
            check(value == stb_perlin_noise3_seed(x, y, z, 0, 0, 0, seed),
                  "legacy signed results preserved");
            check(value == signedNoise(x + seed, y, z), "int only shifts x");
            check(value == legacySigned(x, y, z, seed + 256), "seed uses eight bits");
            check(legacyNormalized(x, y, z, seed) == value * 0.5f + 0.5f,
                  "legacy normalized results preserved");
        }
        constexpr float y = 0.375f, z = -0.625f, w = 1.0f;
        const float expected = (signedNoise(x, y, z) + signedNoise(x + w, y + w, z + w)) * 0.5f;
        check(signedNoise(x, y, z, w) == expected, "float selects four-coordinate signed form");
        check(noise(x, y, z, w) == expected * 0.5f + 0.5f,
              "float selects four-coordinate normalized form");
    }
    return failures ? 1 : 0;
}
