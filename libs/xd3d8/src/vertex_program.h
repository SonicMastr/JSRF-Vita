#pragma once
// Draws with an NV2A vertex program (spec M3b §4.5, M3b-D2): the front's part. The front decides which vertex-program
// draws are refused, in today's order and with today's warnings (spec M18-D4.1); the back writes the viewport registers
// and produces the vertices (xd3d8_back/vertex_program.h).
#include <rhi/rhi.h>
#include <xd3d8_back/indexed_vertices.h>
#include <xd3d8_back/vertex_program.h>

#include <cstdint>

#include "device.h"
#include "draw_stats.h"
#include "shaders.h"
#include "vertex_path.h"

namespace xd3d8::detail {
bool gpu_vertex_recording_enabled();

// The refusals of a vertex-program draw, in two parts around the viewport registers, which today's code writes between
// them (FUN_0018F3B0's c[-38]/c[-37], write_viewport_constants), each warning once as today's code did:
//   - refused_before_constants: the program was not decoded (Vsh) or its declaration not read (Decl), both said at
//     CreateVertexShader; the stream stride is shorter than the declaration (Decl); the CPU route needs an opcode the
//     interpreter lacks (Vsh). Such a draw writes no constant.
//   - refused_after_constants, on the GPU route only: the shader has no GPU program (Vsh, with the lowerer's reason), the
//     stride does not fit rhi's 16-bit layout (Decl), or the target cannot take a VertexDrawData (Range); on the CPU
//     route a compacted draw (Vsh), which the recorder never makes. Such a draw has written the constants.
bool refused_before_constants(const VertexShaderState& shader, uint32_t stride, bool gpu, SkipReason& reason);
bool refused_after_constants(const VertexShaderState& shader, uint32_t stride, bool gpu, const ClipTarget& target,
                             bool compacted, SkipReason& reason);

// The bound render target and depth scale of the device (draw_state.h target_size, vertex_path.h depth_scale).
ClipTarget clip_target(const Device& d);

// write_viewport_constants over the device: its BackState, its depth target's scale, the kernel log.
void write_viewport_constants(Device& d);

// The whole vertex half of a vertex-program draw on the device, as one call: the refusals, the viewport registers
// between them, then the back's production (produce_program_vertices) into `frame`. False with `reason` set when the
// draw must be skipped. For the tests that drive it directly, and for the draws of plan Task T2.2, which still run in one
// piece.
bool record_program_vertices(Device& d, const VertexShaderState& shader, const uint8_t* vertices, uint32_t stride,
                             uint32_t count, rhi::FrameList& frame, rhi::DrawCall& call, SkipReason& reason,
                             const IndexedVertices* compacted = nullptr);

}  // namespace xd3d8::detail
