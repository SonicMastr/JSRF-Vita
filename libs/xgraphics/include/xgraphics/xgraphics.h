#pragma once
// xgraphics: what XGRAPHC and the NV2A do to texture memory, for the host (spec M3b §4.1, umbrella §7.4).
//  * Swizzled textures store their texels in Morton (Z) order. The NV2A order (xemu generate_swizzle_masks; survey §6
//    checked it on the game's own A8R8G8B8 and X1R5G5B5 textures): output bits are handed out from bit 0 upward, x
//    first, then y, at each size bit 1, 2, 4, ... where that dimension still has bits; once one dimension runs out, the
//    other takes every remaining bit. Sizes are powers of two up to 4096 (the D3D limit).
//  * The expanders turn Xbox pixel formats into tightly packed RGBA8 (R, G, B, A bytes), which is what rhi uploads.
#include <cstdint>

namespace xgraphics {

// The texel index (not the byte offset) of (x, y) in a swizzled width x height surface. x < width, y < height.
uint32_t swizzle_offset(uint32_t x, uint32_t y, uint32_t width, uint32_t height);

// Copies a whole swizzled width x height surface of bytes_per_pixel texels into row-major order, row y starting at
// linear + y * linear_pitch. Bytes past width * bytes_per_pixel in each row are left untouched.
void unswizzle_rect(const void* swizzled, uint32_t width, uint32_t height, uint32_t bytes_per_pixel, void* linear,
                    uint32_t linear_pitch);

// Source pixels as they lie in Xbox memory (little-endian); destination 4 bytes per pixel, R, G, B, A.
void a8r8g8b8_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);   // src bytes B, G, R, A
void x8r8g8b8_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);   // src bytes B, G, R, X; alpha = 255
void x1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);   // bit 15 unused; alpha = 255
void a1r5g5b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);   // bit 15 alpha: 255 or 0
void r5g6b5_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);     // alpha = 255
void a4r4g4b4_to_rgba8(const void* src, uint32_t pixel_count, uint8_t* dst);   // 4 bits each, alpha in bits 15-12

}  // namespace xgraphics
