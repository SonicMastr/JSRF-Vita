#pragma once
// M17: the constant data in the first block of the texture arena's memblock (spec M17-D9a, D13; plan Tasks 26 and 27).
// Portable code with no libgxm include.
//
// Two small read-only things the GPU reads and nothing ever changes live in the first kArenaPrefixBytes of the arena's
// CDRAM block, which is mapped READ once with the arena: the default-attribute stream of the fixed-function and
// pre-transformed programs (D3D's defaults for an attribute a draw does not supply, stride 0) and the present quad.
// The texture arena itself starts after the prefix, so no texture is ever placed over it.
#include <cstdint>

#include "gxm/m17/present_plan.h"

namespace rhi::gxm::m17 {

// Under 1 KiB (spec M17-D9a) and a multiple of the arena's 64-byte granule.
constexpr uint32_t kArenaPrefixBytes = 1024;

// The default-attribute stream: one float4 for each AttribSlot (Position, Normal, Diffuse, Specular, Tex0-3,
// PointSize), at kDefaultAttributeStride apart. A narrow float arrives widened as (x, 0, 0, 1) (spec M17-D9a), so the
// point size 1 is (1, 0, 0, 1).
constexpr uint32_t kDefaultAttributeOffset = 0;
constexpr uint32_t kDefaultAttributeStride = 16;
constexpr uint32_t kDefaultAttributeSlots = 9;
constexpr uint32_t kDefaultAttributeBytes = kDefaultAttributeSlots * kDefaultAttributeStride;

constexpr uint32_t kPresentVertexOffset = 256;   // four PresentVertex, 32 bytes each
constexpr uint32_t kPresentIndexOffset = 512;    // six uint16_t

static_assert(kDefaultAttributeOffset + kDefaultAttributeBytes <= kPresentVertexOffset, "default stream overlaps the quad");
static_assert(kPresentVertexOffset + 4 * kPresentVertexStride <= kPresentIndexOffset, "quad overlaps its indices");
static_assert(kPresentIndexOffset + 6 * sizeof(uint16_t) <= kArenaPrefixBytes, "prefix too small");

// Writes the whole prefix (kArenaPrefixBytes bytes at `block`): the two items above, zeros elsewhere.
void fill_arena_prefix(uint8_t* block);

}  // namespace rhi::gxm::m17
