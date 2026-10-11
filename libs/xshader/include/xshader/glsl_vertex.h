#pragma once
// M16-D3: pure NV2A-to-GLSL lowering. The caller supplies expanded inputs,
// numeric constants and the window-to-clip tail; no guest pointers survive.
#include "gpu_vertex.h"

namespace xshader {
using VertexGlslLimits = VertexGpuLimits;
using VertexGlsl = VertexGpuSource;

// False clears out and supplies a fallback reason. Relative constants are
// refused unless the caller explicitly admits all 192 slots. Backend compile
// rejection still retains CPU execution on drivers with smaller budgets.
bool build_glsl_vertex(const Program&, const VertexGlslLimits&, VertexGlsl& out, std::string& reason);

// M16-D3: GPUs do not promise host denormal/NaN behavior. Before admission,
// inspect only the bindings used by this lowering. Nonfinite or subnormal
// data or magnitude above 2^62 keeps the draw on the CPU; zero (including -0)
// passes this check. 2^62 leaves headroom for one four-product float32 dot.
// This is a necessary admission check, not proof that the compiler preserves
// exceptional intermediate results. Driver/profile qualification is separate.
bool glsl_vertex_data_supported(const VertexGlsl&, const float (&constants)[192][4],
                                const VertexIn&, std::string& reason);
} // namespace xshader
