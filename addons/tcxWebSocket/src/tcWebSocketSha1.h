#pragma once

// Internal: SHA-1, needed only for Sec-WebSocket-Accept (RFC 6455 4.2.2). Not
// for anything that needs a secure hash.

#include <cstdint>
#include <string>
#include <vector>

namespace tcx::websocket::detail::sha1 {
    inline uint32_t rol(uint32_t value, uint32_t bits) {
        return (value << bits) | (value >> (32 - bits));
    }

    inline void transform(uint32_t state[5], const unsigned char buffer[64]) {
        uint32_t block[80];
        for (int i = 0; i < 16; ++i) {
            block[i] = (buffer[i * 4] << 24) | (buffer[i * 4 + 1] << 16) | (buffer[i * 4 + 2] << 8) | (buffer[i * 4 + 3]);
        }
        for (int i = 16; i < 80; ++i) {
            block[i] = rol(block[i - 3] ^ block[i - 8] ^ block[i - 14] ^ block[i - 16], 1);
        }

        uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];

        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) {
                f = (b & c) | (~b & d); k = 0x5A827999;
            } else if (i < 40) {
                f = b ^ c ^ d; k = 0x6ED9EBA1;
            } else if (i < 60) {
                f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC;
            } else {
                f = b ^ c ^ d; k = 0xCA62C1D6;
            }
            uint32_t temp = rol(a, 5) + f + e + k + block[i];
            e = d; d = c; c = rol(b, 30); b = a; a = temp;
        }

        state[0] += a; state[1] += b; state[2] += c; state[3] += d; state[4] += e;
    }

    inline std::vector<unsigned char> calculate(const std::string& input) {
        uint32_t state[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
        std::vector<unsigned char> buf(input.begin(), input.end());
        uint64_t bitLen = buf.size() * 8;
        buf.push_back(0x80);
        while ((buf.size() + 8) % 64 != 0) buf.push_back(0x00);
        for (int i = 7; i >= 0; --i) buf.push_back((bitLen >> (i * 8)) & 0xFF);

        for (size_t i = 0; i < buf.size(); i += 64) {
            transform(state, &buf[i]);
        }

        std::vector<unsigned char> digest(20);
        for (int i = 0; i < 5; ++i) {
            digest[i * 4] = (state[i] >> 24) & 0xFF;
            digest[i * 4 + 1] = (state[i] >> 16) & 0xFF;
            digest[i * 4 + 2] = (state[i] >> 8) & 0xFF;
            digest[i * 4 + 3] = state[i] & 0xFF;
        }
        return digest;
    }
}
