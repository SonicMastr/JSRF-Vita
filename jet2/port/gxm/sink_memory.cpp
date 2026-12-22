#include "sink_memory.h"

#include <cstring>

#include "texture_formats.h"

namespace jet2::gxm {
namespace {

constexpr uint32_t kPage = 4096;
constexpr uint32_t kCubeSide = 8;

constexpr uint32_t page_aligned(uint32_t bytes) { return (bytes + kPage - 1) & ~(kPage - 1); }

bool white_plan(gpu::Kind kind, uint32_t side, jet2gxm::TexturePlan& plan, std::string& err) {
    gpu::TextureDesc desc;
    desc.width = desc.height = side;
    desc.kind = kind;
    return jet2gxm::plan_texture(desc, plan, err);
}

}  // namespace

SinkMemory::~SinkMemory() {
    if (block_.base != nullptr) memory_.unmap_block(block_);
}

bool SinkMemory::init(std::string& err) {
    jet2gxm::TexturePlan flat, cube;
    if (!white_plan(gpu::KIND_2D, 1, flat, err) || !white_plan(gpu::KIND_CUBE, kCubeSide, cube, err)) return false;

    // Indices first, then the two white textures, then the scratch areas.
    const uint32_t flat_at = 64;
    const uint32_t cube_at = page_aligned(flat_at + flat.bytes);
    const uint32_t scratch_at = page_aligned(cube_at + cube.bytes);
    const uint32_t bytes = jet2gxm::round_to_granule(scratch_at + kFrames * kScratchBytes,
                                                     jet2gxm::MemoryKind::UncachedMain);
    if (!memory_.map_block("gxm-sink", jet2gxm::MemoryKind::UncachedMain, jet2gxm::MemoryAccess::Read, bytes, block_,
                           err))
        return false;
    scratch_ = block_.base + scratch_at;

    static const uint16_t kQuad[4] = {0, 1, 2, 3};
    std::memcpy(block_.base, kQuad, sizeof kQuad);
    quad_indices_ = reinterpret_cast<const uint16_t*>(block_.base);
    std::memset(block_.base + flat_at, 0xFF, flat.bytes);
    std::memset(block_.base + cube_at, 0xFF, cube.bytes);
    if (!calls::texture_init(&white_2d_, flat, block_.base + flat_at) ||
        !calls::texture_init(&white_cube_, cube, block_.base + cube_at)) {
        err = "gxm: cannot make the white textures";
        return false;
    }
    return true;
}

uint8_t* SinkMemory::allocate(uint32_t bytes, uint32_t alignment) {
    const uint32_t at = (used_ + alignment - 1) & ~(alignment - 1);
    if (at > kScratchBytes || bytes > kScratchBytes - at) return nullptr;
    used_ = at + bytes;
    return scratch_ + area_ * kScratchBytes + at;
}

}  // namespace jet2::gxm
