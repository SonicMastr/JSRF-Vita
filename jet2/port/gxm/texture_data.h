// The layout of the bytes CreateTexture is given, as the ring carries them in staging memory: gpu.h's order (faces
// first, each with its levels), every level packed tight, rows then slices. The copy reads exactly what the Vulkan
// backend reads (gpu_vulkan.cpp CreateTexture).
#pragma once

#include <cstdint>
#include <vector>

#include "gpu.h"

namespace jet2::gxm {

struct TextureLevel {
    UINT width, height, depth;  // texels; depth above 1 for volumes only
    uint32_t row_bytes, rows;   // a row of texels, or of 4x4 blocks when compressed
    uint32_t bytes() const { return row_bytes * rows * depth; }
};

// Faces of the data: 6 for a cube map.
UINT texture_faces(const gpu::TextureDesc& desc);
// Levels the data holds a face: one when the chain is generated (gpu.h TextureDesc::generateMips).
UINT texture_data_levels(const gpu::TextureDesc& desc);
TextureLevel texture_level(const gpu::TextureDesc& desc, UINT level);
// The whole tight block.
uint32_t texture_data_bytes(const gpu::TextureDesc& desc);
// Copies initial (texture_faces * texture_data_levels entries) into a block of texture_data_bytes(desc).
void pack_texture_data(const gpu::TextureDesc& desc, const gpu::SubData* initial, void* block);
// The entries of a block packed so, as CreateTexture takes them: `out` is replaced. Null `block`: none.
void tight_levels(const gpu::TextureDesc& desc, const void* block, std::vector<gpu::SubData>& out);

}  // namespace jet2::gxm
