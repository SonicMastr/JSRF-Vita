#pragma once
// The CPU side of the vertex path (spec M3b §4.3 "Vertex path"; rulings R5, R7): FVF layouts (facts §6),
// pre-transformed vertices in clip space (facts §1, §2), and primitive conversion (facts §9).
#include <rhi/rhi.h>

#include <cstdint>
#include <vector>

#include "xd3d8_back/back_log.h"
#include "xd3d8_back/d3d_layouts.h"

namespace xd3d8::detail {

// A pre-transformed vertex as the CPU writes it (ruling R5): XYZRHW vertices here, interpreter output in Task 10.
// position is in clip space; diffuse and specular are (R, G, B, A) floats, not BGRA bytes; uv[n] are the four
// coordinates texture stage n reads (spec M5-D5: all four stages, w included, which PROJECT2D divides by).
struct ClipVertex {
    float position[4];
    float diffuse[4];
    float specular[4];
    float uv[4][4];
};
static_assert(sizeof(ClipVertex) == 112);

rhi::VertexLayout clip_vertex_layout();

// What an FVF code puts in a vertex, in the order the XDK's parser 0x0018FA90 accumulates offsets (facts §6).
struct FvfInfo {
    bool xyzrhw = false;              // position FLOAT4 (x, y in pixels, z in [0, 1], 1/w), otherwise FLOAT3
    uint32_t stride = 0;              // bytes per vertex
    int normal = -1;                  // byte offsets; -1 = absent
    int diffuse = -1;                 // D3DCOLOR: bytes B, G, R, A
    int specular = -1;
    uint32_t tex_count = 0;           // texture-coordinate sets (TEXCOUNT), at most 4
    uint32_t tex_offset[4] = {};
    uint32_t tex_floats[4] = {};      // 1-4 floats per set
};

// False, with a warning once per code through `log`, for an FVF xd3d8 cannot read: no position, more than four sets, or
// bits that are not FVF bits (0xE000). 0x1000, 0x020 and 0x001 are ignored, as the XDK ignores them.
bool fvf_info(DWORD fvf, FvfInfo& info, const BackLog& log);
// Position, normal, diffuse, specular (UByte4Norm, BGRA: the fixed vertex shader swizzles, spec §4.3) and the four
// coordinate sets (spec M5-D5). Weights of XYZB1-B4 are in the stride only.
rhi::VertexLayout fvf_vertex_layout(const FvfInfo& info);
bool fvf_layout(DWORD fvf, rhi::VertexLayout& layout, const BackLog& log);

// Ruling R7: NV2A hardware window coordinates (x_hw, y_hw, z_hw, w) to clip space for a width x height surface.
// x_hw and y_hw are first truncated to 1/16 pixel (xemu roundScreenCoords; facts §2), then ndc.x = 2 x_hw / W - 1,
// ndc.y = 1 - 2 y_hw / H, depth = z_hw / zscale, clip = (ndc.x w, ndc.y w, depth w, w), with w first clamped away
// from 0 and infinity to +-[2^-64, 2^64] as xemu does (clampAwayZeroInf; facts §1, §4). XYZRHW and vertex-program
// draws (Task 10) both go through it.
void hw_to_clip(const float hw[4], float width, float height, float zscale, float clip[4]);
// An XYZRHW position: x_hw = x + 0.53125, y_hw = y + 0.53125 (kScreenSpaceOffset), z_hw = z * zscale (z is D3D depth
// in [0, 1]; the viewport's MinZ/MaxZ do not apply), w = 1 / rhw; then hw_to_clip (with its 1/16 snap).
void xyzrhw_to_clip(const float xyzrhw[4], float width, float height, float zscale, float clip[4]);
// The depth buffer's scale for a depth target of format `depth_format_code` (FUN_00192D90; facts §1); 0 for none.
float depth_scale_for(DWORD depth_format_code);
// One XYZRHW vertex of `info`'s layout as a ClipVertex. uv[n] takes coordinate set tex_set[n] (stage n's
// TEXCOORDINDEX) as (u, v, 0, 1), or (u, v, s, 1) / (u, v, s, q) for 3 and 4-float sets; a set the vertex lacks reads
// (0, 0, 0, 1). Missing DIFFUSE reads opaque white, missing SPECULAR 0 (spec §4.3).
void xyzrhw_vertex(const uint8_t* vertex, const FvfInfo& info, const uint32_t tex_set[4], float width, float height,
                   float zscale, ClipVertex& out);

// NV097_SET_BEGIN_END_OP 1-10 (facts §9; M16 remaining primitive conversions).
enum class PrimConversion { Direct, QuadListToTriangles, FanToTriangles, LineLoopToStrip, QuadStripToTriangles,
                            Unsupported };
PrimConversion convert_primitive(DWORD d3dpt, rhi::Prim& prim);
// Assemble through input positions before narrowing vertex indices. Indexed draws can contain more than 65536
// inputs; non-indexed callers must bound their vertex count to 65536. Source indices are rebased by `base`.
void converted_indices(PrimConversion conversion, uint32_t count, std::vector<uint16_t>& out,
                       const uint16_t* source = nullptr, uint16_t base = 0);
// How many indices converted_indices makes for `count` inputs, without making them: the front decides an empty draw from
// it (spec M18-D4.1) and the back makes the indices. Direct: `count`.
uint32_t converted_index_count(PrimConversion conversion, uint32_t count);
// Quad (a, b, c, d) -> triangles (a, b, c), (a, c, d), keeping the quad's winding; a trailing partial quad is dropped.
void quad_list_indices(uint32_t vertex_count, std::vector<uint16_t>& out);
// Fan -> (0, i, i + 1) for i = 1 .. n - 2.
void fan_indices(uint32_t vertex_count, std::vector<uint16_t>& out);
// The vertex or index count rhi accepts for `prim` (rhi validate): lists drop a trailing partial primitive; a strip
// too short for one primitive draws nothing (0).
uint32_t drawable_count(rhi::Prim prim, uint32_t count);

}  // namespace xd3d8::detail
