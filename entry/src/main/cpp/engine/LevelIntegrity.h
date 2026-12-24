#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

namespace fvm {

// Bit-for-bit identical to Spring-SG/FVM-Reborn tools/gen_level_hashes.py & scripts/level_integrity.
// Whitespace-immune (skips ' ', '\t', '\n', '\r') and ignores trailing NUL terminators.
class LevelIntegrity {
public:
    static inline uint32_t Rotl32(uint32_t x, uint32_t n) {
        return (x << n) | (x >> (32u - n));
    }

    static std::string ComputeHash(const uint8_t* data, size_t len) {
        while (len > 0 && data[len - 1] == 0) {
            --len;
        }
        uint32_t h1 = 0x811C9DC5u;
        uint32_t h2 = 0x9E3779B9u;
        uint32_t count = 0;

        for (size_t i = 0; i < len; ++i) {
            const uint8_t b = data[i];
            if (b == 0x20 || b == 0x09 || b == 0x0A || b == 0x0D) {
                continue;
            }
            ++count;
            h1 ^= static_cast<uint32_t>(b);
            h1 = Rotl32(h1, 13u);
            h1 = h1 + (h1 << 5u) + 0x7F4A7C15u;

            h2 = h2 + static_cast<uint32_t>(b) + 0x165667B1u;
            h2 ^= (h2 >> 15u);
            h2 = h2 * 3u + 0x85EBCA6Bu;
        }
        h1 += count;
        h2 ^= count;

        char hex[17];
        std::snprintf(hex, sizeof(hex), "%08x%08x", h1, h2);
        return std::string(hex);
    }

    static std::string ComputeHash(const std::string& text) {
        return ComputeHash(reinterpret_cast<const uint8_t*>(text.data()), text.size());
    }
};

} // namespace fvm
