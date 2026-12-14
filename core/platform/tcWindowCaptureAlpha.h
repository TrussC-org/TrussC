#pragma once

#include "tc/utils/internal/tcPixelAlpha.h"

namespace trussc::internal {

// Native RGBA8 window readback is premultiplied. Export the compositor's
// opaque RGB unchanged, or straight RGBA for a transparent window.
inline void normalizeWindowCaptureAlpha(unsigned char* rgba, std::size_t pixelCount,
                                        bool transparent) {
    if (transparent) {
        unpremultiplyRgba8(rgba, pixelCount);
    } else {
        for (std::size_t i = 0; i < pixelCount; ++i, rgba += 4) rgba[3] = 255;
    }
}

} // namespace trussc::internal
