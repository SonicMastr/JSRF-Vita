#pragma once
// How a gpu::TextureDesc (host/gpu.h) is stored for the Vita's sampler: texel format, layout, level offsets and bytes.
// No libgxm call here; textures_vita.cpp turns a plan into a SceGxmTexture.
//
// The sources of the storage rules: Graphics guide 6.3-6.5 (formats; swizzled is the default, block-compressed is
// always swizzled, padded to powers of two, mip chain and cube faces packed in one data region), VitaSDK psp2/gxm.h
// (texture alignment 16, the texture types; there is no 3D type), and our M16 check against the SDK's gxt_util.cpp
// (notes/2026-10-10-m16-gxm-mip-ownership.md): each level halves the enclosing power-of-two backing, UBC storage stops
// at one 4x4 block.
#include <cstdint>
#include <string>
#include <vector>

#include "gpu.h"

namespace jet2gxm {

enum class TexelFormat : uint8_t {
    Bgra8,   // SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB: D3D's B,G,R,A bytes, no reorder
    Ubc1,    // UBC1_ABGR (DXT1)
    Ubc2,    // UBC2_ABGR (DXT3)
    Ubc3,    // UBC3_ABGR (DXT5)
};
enum class TextureShape : uint8_t {
    Swizzled,   // power-of-two sizes: Morton order over texels (or blocks)
    Linear,     // other sizes: rows, stride a multiple of 8 texels
    Cube,       // six swizzled faces in a row
};

constexpr uint32_t kMaxTextureSize = 4096;   // Graphics guide: 4096x4096 maximum surface size
constexpr uint32_t kTextureDataAlignment = 16;   // SCE_GXM_TEXTURE_ALIGNMENT

inline bool is_block_compressed(TexelFormat texel) { return texel != TexelFormat::Bgra8; }
inline uint32_t block_bytes(TexelFormat texel) { return texel == TexelFormat::Ubc1 ? 8u : 16u; }

struct LevelPlan {
    uint32_t width, height;                   // what the caller's data holds
    uint32_t storage_width, storage_height;   // the texels the storage has room for
    uint32_t offset;                          // from the start of the face
    uint32_t bytes;
};

struct TexturePlan {
    TexelFormat texel = TexelFormat::Bgra8;
    TextureShape shape = TextureShape::Swizzled;
    uint32_t width = 0, height = 0;
    uint32_t levels = 1;            // levels the sampler sees
    uint32_t supplied_levels = 1;   // entries per face in the caller's SubData array
    uint32_t faces = 1;             // 6 for a cube
    uint32_t face_bytes = 0;
    uint32_t bytes = 0;             // the whole image, a multiple of kTextureDataAlignment
    uint32_t stride_bytes = 0;      // of a linear level; 0 when swizzled
    bool generate_mips = false;     // levels 1.. are box filtered from level 0
    std::vector<LevelPlan> level;   // one per level in the storage
    std::string note;               // where the storage differs from what was asked: log it once
};

uint32_t next_power_of_two(uint32_t value);
uint32_t full_level_count(uint32_t width, uint32_t height);
// Bytes of one tight row (of texels or of blocks) of a level of `width` texels.
uint32_t row_bytes(TexelFormat texel, uint32_t width);

// False and `err` when the Vita has no storage for this texture: HDR formats (the Vita keeps HDR off), depth textures
// and render targets (targets.h), sizes over 4096, compressed sizes that are not powers of two, non-square cubes.
bool plan_texture(const gpu::TextureDesc& desc, TexturePlan& out, std::string& err);

}  // namespace jet2gxm
