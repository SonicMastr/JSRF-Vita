#include "shot.h"

#include <cstdio>
#include <vector>

namespace jet2::gxm {

bool write_bmp(const char* path, const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t stride) {
    std::FILE* file = std::fopen(path, "wb");
    if (file == nullptr) return false;
    constexpr uint32_t kHeaders = 14 + 40;
    const uint32_t size = kHeaders + width * height * 4;
    uint8_t header[kHeaders] = {'B', 'M'};
    const auto put = [&header](uint32_t at, uint32_t value, uint32_t bytes) {
        for (uint32_t i = 0; i < bytes; ++i) header[at + i] = static_cast<uint8_t>(value >> (8 * i));
    };
    put(2, size, 4);
    put(10, kHeaders, 4);
    put(14, 40, 4);
    put(18, width, 4);
    put(22, 0u - height, 4);   // negative: top row first
    put(26, 1, 2);
    put(28, 32, 2);
    bool ok = std::fwrite(header, sizeof header, 1, file) == 1;
    std::vector<uint8_t> row(size_t(width) * 4);
    for (uint32_t y = 0; y < height && ok; ++y) {
        // the display buffer is uncached memory: one copy a pixel, in order
        const uint8_t* from = rgba + size_t(y) * stride;
        for (uint32_t x = 0; x < width; ++x) {
            row[4 * x] = from[4 * x + 2];
            row[4 * x + 1] = from[4 * x + 1];
            row[4 * x + 2] = from[4 * x];
            row[4 * x + 3] = 255;
        }
        ok = std::fwrite(row.data(), row.size(), 1, file) == 1;
    }
    return (std::fclose(file) == 0) && ok;
}

}  // namespace jet2::gxm
