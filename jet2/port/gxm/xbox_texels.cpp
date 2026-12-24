#include "xbox_texels.h"

#include <cstring>

namespace jet2gxm {

namespace {

// A channel of `Bits` bits as one of 8: its own bits, then its highest ones again, so that full stays full.
template <int Bits>
constexpr uint32_t widened(uint32_t channel) {
    if constexpr (Bits == 0) return 255;   // the format has no such channel
    else if constexpr (Bits == 1) return channel ? 255 : 0;
    else return channel << (8 - Bits) | channel >> (2 * Bits - 8);
}

// A texel as BGRA8. The formats differ only in the bits of each channel, which lie in this order from the highest.
template <int Alpha, int Red, int Green, int Blue>
constexpr uint32_t bgra(uint32_t texel) {
    const auto take = [&texel](int bits) {   // the lowest that are left
        const uint32_t channel = texel & ((1u << bits) - 1);
        texel >>= bits;
        return channel;
    };
    const uint32_t blue = widened<Blue>(take(Blue)), green = widened<Green>(take(Green));
    const uint32_t red = widened<Red>(take(Red)), alpha = widened<Alpha>(take(Alpha));
    return alpha << 24 | red << 16 | green << 8 | blue;
}
constexpr auto a1r5g5b5 = bgra<1, 5, 5, 5>, x1r5g5b5 = bgra<0, 5, 5, 5>, a4r4g4b4 = bgra<4, 4, 4, 4>;
constexpr auto r5g6b5 = bgra<0, 5, 6, 5>;
// eight bits a channel are BGRA8 already
constexpr uint32_t a8r8g8b8(uint32_t texel) { return texel; }
constexpr uint32_t x8r8g8b8(uint32_t texel) { return texel | 0xFF000000; }

template <typename Texel>
inline uint32_t load(const uint8_t* from) {
    Texel texel;
    std::memcpy(&texel, from, sizeof texel);
    return texel;
}

// The 16 texels of a tile are in the order of x0, y0, x1, y1 of their place in it.
template <typename Texel, uint32_t (*Convert)(uint32_t)>
void convert_tiles(const uint8_t* src, uint32_t width, uint32_t height, uint32_t* out) {
    for_each_tile(width, height, [=](uint32_t tile, uint32_t x, uint32_t y) {
        const uint8_t* from = src + static_cast<size_t>(tile) * 16 * sizeof(Texel);
        uint32_t* at = out + static_cast<size_t>(y) * width + x;
        for (uint32_t i = 0; i < 16; ++i) {
            const uint32_t column = (i & 1) | (i >> 1 & 2), row = (i >> 1 & 1) | (i >> 2 & 2);
            at[static_cast<size_t>(row) * width + column] = Convert(load<Texel>(from + i * sizeof(Texel)));
        }
    });
}

// A level with a side shorter than a tile's: a texel at a time.
template <typename Texel, uint32_t (*Convert)(uint32_t)>
void convert_texels(const uint8_t* src, uint32_t width, uint32_t height, uint32_t* out) {
    for_each_place(width, height, [&](uint32_t place, uint32_t, uint32_t) {
        *out++ = Convert(load<Texel>(src + static_cast<size_t>(place) * sizeof(Texel)));
    });
}

template <template <typename, uint32_t (*)(uint32_t)> class Level>
void by_format(uint32_t format, const uint8_t* src, uint32_t width, uint32_t height, uint32_t* out) {
    switch (format) {
        case 0x02: Level<uint16_t, a1r5g5b5>::run(src, width, height, out); break;
        case 0x03: Level<uint16_t, x1r5g5b5>::run(src, width, height, out); break;
        case 0x04: Level<uint16_t, a4r4g4b4>::run(src, width, height, out); break;
        case 0x05: Level<uint16_t, r5g6b5>::run(src, width, height, out); break;
        case 0x06: Level<uint32_t, a8r8g8b8>::run(src, width, height, out); break;
        case 0x07: Level<uint32_t, x8r8g8b8>::run(src, width, height, out); break;
        default: break;
    }
}

template <typename Texel, uint32_t (*Convert)(uint32_t)>
struct Tiles {
    static void run(const uint8_t* src, uint32_t width, uint32_t height, uint32_t* out) {
        convert_tiles<Texel, Convert>(src, width, height, out);
    }
};
template <typename Texel, uint32_t (*Convert)(uint32_t)>
struct Texels {
    static void run(const uint8_t* src, uint32_t width, uint32_t height, uint32_t* out) {
        convert_texels<Texel, Convert>(src, width, height, out);
    }
};

}  // namespace

bool xbox_swizzled_convertible(uint32_t format, uint32_t width, uint32_t height) {
    const auto power_of_two = [](uint32_t n) { return n != 0 && (n & (n - 1)) == 0; };
    return format >= 0x02 && format <= 0x07 && power_of_two(width) && power_of_two(height);
}

namespace portable {
void convert_xbox_tiles(uint32_t format, const void* src, uint32_t width, uint32_t height, uint32_t* out) {
    by_format<Tiles>(format, static_cast<const uint8_t*>(src), width, height, out);
}
}  // namespace portable

void convert_xbox_swizzled(uint32_t format, const void* src, uint32_t width, uint32_t height, uint32_t* out) {
    if (width < 4 || height < 4) {
        by_format<Texels>(format, static_cast<const uint8_t*>(src), width, height, out);
        return;
    }
#if defined(__ARM_NEON)
    neon::convert_xbox_tiles(format, src, width, height, out);
#else
    portable::convert_xbox_tiles(format, src, width, height, out);
#endif
}

}  // namespace jet2gxm
