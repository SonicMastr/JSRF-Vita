#pragma once
// M16: bounded certificates for the opaque two-texture stage material.
#include <cstdint>
#include <vector>
#include "rhi/draw_types.h"
#include "rhi/rhi.h"

namespace rhi::detail {
bool opaque_texture_level(TextureFormat format, uint32_t width, uint32_t height,
                          const uint8_t* bytes, size_t size);
struct TextureAlphaLevels {
    uint32_t opaque = 0;
    void update(const TextureDesc& desc, uint32_t mip, const uint8_t* bytes, size_t size);
    bool all_opaque(const TextureDesc& desc) const;
};
bool opaque_stage_material(const DrawCall& draw);
// `arena` is the frame's (FrameList::arena(): a heap vector or a lent block, spec M17-D5a).
bool opaque_stage_vertices(const ArenaView& arena, const DrawCall& draw);

// M17-D20: how many draws the certificate held for. A renderer calls note() once per draw with the certificate's own
// decision, before it chooses a program, so the count depends only on the draws and not on the program the renderer
// then selects (a cold or saturated GLES2 variant still counts). Two renderers over the same deterministic input
// therefore report equal counts, which M17-D17 compares.
class OpaqueCounter {
public:
    uint64_t certified() const { return certified_; }
    void note(bool certificate_holds);
private:
    uint64_t certified_ = 0;
};
} // namespace rhi::detail
