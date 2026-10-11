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
bool build_cg_vertex(const Program&, const VertexCgLimits&, VertexCg& out, std::string& reason);
} // namespace xshader
