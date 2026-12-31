#pragma once

#include <cstddef>

namespace trussc::internal {

// Convert premultiplied RGBA8 to straight RGBA8, preserving alpha.
inline void unpremultiplyRgba8(unsigned char* rgba, std::size_t pixelCount) {
    for (std::size_t i = 0; i < pixelCount; ++i, rgba += 4) {
        if (rgba[3] == 255) {
            continue;
        } else if (const unsigned int alpha = rgba[3]) {
            for (int channel = 0; channel < 3; ++channel) {
                const unsigned int straight = (rgba[channel] * 255u + alpha / 2u) / alpha;
                rgba[channel] = static_cast<unsigned char>(straight > 255u ? 255u : straight);
            }
        } else {
            rgba[0] = rgba[1] = rgba[2] = 0;
        }
    }
}

} // namespace trussc::internal
