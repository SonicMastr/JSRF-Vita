#include "gxm/m17/static_data.h"

#include <cstring>

namespace rhi::gxm::m17 {

void fill_arena_prefix(uint8_t* block) {
    std::memset(block, 0, kArenaPrefixBytes);

    // D3D's defaults, in rhi::AttribSlot order (spec M17-D9a): position (0,0,0,1), normal 0, diffuse (1,1,1,1),
    // specular 0, the four texture coordinates (0,0,0,1), point size 1 widened to (1,0,0,1).
    const float defaults[kDefaultAttributeSlots][4] = {
        {0, 0, 0, 1}, {0, 0, 0, 0}, {1, 1, 1, 1}, {0, 0, 0, 0}, {0, 0, 0, 1},
        {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}, {1, 0, 0, 1},
    };
    std::memcpy(block + kDefaultAttributeOffset, defaults, sizeof defaults);

    const PresentQuad quad = present_quad();
    std::memcpy(block + kPresentVertexOffset, quad.vertices, sizeof quad.vertices);
    std::memcpy(block + kPresentIndexOffset, quad.indices, sizeof quad.indices);
}

}  // namespace rhi::gxm::m17
