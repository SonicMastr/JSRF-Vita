#pragma once
// M17: the constant data in the first block of the texture arena's memblock (spec M17-D9a, D13; plan Tasks 26, 27, 30).
// Portable code with no libgxm include. This header is the ONE description of that block: every offset, every size, the
// bytes themselves and a check that the bytes are still there. Nothing else in the renderer defines or writes them.
//
// Small read-only things the GPU reads and nothing ever changes live in the first kArenaPrefixBytes of the arena's CDRAM
// block, which is mapped READ once with the arena. The texture arena itself starts after the prefix (device.h), so no
// texture is ever placed over it. Layout (all offsets from the block's start; vertex streams and textures want 16 bytes):
//
//     0     16 B    the zero float4 an NV2A register reads when the draw's declaration lacks it (M17-D10)
//     64    9 x 16  the fixed-function defaults, one float4 per AttribSlot (M17-D9a), stream 1 of the fixed programs
//     256   4 B     the white texel an unbound stage samples (M17-D7), 16 reserved
//     512   4 x 32  the present quad, four PresentVertex (present_plan.h)
//     768   6 x 2   the present quad's indices
//
// ONE writer: vita::create_device fills the whole prefix (fill_arena_prefix) before the first frame. The draw emitter
// only checks it (arena_prefix_intact).
#include <rhi/draw_types.h>

#include <cstdint>
#include <string>

#include "gxm/m17/present_plan.h"

namespace rhi::gxm::m17 {

// Under 1 KiB (spec M17-D9a) and a multiple of the arena's 64-byte granule.
constexpr uint32_t kArenaPrefixBytes = 1024;

// Stream 1 of an NV2A program: the draw reads this float4 for a register its vertex declaration lacks.
constexpr uint32_t kZeroInputOffset = 0;
constexpr uint32_t kZeroInputBytes = 16;

// The fixed-function defaults: one float4 for each AttribSlot (Position, Normal, Diffuse, Specular, Tex0-3, PointSize),
// kFixedDefaultsStride apart. Slot s is at kFixedDefaultsOffset + kFixedDefaultsStride * s. A narrow float arrives
// widened as (x, 0, 0, 1) (spec M17-D9a), so the point size 1 is (1, 0, 0, 1). The values of slots 0-7 are the GLES2
// backend's kDefaultAttributes (libs/rhi/src/gles2/gles2_backend.cpp:67-69); GLES2 keeps no default for PointSize
// (its point-size attribute is enabled only when the draw supplies one).
constexpr uint32_t kFixedDefaultsOffset = 64;
constexpr uint32_t kFixedDefaultsStride = 16;
constexpr uint32_t kFixedDefaultsSlots = 9;
constexpr uint32_t kFixedDefaultsBytes = kFixedDefaultsSlots * kFixedDefaultsStride;
static_assert(unsigned(AttribSlot::PointSize) + 1 == kFixedDefaultsSlots, "one default record per AttribSlot");

// The 1x1 white texel (four bytes 0xFF), 16-aligned as SCE_GXM_TEXTURE_ALIGNMENT asks; 16 bytes are reserved.
constexpr uint32_t kWhiteTexelOffset = 256;
constexpr uint32_t kWhiteTexelBytes = 4;
constexpr uint32_t kWhiteTexelReserved = 16;

constexpr uint32_t kPresentVertexOffset = 512;                                  // four PresentVertex
constexpr uint32_t kPresentVertexBytes = 4 * kPresentVertexStride;
constexpr uint32_t kPresentIndexOffset = 768;                                   // six uint16_t
constexpr uint32_t kPresentIndexBytes = 6 * sizeof(uint16_t);

// Nothing overlaps, everything is aligned and inside the prefix.
static_assert(kZeroInputOffset + kZeroInputBytes <= kFixedDefaultsOffset, "zero input overlaps the fixed defaults");
static_assert(kFixedDefaultsOffset + kFixedDefaultsBytes <= kWhiteTexelOffset, "fixed defaults overlap the white texel");
static_assert(kWhiteTexelOffset + kWhiteTexelReserved <= kPresentVertexOffset, "white texel overlaps the present quad");
static_assert(kPresentVertexOffset + kPresentVertexBytes <= kPresentIndexOffset, "quad overlaps its indices");
static_assert(kPresentIndexOffset + kPresentIndexBytes <= kArenaPrefixBytes, "prefix too small");
static_assert(kZeroInputOffset % 16 == 0 && kFixedDefaultsOffset % 16 == 0 && kWhiteTexelOffset % 16 == 0 &&
              kPresentVertexOffset % 16 == 0, "vertex streams and textures are read from 16-byte aligned addresses");
static_assert(kPresentIndexOffset % 2 == 0, "16-bit indices");
static_assert(kArenaPrefixBytes % 64 == 0, "the arena starts on a granule");

// Writes the whole prefix (kArenaPrefixBytes bytes at `block`): the items above, zeros elsewhere.
void fill_arena_prefix(uint8_t* block);

// True when the kArenaPrefixBytes at `block` are exactly what fill_arena_prefix writes. Otherwise `why` names the first
// differing offset. The draw emitter calls it once, before the first frame: it never writes the block.
bool arena_prefix_intact(const uint8_t* block, std::string& why);

}  // namespace rhi::gxm::m17
