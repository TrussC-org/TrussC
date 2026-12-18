#pragma once
#include "tcReadback.h"

namespace trussc {
bool Fbo::readPixelsPlatform(unsigned char* pixels, bool reportError) const {
    size_t rowBytes = 0, nativeBytes = 0, outputRow = 0, outputBytes = 0;
    if (!allocated_ || !pixels ||
        !internal::fboReadbackLayout(target_.width, target_.height, bytesPerPixel(format_), rowBytes, nativeBytes) ||
        !internal::fboReadbackLayout(target_.width, target_.height, 4, outputRow, outputBytes)) return false;
    std::vector<unsigned char> raw(nativeBytes);
    if (!internal::vulkanReadImage(curColorTex_().getImage(), target_.width, target_.height, raw.data(), nativeBytes)) {
        if (reportError && readPixelsWarning_.isFirstTime()) logWarning("Fbo") << "Vulkan pixel readback failed";
        return false;
    }
    for (int y = 0; y < target_.height; ++y)
        internal::fboRowToRgba8(raw.data() + size_t(y) * rowBytes,
                              pixels + size_t(y) * outputRow, target_.width, format_);
    return true;
}

bool Fbo::readPixelsFloatPlatform(float* pixels) const {
    const int channels = channelCount(format_);
    const int componentBytes = bytesPerPixel(format_) / channels;
    size_t rowBytes = 0, nativeBytes = 0, outputRow = 0, outputBytes = 0;
    if (!allocated_ || !pixels ||
        !internal::fboReadbackLayout(target_.width, target_.height, bytesPerPixel(format_), rowBytes, nativeBytes) ||
        !internal::fboReadbackLayout(target_.width, target_.height, size_t(channels) * sizeof(float), outputRow, outputBytes)) return false;
    std::vector<unsigned char> raw(nativeBytes);
    if (!internal::vulkanReadImage(curColorTex_().getImage(), target_.width, target_.height, raw.data(), nativeBytes)) {
        if (readPixelsFloatWarning_.isFirstTime()) logWarning("Fbo") << "Vulkan float readback failed";
        return false;
    }
    for (size_t i = 0; i < outputBytes / sizeof(float); ++i) {
        const size_t index = format_ == TextureFormat::BGRA8 && i % 4 < 3 ? i / 4 * 4 + 2 - i % 4 : i;
        const auto* value = raw.data() + index * componentBytes;
        if (isFloatFormat(format_) && componentBytes == 4) {
            std::memcpy(pixels + i, value, sizeof(float));
        } else if (componentBytes == 2) {
            uint16_t bits;
            std::memcpy(&bits, value, sizeof(bits));
            pixels[i] = isFloatFormat(format_) ? internal::fboHalfToFloat(bits) : float(bits) / 65535.0f;
        } else {
            pixels[i] = float(*value) / 255.0f;
        }
    }
    return true;
}
} // namespace trussc
