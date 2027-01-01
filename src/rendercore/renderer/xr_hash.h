#pragma once
// xr_hash.h — deterministic pixel buffer hashing for cross-backend verification.
// FNV-1a 64-bit: fast, zero dependencies, deterministic across platforms.

#include <cstdint>
#include <cstring>
#include <string>

namespace xrender {

// FNV-1a 64-bit hash of a pixel buffer.
inline uint64_t hashPixels(const uint32_t* pixels, int width, int height) {
    if (!pixels || width <= 0 || height <= 0) return 0;
    const uint64_t kFnvOffset = 14695981039346656037ULL;
    const uint64_t kFnvPrime  = 1099511628211ULL;
    uint64_t hash = kFnvOffset;
    size_t count = (size_t)width * height;
    for (size_t i = 0; i < count; ++i) {
        uint32_t px = pixels[i];
        // Hash each byte for endianness-independence.
        for (int b = 0; b < 4; ++b) {
            hash ^= (px >> (b * 8)) & 0xFF;
            hash *= kFnvPrime;
        }
    }
    return hash;
}

// Format hash as a hex string.
inline std::string hashToHex(uint64_t h) {
    char buf[32];
    snprintf(buf, sizeof(buf), "%016llX", (unsigned long long)h);
    return buf;
}

// Per-pixel comparison: count differing pixels and max channel delta.
struct PixelDiff {
    int diffPixels = 0;    // Pixels with any channel differing by > tolerance
    int totalPixels = 0;
    int maxDeltaR = 0, maxDeltaG = 0, maxDeltaB = 0;
    double similarityPct = 100.0;

    static PixelDiff compare(const uint32_t* a, const uint32_t* b, int w, int h, int tolerance = 8) {
        PixelDiff d;
        d.totalPixels = w * h;
        int same = 0;
        for (int i = 0; i < d.totalPixels; ++i) {
            uint32_t ca = a[i], cb = b[i];
            int dr = (int)((ca      ) & 0xFF) - (int)((cb      ) & 0xFF);
            int dg = (int)((ca >>  8) & 0xFF) - (int)((cb >>  8) & 0xFF);
            int db = (int)((ca >> 16) & 0xFF) - (int)((cb >> 16) & 0xFF);
            if (dr < 0) dr = -dr;
            if (dg < 0) dg = -dg;
            if (db < 0) db = -db;
            if (dr > d.maxDeltaR) d.maxDeltaR = dr;
            if (dg > d.maxDeltaG) d.maxDeltaG = dg;
            if (db > d.maxDeltaB) d.maxDeltaB = db;
            if (dr <= tolerance && dg <= tolerance && db <= tolerance) {
                same++;
            } else {
                d.diffPixels++;
            }
        }
        if (d.totalPixels > 0) {
            d.similarityPct = 100.0 * same / d.totalPixels;
        }
        return d;
    }
};

} // namespace xrender