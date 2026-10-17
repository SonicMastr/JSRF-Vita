#include "gxm/m17/static_data.h"

#include <array>
#include <cstring>

namespace rhi::gxm::m17 {

void fill_arena_prefix(uint8_t* block) {
    std::memset(block, 0, kArenaPrefixBytes);   // the zero float4 at kZeroInputOffset and every gap

    // D3D's defaults, in rhi::AttribSlot order (spec M17-D9a): position (0,0,0,1), normal 0, diffuse (1,1,1,1),
    // specular 0, the four texture coordinates (0,0,0,1), point size 1 widened to (1,0,0,1).
    const float defaults[kFixedDefaultsSlots][4] = {
        {0, 0, 0, 1}, {0, 0, 0, 0}, {1, 1, 1, 1}, {0, 0, 0, 0}, {0, 0, 0, 1},
        {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}, {1, 0, 0, 1},
    };
    static_assert(sizeof defaults == kFixedDefaultsBytes, "one float4 per slot");
    std::memcpy(block + kFixedDefaultsOffset, defaults, sizeof defaults);

    std::memset(block + kWhiteTexelOffset, 0xFF, kWhiteTexelBytes);

    const PresentQuad quad = present_quad();
    static_assert(sizeof quad.vertices == kPresentVertexBytes && sizeof quad.indices == kPresentIndexBytes,
                  "the quad fills its slots exactly");
    std::memcpy(block + kPresentVertexOffset, quad.vertices, sizeof quad.vertices);
    std::memcpy(block + kPresentIndexOffset, quad.indices, sizeof quad.indices);
}

bool arena_prefix_intact(const uint8_t* block, std::string& why) {
    std::array<uint8_t, kArenaPrefixBytes> expected;
    fill_arena_prefix(expected.data());
    for (uint32_t i = 0; i < kArenaPrefixBytes; ++i) {
        if (block[i] != expected[i]) {
            why = "GXM constant block: byte " + std::to_string(i) + " of the arena's first block is " +
                  std::to_string(unsigned(block[i])) + ", expected " + std::to_string(unsigned(expected[i]));
            return false;
        }
    }
    return true;
}

}  // namespace rhi::gxm::m17
