#pragma once

// Included after Pixels. Preserve RGB components verbatim (including HDR
// values); the GPU's fourth component is opaque alpha.
namespace trussc::internal {
inline Pixels expandTextureRGB(const Pixels& source,
                               size_t maxBytes = std::numeric_limits<size_t>::max()) {
    Pixels result;
    if (!source.isAllocated() || source.getChannels() != 3) return result;
    // Check the expanded representation independently of the source. The
    // explicit byte width also lets tests exercise wasm32 bounds on a host.
    size_t elements = 0;
    if (!pixelBufferCount(source.getWidth(), source.getHeight(), 4,
                          source.isFloat() ? sizeof(float) : 1, maxBytes, elements)) return result;
    result.allocate(source.getWidth(), source.getHeight(), 4, source.getFormat());
    if (!result.isAllocated()) return result;
    const size_t count = elements / 4;
    if (source.isFloat()) {
        const float* input = source.getDataF32();
        float* output = result.getDataF32();
        for (size_t i = 0; i < count; ++i) {
            for (size_t c = 0; c < 3; ++c) output[4 * i + c] = input[3 * i + c];
            output[4 * i + 3] = 1.0f;
        }
    } else {
        const auto* input = source.getData();
        auto* output = result.getData();
        for (size_t i = 0; i < count; ++i) {
            for (size_t c = 0; c < 3; ++c) output[4 * i + c] = input[3 * i + c];
            output[4 * i + 3] = 255;
        }
    }
    return result;
}
} // namespace trussc::internal
