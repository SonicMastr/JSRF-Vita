#pragma once
// M16: bounded certificates for the opaque two-texture stage material.
#include <vector>
#include "rhi/draw_types.h"

namespace rhi::detail {
bool opaque_texture_level(TextureFormat format, uint32_t width, uint32_t height,
                          const uint8_t* bytes, size_t size);
struct TextureAlphaLevels {
    uint32_t opaque = 0;
    void update(const TextureDesc& desc, uint32_t mip, const uint8_t* bytes, size_t size);
    bool all_opaque(const TextureDesc& desc) const;
};
bool opaque_stage_material(const DrawCall& draw);
bool opaque_stage_vertices(const std::vector<uint8_t>& arena, const DrawCall& draw);
} // namespace rhi::detail
