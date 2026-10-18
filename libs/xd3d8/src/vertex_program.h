#pragma once
// Draws with an NV2A vertex program (spec M3b §4.5, M3b-D2): the program runs on the CPU (xshader) once per vertex of
// the draw's used range, and the results go to the GPU as pre-transformed ClipVertex values (rulings R5, R7).
#include <rhi/rhi.h>
#include <rhi/vertex_draw_pool.h>

#include <cstdint>

#include "device.h"
#include "draw_stats.h"
#include "indexed_vertices.h"
#include "shaders.h"
#include "vertex_path.h"

namespace xd3d8::detail {
bool gpu_vertex_recording_enabled();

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
// d.state.vs_constants[58] and [59], as FUN_0018F3B0 computes them for a program from the viewport SetViewport stored:
//   c[-38] = (W/2, -H/2, (MaxZ - MinZ) * zscale, 0)
//   c[-37] = (X + W/2 + 0.53125, Y + H/2 + 0.53125, MinZ * zscale, 0)
// with zscale = depth_scale(d) (vertex_path.h) and 0.53125 = kScreenSpaceOffset (default_state.h); anti-aliasing
// scales 1 and no -0.5: D3DMULTISAMPLE_NONE and MULTISAMPLEMODE never set (facts §2 "Inputs for this game"). The game
// never writes negative constants itself (facts §8 item 10), so overwriting them at each draw is safe.
void write_viewport_constants(Device& d);

// The vertex half of a draw that uses vertex shader `shader`: writes c[-38]/c[-37], runs the program once per vertex
// of the draw's used range (`count` vertices from `vertices`, `stride` bytes apart; the caller has bounds-checked the
// range), appends the ClipVertex results to `frame`'s arena, and sets call.vertices, call.layout, call.viewport (the
// full surface, ruling R7) and the vertex fields of call.program (PreTransformed; stage n samples oTn). Nothing else of
// `call` is touched. False with `reason` set when the draw must be skipped: Vsh (program not decoded, or an opcode the
// interpreter lacks) or Decl (declaration not readable, or longer than the stride); each cause is warned once.
//
// `compacted` (GPU vertex recording only, the one route the recorder compacts for): the draw's `count` vertices are
// compacted->count() vertices from `vertices`, in compacted->order(), and they are gathered straight into the arena
// (M16 plan, survey item 8: no intermediate copy). A compacted draw on the CPU route is refused (Vsh).
bool record_program_vertices(Device& d, const VertexShaderState& shader, const uint8_t* vertices, uint32_t stride,
                             uint32_t count, rhi::FrameList& frame, rhi::DrawCall& call, SkipReason& reason,
                             const IndexedVertices* compacted = nullptr);

}  // namespace xd3d8::detail
