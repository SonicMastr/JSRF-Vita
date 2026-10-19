#pragma once
// Draws with an NV2A vertex program, the back's production (spec M3b §4.5, M3b-D2; M18-D4.1): the viewport registers,
// then either the GPU route (the guest's vertices and the program's VertexDrawData, M16-D3) or the CPU route (the
// program run on the CPU once per vertex, its results pre-transformed ClipVertex values; rulings R5, R7). The front
// decides beforehand which draws are refused (its vertex_program.h), so production cannot refuse one.
#include <rhi/rhi.h>
#include <rhi/vertex_draw_pool.h>

#include <cstdint>

#include "xd3d8_back/back_log.h"
#include "xd3d8_back/back_state.h"
#include "xd3d8_back/indexed_vertices.h"
#include "xd3d8_back/vertex_shader_state.h"

namespace xd3d8::detail {

// The VertexDrawData pool every NV2A draw is made from (spec M18-D4a item 1, plan Task T2a.1 Step 1). Its sizes are 1.5
// times the peaks measured on the PC with GPU vertex recording (jsrf-native, deterministic, --renderer null
// --gxm-identities, which keeps three recordings in flight as the Vita does): of the NV2A draws, 20,480 bound 11 rows,
// 288 bound 13 and 414,099 all 192 (the programs that address the constants relatively), and at most 212 small and 810
// full draws were alive at once (rokkaku_stage.txt; fast_route213.txt peaked at 162 and 701). A draw its class has no
// slot for is made on the heap and counted (VertexDrawDataPool::Stats).
inline constexpr rhi::VertexDrawDataPool::Sizes kVertexDrawPoolSizes{320, 1216};
// The pool, made at the first call (Direct3D_CreateDevice, so its slots are reserved before the game loads) and never
// destroyed.
rhi::VertexDrawDataPool& vertex_draw_pool();

// c[-38] and c[-37], the NV2A viewport scale and offset registers (XFCTX_VPSCL 0x3A, XFCTX_VPOFF 0x3B; facts §2), into
// state.vs_constants[58] and [59], as FUN_0018F3B0 computes them for a program from the viewport SetViewport stored:
//   c[-38] = (W/2, -H/2, (MaxZ - MinZ) * zscale, 0)
//   c[-37] = (X + W/2 + 0.53125, Y + H/2 + 0.53125, MinZ * zscale, 0)
// with zscale the depth target's (vertex_path.h depth_scale_for) and 0.53125 = kScreenSpaceOffset; anti-aliasing
// scales 1 and no -0.5: D3DMULTISAMPLE_NONE and MULTISAMPLEMODE never set (facts §2 "Inputs for this game"), and
// another multisample type is warned about once. The game never writes negative constants itself (facts §8 item 10),
// so overwriting them at each draw is safe.
void write_viewport_constants(BackState& state, float zscale, const BackLog& log);

// The bound render target a draw's clip space is computed against (spec M8-D3), and its depth scale.
struct ClipTarget {
    float width = 0, height = 0, zscale = 0;
};

// The vertex half of a vertex-program draw the front accepted, after write_viewport_constants: appends the draw's
// vertices to `frame` and sets call.vertices, call.layout, call.viewport (the full surface, ruling R7), call.vertex_data
// (the GPU route) and the vertex fields of call.program. Nothing else of `call` is touched.
//   - `gpu`: the GPU route. The layout comes from the declaration, the VertexDrawData from the pool with the state's
//     constants and their generation, and the vertices are `count` vertices from `vertices`, `stride` bytes apart, or,
//     with `compacted`, the compacted->count() vertices compacted->order() names, gathered straight into the arena.
//   - otherwise the CPU route: the program runs on the worker pool over the `count` vertices into the arena.
// With `resident` (spec M18-D4.11, the GPU route, never compacted) the draw names the vertices where they lie instead of
// copying them.
// False only when the pool refuses a draw the front accepted, which its checks rule out; it is said once through `log`.
bool produce_program_vertices(BackState& state, const VertexShaderState& shader, const uint8_t* vertices,
                              uint32_t stride, uint32_t count, const ClipTarget& target, bool gpu,
                              rhi::FrameList& frame, rhi::DrawCall& call, const BackLog& log,
                              const IndexedVertices* compacted = nullptr, bool resident = false);

}  // namespace xd3d8::detail
