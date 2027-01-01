#pragma once
// xr_bmp.h — platform-independent 24-bit BMP writer.
// Used by the cross-backend verification harness to save rendered frames.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace xrender {

// Write a 24-bit BMP file (bottom-up, BGR row order per BMP spec).
// pixels: ARGB8888 buffer (row 0 = top), w * h.
inline bool writeBMP(const char* path, const uint32_t* pixels, int width, int height) {
    if (!path || !pixels || width <= 0 || height <= 0) return false;

    // BMP row must be 4-byte aligned.
    int rowBytes = width * 3;
    int padding = (4 - (rowBytes % 4)) % 4;
    int rowStride = rowBytes + padding;
    uint32_t dataSize = rowStride * height;
    uint32_t fileSize = 54 + dataSize;

    FILE* f = fopen(path, "wb");
    if (!f) return false;

    // ---- BITMAPFILEHEADER (14 bytes) ----
    uint8_t header[14] = {};
    header[0] = 'B'; header[1] = 'M';
    memcpy(header + 2, &fileSize, 4);
    header[10] = 54; // pixel data offset
    fwrite(header, 1, 14, f);

    // ---- BITMAPINFOHEADER (40 bytes) ----
    uint8_t info[40] = {};
    uint32_t infoSize = 40;
    int32_t w32 = width, h32 = height;
    uint16_t planes = 1, bpp = 24;
    memcpy(info + 0, &infoSize, 4);
    memcpy(info + 4, &w32, 4);
    memcpy(info + 8, &h32, 4);
    memcpy(info + 12, &planes, 2);
    memcpy(info + 14, &bpp, 2);
    memcpy(info + 20, &dataSize, 4);
    fwrite(info, 1, 40, f);

    // ---- Pixel data (bottom-up, BGR) ----
    std::vector<uint8_t> row(rowStride, 0);
    for (int y = height - 1; y >= 0; --y) {
        for (int x = 0; x < width; ++x) {
            uint32_t px = pixels[static_cast<size_t>(y) * width + x];
            row[x * 3 + 0] = (uint8_t)(px & 0xFF);        // B
            row[x * 3 + 1] = (uint8_t)((px >> 8) & 0xFF);  // G
            row[x * 3 + 2] = (uint8_t)((px >> 16) & 0xFF); // R
        }
        fwrite(row.data(), 1, rowStride, f);
    }

    fclose(f);
    return true;
}

} // namespace xrender