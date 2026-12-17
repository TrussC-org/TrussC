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
float legacyFbm(float x, float y, int octaves, float lacunarity, float gain) {
    return trussc::fbm(x, y, octaves, lacunarity, gain);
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
        check(noise(Vec2(x, y)) == noise(x, y), "Vec2 normalized noise");
        check(noise(Vec3(x, y, z)) == noise(x, y, z), "Vec3 normalized noise");
        check(noise(Vec4(x, y, z, w)) == noise(x, y, z, w), "Vec4 normalized noise");
        check(signedNoise(Vec2(x, y)) == signedNoise(x, y), "Vec2 signed noise");
        check(signedNoise(Vec3(x, y, z)) == signedNoise(x, y, z), "Vec3 signed noise");
        check(signedNoise(Vec4(x, y, z, w)) == signedNoise(x, y, z, w), "Vec4 signed noise");
        check(fbm(Vec2(x, y)) == fbm(x, y), "two-scalar fbm keeps defaults");
        check(fbm(Vec3(x, y, z)) == fbm(x, y, z), "Vec3 fbm keeps defaults");
        for (int octaves : {1, 3, 4, 7}) {
            for (float lacunarity : {1.5f, 2.0f}) {
                for (float gain : {0.25f, 0.5f, 0.75f}) {
                    float sum = 0.0f, amplitude = 1.0f, frequency = 1.0f, amplitudeSum = 0.0f;
                    for (int i = 0; i < octaves; ++i) {
                        sum += signedNoise(x * frequency, y * frequency) * amplitude;
                        amplitudeSum += amplitude;
                        amplitude *= gain;
                        frequency *= lacunarity;
                    }
                    const float expected2d = (sum / amplitudeSum) * 0.5f + 0.5f;
                    check(fbm(Vec2(x, y), octaves, lacunarity, gain) == expected2d,
                          "Vec2 fbm preserves the original loop");
                    check(legacyFbm(x, y, octaves, lacunarity, gain) == expected2d,
                          "legacy 2D fbm preserves results");
                    check(fbm(Vec3(x, y, z), octaves, lacunarity, gain) ==
                              fbm(x, y, z, octaves, lacunarity, gain),
                          "Vec3 fbm equals scalar form with custom parameters");
                }
            }
        }
        check(fbm(Vec2(x, y), 3) == legacyFbm(x, y, 3, 2.0f, 0.5f), "Vec2 octave default parameters");
        check(fbm(Vec3(x, y, z), 3) == fbm(x, y, z, 3), "Vec3 octave default parameters");
    }
    return failures ? 1 : 0;
}
