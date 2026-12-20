#pragma once
#include <vector>

namespace trussc::internal {
// Replaces output on success; leaves it empty on failure. Allocation failures
// are raised only after the C encoder has returned.
bool encodeJpeg(const unsigned char* pixels, int width, int height, int channels,
                int quality, std::vector<unsigned char>& output);
#if defined(__linux__) && !defined(__ANDROID__)
bool encodeJpegLinux(const unsigned char* pixels, int width, int height, int channels,
                     int quality, std::vector<unsigned char>& output);
#endif
} // namespace trussc::internal
