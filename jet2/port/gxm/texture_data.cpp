#include "texture_data.h"

#include <cstring>

namespace jet2::gxm {

namespace {

UINT halved(UINT size, UINT level) { return size >> level > 0 ? size >> level : 1; }

// Bytes of a 4x4 block, or 0 for a format of single texels.
uint32_t block_bytes(gpu::Format format) {
    switch (format) {
        case gpu::FORMAT_BC1: return 8;
        case gpu::FORMAT_BC2:
        case gpu::FORMAT_BC3: return 16;
        default: return 0;
    }
}

uint32_t texel_bytes(gpu::Format format) { return format == gpu::FORMAT_FLOAT16 ? 8 : 4; }

}  // namespace

UINT texture_faces(const gpu::TextureDesc& desc) { return desc.kind == gpu::KIND_CUBE ? 6 : 1; }

UINT texture_data_levels(const gpu::TextureDesc& desc) { return desc.generateMips ? 1 : desc.levels; }

TextureLevel texture_level(const gpu::TextureDesc& desc, UINT level) {
    TextureLevel out;
    out.width = halved(desc.width, level);
    out.height = halved(desc.height, level);
    out.depth = desc.kind == gpu::KIND_3D ? halved(desc.depth, level) : 1;
    const uint32_t block = block_bytes(desc.format);
    out.row_bytes = block ? (out.width + 3) / 4 * block : out.width * texel_bytes(desc.format);
    out.rows = block ? (out.height + 3) / 4 : out.height;
    return out;
}

uint32_t texture_data_bytes(const gpu::TextureDesc& desc) {
    uint32_t face = 0;
    for (UINT level = 0; level < texture_data_levels(desc); level++) face += texture_level(desc, level).bytes();
    return face * texture_faces(desc);
}

void pack_texture_data(const gpu::TextureDesc& desc, const gpu::SubData* initial, void* block) {
    auto* to = static_cast<uint8_t*>(block);
    const UINT levels = texture_data_levels(desc);
    for (UINT face = 0; face < texture_faces(desc); face++) {
        for (UINT level = 0; level < levels; level++) {
            const gpu::SubData& sub = initial[face * levels + level];
            const TextureLevel layout = texture_level(desc, level);
            for (UINT slice = 0; slice < layout.depth; slice++) {
                const auto* from = static_cast<const uint8_t*>(sub.data) + static_cast<size_t>(slice) * sub.slicePitch;
                for (uint32_t row = 0; row < layout.rows; row++) {
                    std::memcpy(to, from + static_cast<size_t>(row) * sub.rowPitch, layout.row_bytes);
                    to += layout.row_bytes;
                }
            }
        }
    }
}

void tight_levels(const gpu::TextureDesc& desc, const void* block, std::vector<gpu::SubData>& out) {
    out.clear();
    if (!block) return;
    const auto* at = static_cast<const uint8_t*>(block);
    for (UINT face = 0; face < texture_faces(desc); face++) {
        for (UINT level = 0; level < texture_data_levels(desc); level++) {
            const TextureLevel layout = texture_level(desc, level);
            out.push_back(gpu::SubData{at, layout.row_bytes, layout.row_bytes * layout.rows});
            at += layout.bytes();
        }
    }
}

}  // namespace jet2::gxm
