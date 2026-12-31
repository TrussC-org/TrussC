#pragma once
#include <TrussC.h>
#include <fstream>
#include <iterator>

namespace tcCoreTest {
// Reuse the tiny square-A font; remap only its cmap, without adding font assets.
inline bool writeFallbackFixture(const tc::fs::path& source, const tc::fs::path& output) {
    std::ifstream input(source, std::ios::binary);
    std::vector<unsigned char> bytes{std::istreambuf_iterator<char>(input), {}};
    auto u16 = [&](size_t at) { return (unsigned(bytes.at(at)) << 8) | bytes.at(at + 1); };
    auto u32 = [&](size_t at) { return (u16(at) << 16) | u16(at + 2); };
    auto put16 = [&](size_t at, unsigned value) {
        bytes.at(at) = static_cast<unsigned char>(value >> 8);
        bytes.at(at + 1) = static_cast<unsigned char>(value);
    };
    if (bytes.size() < 12) return false;
    for (unsigned i = 0; i < u16(4); ++i) {
        const size_t record = 12 + 16 * i;
        if (u32(record) != 0x636d6170) continue;
        const size_t cmap = u32(record + 8);
        const size_t sub = cmap + u32(cmap + 8);
        if (u16(sub) != 4 || u16(sub + 6) != 4 || u16(sub + 14) != 'A') return false;
        put16(sub + 14, 0x65e5); // endCode: 日
        put16(sub + 20, 0x65e5); // startCode
        put16(sub + 24, (1u - 0x65e5u) & 0xffffu); // glyph index 1
        std::ofstream file(output, std::ios::binary);
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return bool(file);
    }
    return false;
}
} // namespace tcCoreTest
