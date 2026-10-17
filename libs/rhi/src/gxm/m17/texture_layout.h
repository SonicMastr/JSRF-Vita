#pragma once
// Texture memory layouts of the M17 native GXM renderer (spec M17-D7). Portable code: no libgxm include.
//
// Sampled textures are written by the CPU straight into the texture arena in the swizzled (Morton) order the GPU reads:
// RGBA8 pixel by pixel, BC1/BC2 block by block. Colour targets are LINEAR and sampled in place, so only their row
// stride is computed here.
#include <rhi/draw_types.h>
#include <cstdint>

namespace rhi::gxm::m17 {

// The Morton index of the element (x, y) in a width x height grid whose extents are powers of two (SDK
// sce_texture_core common/swizzle.cpp). Y's bit comes first, then X's; once one extent's bits have run out the other's
// remaining bits are packed above. The unit is the grid's element: a pixel for RGBA8, a 4x4 block for BC.
uint32_t morton_index(uint32_t x, uint32_t y, uint32_t width, uint32_t height);

// Copies a tightly packed width x height RGBA8 image into Morton order. Both extents must be powers of two and `dst`
// must hold width * height * 4 bytes.
void morton_copy_rgba8(const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst);

// Reorders the encoded blocks of a BC1 or BC2 level into Morton block order and normalizes BC2 colour endpoints
// (normalize_ubc2_block). `src` is the level's blocks in row order, ceil(width/4) x ceil(height/4) of them. The
// destination grid is the storage extent in blocks; blocks beyond the logical level (the padding of a rounded-up
// extent) are left as they are.
//
// The short form pads the level to powers of two, at least one block, which is the storage of a level 0. A mip level
// is stored in the *base* level's padded extent halved (SDK gxt_util.cpp), which is not the padded extent of its own
// size (a 4x4 level of a 9x5 chain lives in 8x8), so the caller passes the storage extents of the level.
void reorder_bc(TextureFormat format, const uint8_t* src, uint32_t width, uint32_t height, uint8_t* dst);
void reorder_bc(TextureFormat format, const uint8_t* src, uint32_t width, uint32_t height, uint32_t storage_width,
                uint32_t storage_height, uint8_t* dst);

// Writes one 16-byte BC2 (DXT3) block with its colour endpoints in the order the SGX decodes to four colours.
// UBC2 treats ascending endpoints (first <= second) as a three-colour palette, which BC2 never does. Equal
// endpoints make all four colours identical, so every selector becomes colour zero; otherwise the endpoints are
// exchanged and selector bit zero is flipped (0<->1, 2<->3). The alpha half is independent and unchanged. `src` and
// `dst` may be the same block.
void normalize_ubc2_block(const uint8_t* src, uint8_t* dst);

// The row stride, in pixels, of a LINEAR colour target of this width: the width rounded up to 8 pixels (SDK
// sceGxmTextureInitLinear's implicit stride). Four bytes per pixel for RGBA8.
uint32_t linear_target_stride(uint32_t width);

// The bytes a level of a swizzled Sampled texture takes in the texture arena, and the whole chain's (the levels are packed
// one after another, SDK graphics guide 6.5). The storage extents are the base level's padded (power-of-two) extents
// halved per level, as reorder_bc's long form takes them: RGBA8 stores max(padded >> level, 1) pixels a side, and a
// block format at least one 4x4 block (8 bytes for BC1, 16 for BC2). A level past `mip_levels` and a target format
// (D24S8) have no swizzled storage and give 0. A non-power-of-two Sampled texture is refused by the renderer (M17-D7);
// this still sizes it from its padded extents, so a census can count it.
uint64_t swizzled_level_bytes(const TextureDesc& desc, uint32_t level);
uint64_t swizzled_texture_bytes(const TextureDesc& desc);

} // namespace rhi::gxm::m17
