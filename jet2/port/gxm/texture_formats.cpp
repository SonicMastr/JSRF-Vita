#include "texture_formats.h"

#include <algorithm>

namespace jet2gxm {

namespace {

uint32_t align_up(uint32_t value, uint32_t alignment) { return (value + alignment - 1) / alignment * alignment; }
bool is_power_of_two(uint32_t value) { return value != 0 && (value & (value - 1)) == 0; }

void add_note(TexturePlan& plan, const std::string& text) {
    if (!plan.note.empty()) plan.note += "; ";
    plan.note += text;
}

// The levels of one face. Swizzled levels halve the enclosing power-of-two backing; a block-compressed level never
// goes below one 4x4 block.
void place_swizzled_levels(TexturePlan& plan) {
    const uint32_t backing_width = next_power_of_two(plan.width);
    const uint32_t backing_height = next_power_of_two(plan.height);
    uint32_t offset = 0;
    for (uint32_t i = 0; i < plan.levels; ++i) {
        LevelPlan level{};
        level.width = std::max(plan.width >> i, 1u);
        level.height = std::max(plan.height >> i, 1u);
        const uint32_t smallest = is_block_compressed(plan.texel) ? 4u : 1u;
        level.storage_width = std::max(backing_width >> i, smallest);
        level.storage_height = std::max(backing_height >> i, smallest);
        level.offset = offset;
        level.bytes = is_block_compressed(plan.texel)
                          ? level.storage_width / 4 * (level.storage_height / 4) * block_bytes(plan.texel)
                          : level.storage_width * level.storage_height * 4;
        offset += level.bytes;
        plan.level.push_back(level);
    }
    plan.face_bytes = offset;
}

// One linear level, stride 8 texels: the stride sceGxmTextureInitLinear assumes (our M17 finding,
// libs/rhi/src/gxm/m17/vita/texture_arena_vita.h; the guide only says "implicit stride").
void place_linear_level(TexturePlan& plan) {
    LevelPlan level{};
    level.width = plan.width;
    level.height = plan.height;
    level.storage_width = align_up(plan.width, 8);
    level.storage_height = plan.height;
    level.offset = 0;
    level.bytes = level.storage_width * level.storage_height * 4;
    plan.level.push_back(level);
    plan.stride_bytes = level.storage_width * 4;
    plan.face_bytes = level.bytes;
}

bool texel_of(gpu::Format format, TexelFormat& texel, std::string& err) {
    switch (format) {
        case gpu::FORMAT_BGRA8: texel = TexelFormat::Bgra8; return true;
        case gpu::FORMAT_BC1: texel = TexelFormat::Ubc1; return true;
        case gpu::FORMAT_BC2: texel = TexelFormat::Ubc2; return true;
        case gpu::FORMAT_BC3: texel = TexelFormat::Ubc3; return true;
        case gpu::FORMAT_DEPTH: err = "a depth texture is a target, not a sampled texture"; return false;
        case gpu::FORMAT_FLOAT16:
        case gpu::FORMAT_HDR10: err = "HDR formats are not supported on the Vita (HDR is off)"; return false;
    }
    err = "unknown texture format";
    return false;
}

}  // namespace

uint32_t next_power_of_two(uint32_t value) {
    uint32_t result = 1;
    while (result < value) result <<= 1;
    return result;
}

uint32_t full_level_count(uint32_t width, uint32_t height) {
    uint32_t side = std::max(width, height), count = 1;
    while (side > 1) {
        side >>= 1;
        ++count;
    }
    return count;
}

uint32_t row_bytes(TexelFormat texel, uint32_t width) {
    return is_block_compressed(texel) ? (width + 3) / 4 * block_bytes(texel) : width * 4;
}

bool plan_texture(const gpu::TextureDesc& desc, TexturePlan& out, std::string& err) {
    out = TexturePlan{};
    if (!texel_of(desc.format, out.texel, err)) return false;
    if (desc.target) {
        err = "render targets are stored by targets.h";
        return false;
    }
    if (desc.width == 0 || desc.height == 0 || (desc.levels == 0 && !desc.generateMips) ||
        desc.width > kMaxTextureSize || desc.height > kMaxTextureSize) {
        err = "bad texture size " + std::to_string(desc.width) + "x" + std::to_string(desc.height) + " with " +
              std::to_string(desc.levels) + " levels";
        return false;
    }
    out.width = desc.width;
    out.height = desc.height;
    const bool power_of_two = is_power_of_two(desc.width) && is_power_of_two(desc.height);
    const uint32_t full = full_level_count(desc.width, desc.height);
    out.levels = std::min<uint32_t>(desc.levels, full);
    out.supplied_levels = desc.generateMips ? 1 : desc.levels;

    if (is_block_compressed(out.texel) && !power_of_two) {
        // The guide pads such textures, but the coordinates would then need scaling. The game's compressed data comes
        // from Xbox swizzled formats, which are powers of two.
        err = "a compressed texture of " + std::to_string(desc.width) + "x" + std::to_string(desc.height) +
              " is not a power of two";
        return false;
    }
    if (desc.generateMips) {
        if (is_block_compressed(out.texel)) {
            out.levels = 1;
            add_note(out, "compressed mips are not generated; one level");
        } else if (!power_of_two) {
            out.levels = 1;
            add_note(out, "mips of a non-power-of-two texture are not generated; one level");
        } else {
            out.levels = full;
            out.generate_mips = true;
        }
    }

    if (desc.kind == gpu::KIND_CUBE) {
        if (desc.width != desc.height || !power_of_two) {
            err = "a cube face must be a square power of two";
            return false;
        }
        // Only level 0: how SGX pads the mip chains of the faces is not documented in the guide.
        if (out.levels > 1) add_note(out, "cube mips are dropped; level 0 only");
        out.levels = 1;
        out.generate_mips = false;
        out.faces = 6;
        out.shape = TextureShape::Cube;
        place_swizzled_levels(out);
    } else {
        // libgxm has no 3D texture type (Graphics guide 12.1; psp2/gxm.h SceGxmTextureType).
        if (desc.kind == gpu::KIND_3D) add_note(out, "volume texture stored as its first slice");
        if (power_of_two) {
            out.shape = TextureShape::Swizzled;
            place_swizzled_levels(out);
        } else {
            if (out.levels > 1) add_note(out, "non-power-of-two texture keeps one level");
            out.levels = 1;
            out.shape = TextureShape::Linear;
            place_linear_level(out);
        }
    }
    out.bytes = align_up(out.face_bytes * out.faces, kTextureDataAlignment);
    return true;
}

}  // namespace jet2gxm
