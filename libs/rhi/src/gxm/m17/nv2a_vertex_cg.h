#pragma once
// M17 native GXM renderer: the Cg source of an NV2A vertex program (spec M17-D9, D6; plan Task 19). Portable code.
//
// The program has two parts. The NV2A body, `nv2a_vertex`, is xshader::build_cg_vertex: the decoded instructions with
// the strict, bounded or native (spec M27-D2) arithmetic, its constants declared as a user buffer (xshader/cg_vertex.h). The wrapper added
// here is `main`, which feeds the body its inputs, converts the window coordinates the body produces into clip space,
// and writes the varyings the combiner and stage fragment programs read.
//
// Interface of the compiled program, which the renderer (plan Task 25) and the bank builder rely on:
//   inputs      float4 nv_input_<n> : ATTR<n> for every register vn the program reads (VertexProgramSnapshot::
//               used_inputs(), ascending). A register the draw's layout lacks is fed from the zero stream, so the
//               program does not depend on the layout and one program serves every vertex declaration.
//   constants   static: `#pragma register_buffer BUFFER[0]`, then `uniform float4 nv_constant_<slot> : BUFFER[0]` in
//               ascending slot order; relative: `#pragma memory_buffer BUFFER[0]`, then
//               `uniform float4 nv_constants[192] : BUFFER[0]`, or for the bounded and native lowerings `nv_constants[194]`, a
//               zero row, the 192 registers and a zero row. The bytes are UniformPlanner::nv2a_constants.
//   default     four float4 scalars, written by name after every sceGxmBeginScene and program change (M17-D6):
//   uniforms    `nv_target` (width, height, depth scale of the bound target), `nv_texture_scale01` and
//               `nv_texture_scale23` (the UV scales of stages 0/1 and 2/3, as xy and zw), and `nv_special`, the
//               body's constant {NaN, +inf, -inf, FLT_MAX} that keeps the compiler from folding the NV2A's exceptional
//               arithmetic (the GLES2 backend uploads it once per program). 16 words, DefaultValues::kMaxWords. The
//               compiler strips the ones a program does not read (a bounded program may not read nv_special), so the
//               renderer looks each up by name and skips a missing one.
//   outputs     POSITION, COLOR0 (diffuse), COLOR1 (specular), TEXCOORD0-3 (one contiguous range, so a fragment
//               program is patched without a vertex program, M17-D9), and with `points` also PSIZE. The body's fog
//               factor and back colours are computed as the GLSL does, and no fragment program reads them, so they
//               are not exported.
#include <string>

#include <rhi/vertex_payload.h>
#include <xshader/gpu_vertex.h>

namespace rhi::gxm::m17 {

// The Cg of `snapshot`'s program lowered with `arithmetic`. `points` is the primitive class: the lowering then exports
// oPts, oB0 and oB1 (xshader::VertexGpuLimits::auxiliary_outputs) and the program writes PSIZE = max(1, oPts.x), as the
// GLES2 point variant does. Returns an empty string, with the cause in `reason`, if the program cannot be lowered.
std::string build_nv2a_vertex_cg(const VertexProgramSnapshot& snapshot, xshader::VertexArithmetic arithmetic,
                                 bool points, std::string& reason);
// The same, for a caller that has no use for the reason.
std::string build_nv2a_vertex_cg(const VertexProgramSnapshot& snapshot, xshader::VertexArithmetic arithmetic,
                                 bool points);

}  // namespace rhi::gxm::m17
