#pragma once

// trussc::noise - Perlin noise functions
// oF's ofNoise() compatible API

#include "stb/stb_perlin.h"

namespace trussc {

// ---------------------------------------------------------------------------
// signedNoise(): signed Perlin noise (-1.0 to 1.0).
// noise(): normalized below as signedNoise(...) * 0.5 + 0.5 (0.0 to 1.0).
// Values tend toward the midpoint; this is not a uniform random distribution.
// ---------------------------------------------------------------------------

// 1D noise
inline float signedNoise(float x) {
    return stb_perlin_noise3(x, 0.0f, 0.0f, 0, 0, 0);
}

// 2D noise
inline float signedNoise(float x, float y) {
    return stb_perlin_noise3(x, y, 0.0f, 0, 0, 0);
}

// 3D noise
inline float signedNoise(float x, float y, float z) {
    return stb_perlin_noise3(x, y, z, 0, 0, 0);
}

// 4D noise (combining z and w)
inline float signedNoise(float x, float y, float z, float w) {
    // 4D noise is approximated by combining 3D noises
    float n1 = stb_perlin_noise3(x, y, z, 0, 0, 0);
    float n2 = stb_perlin_noise3(x + w, y + w, z + w, 0, 0, 0);
    return (n1 + n2) * 0.5f;
}

// ---------------------------------------------------------------------------
// Normalized noise functions (returns 0.0 to 1.0) - oF compatible
// ---------------------------------------------------------------------------

// 1D noise
inline float noise(float x) {
    return signedNoise(x) * 0.5f + 0.5f;
}

// 2D noise
inline float noise(float x, float y) {
    return signedNoise(x, y) * 0.5f + 0.5f;
}

// 3D noise
inline float noise(float x, float y, float z) {
    return signedNoise(x, y, z) * 0.5f + 0.5f;
}

// 4D noise
inline float noise(float x, float y, float z, float w) {
    return signedNoise(x, y, z, w) * 0.5f + 0.5f;
}

// ---------------------------------------------------------------------------
// Vec overloads
// ---------------------------------------------------------------------------

inline float signedNoise(const Vec2& v) {
    return signedNoise(v.x, v.y);
}

inline float signedNoise(const Vec3& v) {
    return signedNoise(v.x, v.y, v.z);
}

inline float signedNoise(const Vec4& v) {
    return signedNoise(v.x, v.y, v.z, v.w);
}

inline float noise(const Vec2& v) {
    return noise(v.x, v.y);
}

inline float noise(const Vec3& v) {
    return noise(v.x, v.y, v.z);
}

inline float noise(const Vec4& v) {
    return noise(v.x, v.y, v.z, v.w);
}

// ---------------------------------------------------------------------------
// Fractal noise (fbm: Fractal Brownian Motion)
// ---------------------------------------------------------------------------

// 2D fbm
inline float fbm(const Vec2& p, int octaves = 4, float lacunarity = 2.0f, float gain = 0.5f) {
    float sum = 0.0f;
    float amplitude = 1.0f;
    float frequency = 1.0f;
    float maxValue = 0.0f;

    for (int i = 0; i < octaves; i++) {
        sum += signedNoise(p.x * frequency, p.y * frequency) * amplitude;
        maxValue += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }

    return (sum / maxValue) * 0.5f + 0.5f;  // Normalize to 0-1
}

inline float fbm(float x, float y) {
    return fbm(Vec2(x, y));
}

// Legacy 2D octave argument (retained until v1.0.0).
[[deprecated("use fbm(Vec2(x, y), octaves). Will be removed in v1.0.0")]]
inline float fbm(float x, float y, int octaves, float lacunarity = 2.0f, float gain = 0.5f) {
    return fbm(Vec2(x, y), octaves, lacunarity, gain);
}

// 3D fbm
inline float fbm(float x, float y, float z, int octaves = 4, float lacunarity = 2.0f, float gain = 0.5f) {
    float sum = 0.0f;
    float amplitude = 1.0f;
    float frequency = 1.0f;
    float maxValue = 0.0f;

    for (int i = 0; i < octaves; i++) {
        sum += signedNoise(x * frequency, y * frequency, z * frequency) * amplitude;
        maxValue += amplitude;
        amplitude *= gain;
        frequency *= lacunarity;
    }

    return (sum / maxValue) * 0.5f + 0.5f;
}

inline float fbm(const Vec3& p, int octaves = 4, float lacunarity = 2.0f, float gain = 0.5f) {
    return fbm(p.x, p.y, p.z, octaves, lacunarity, gain);
}

// ---------------------------------------------------------------------------
// Legacy seeded noise (deprecated; retained until v1.0.0)
// ---------------------------------------------------------------------------

// Only the low 8 bits are used: the int argument merely shifts x.
// For the four-coordinate form, pass a float: signedNoise(x, y, z, 1.0f).
[[deprecated("The int argument only shifts x; use a float 4th argument for the 4D form. Will be removed in v1.0.0")]]
inline float signedNoise(float x, float y, float z, int seed) {
    return stb_perlin_noise3_seed(x, y, z, 0, 0, 0, seed);
}

// For the four-coordinate form, pass a float: noise(x, y, z, 1.0f).
[[deprecated("The int argument only shifts x; use a float 4th argument for the 4D form. Will be removed in v1.0.0")]]
inline float noise(float x, float y, float z, int seed) {
    return stb_perlin_noise3_seed(x, y, z, 0, 0, 0, seed) * 0.5f + 0.5f;
}

} // namespace trussc
