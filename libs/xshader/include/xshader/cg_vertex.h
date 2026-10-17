#pragma once
#include "gpu_vertex.h"
namespace xshader {
using VertexCgLimits = VertexGpuLimits;
using VertexCg = VertexGpuSource;
// Native offline Cg (SDK Graphics guide sections 5.1/5.2), not GLSL passed
// through vitaGL. Uniforms are globals; bound inputs follow the output
// arguments of nv2a_vertex in inputs[] order. The backend appends main(),
// stream semantics and target conversion. All decoded operations share the
// GLSL emitter's instruction/source/destination rules (M16-D3/D8).
//
// Constants (M17-D6; the GLSL keeps plain uniforms): a static program declares
//   #pragma register_buffer BUFFER[0]
//   uniform float4 nv_constant_<slot> : BUFFER[0];   (ascending slot order)
// and a relative-addressed one
//   #pragma memory_buffer BUFFER[0]
//   uniform float4 nv_constants[192] : BUFFER[0];    (index = slot)
// except the bounded lowering of a relative-addressed program, whose buffer has a zero row before and after the 192
// registers (every relative read outside c[-96..95] lands on one; glsl_vertex.cpp padded_constants):
//   uniform float4 nv_constants[194] : BUFFER[0];    (index = slot + 1)
// A user buffer is never dead-stripped and is laid out in declaration order, so
// the buffer is the run of float4 registers VertexDrawData::constants() holds.
bool build_cg_vertex(const Program&, const VertexCgLimits&, VertexCg& out, std::string& reason);
} // namespace xshader
