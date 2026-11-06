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

// Spec M27-D3: the UVs a stage's vertices carry, their smallest and largest u and v. With every vertex's w positive (the
// certificate's own condition) a point of a triangle interpolates a convex combination of its vertices' UVs, so every
// UV a draw samples lies in its vertices' box.
struct UvBox { float u0 = 0, v0 = 0, u1 = 0, v1 = 0; };
// The same scan, which also gives stage 0's and stage 1's boxes (from Tex0 and Tex1; a stage without one samples the
// fixed program's default UV, (0, 0)) when it holds.
bool opaque_stage_vertices(const ArenaView& arena, const DrawCall& draw, UvBox boxes[2]);

// Spec M27-D3: what the certificate needs from a vertex run, which does not depend on the draw's transform: every
// position finite within 1e6 and every UV within 4096 (the scan's bounds), every diffuse alpha 255 (or no diffuse), the
// position box and each stage's UV box. A renderer keeps it for a resident run, whose bytes do not change until
// resident_epoch() moves, so a run drawn every frame is scanned once. summarize_stage_run checks the draw's layout as
// opaque_stage_vertices does.
struct RunSummary {
    float low[3] = {}, high[3] = {};
    UvBox boxes[2];
};
bool summarize_stage_run(const ArenaView& arena, const DrawCall& draw, RunSummary& out);
// The rest of the certificate, per draw: the material, the LOD biases and the transform's bounds, and every vertex's w
// positive with the scan's margin, (|w terms| + 1) / 256, checked at the box's eight corners in double precision (the
// least w and the greatest magnitude over the box are at corners).
bool summary_certifies(const RunSummary& summary, const DrawCall& draw);

// Spec M27-D3: the region certificate's texture half. For each level of a texture, which of its 4x4 blocks hold a texel
// that is not opaque, by opaque_texture_level's rule applied block by block (RGBA8: alpha below 255; BC1: a three-colour
// block with a selector 3; BC2: an explicit alpha below 15). A draw whose UV box reads only opaque blocks at every level
// cannot see a texel of alpha below 1 there, whatever its texture also holds elsewhere.
class TextureAlphaBlocks {
public:
    // A level's upload replaces its map; one the rule cannot read (format, size) leaves the level unmapped.
    void update(const TextureDesc& desc, uint32_t mip, const uint8_t* bytes, size_t size);
    // Every declared level mapped with no transparent block (the whole-texture certificate's answer).
    bool all_levels_opaque(const TextureDesc& desc) const;
    // Every declared level mapped: a region can be certified at all.
    bool region_possible(const TextureDesc& desc) const;
    // Whether every texel any sample of a UV in `box` can read is opaque, at every declared level: the bilinear
    // footprint (the texel at u * size - 0.5 and the next) and one texel of margin for the GPU's interpolation, under
    // the sampler's address modes (wrap reads modulo the size; clamp clamps to the edge; mirror is taken whole outside
    // [0, size)). A sampled texture only: a target's texels are the GPU's.
    bool region_opaque(const TextureDesc& desc, const Sampler& sampler, const UvBox& box) const;

private:
    struct Level {
        bool mapped = false, any = false;   // `any`: a transparent block exists
        uint32_t columns = 0, rows = 0, words = 0;   // blocks across, down, and 64-bit words a row
        std::vector<uint64_t> bits;          // rows * words, bit c of row r: block (c, r) is transparent
    };
    std::vector<Level> levels_;
};

// M17-D20: how many draws the certificate held for. A renderer calls note() once per draw with the certificate's own
// decision, before it chooses a program, so the count depends only on the draws and not on the program the renderer
// then selects (a cold or saturated GLES2 variant still counts). Two renderers over the same deterministic input
// report equal counts as long as both run the whole-texture certificate; the GXM renderer's region certificate (spec
// M27-D3) certifies more draws, so its count is the larger.
class OpaqueCounter {
public:
    uint64_t certified() const { return certified_; }
    void note(bool certificate_holds);
private:
    uint64_t certified_ = 0;
};
} // namespace rhi::detail
