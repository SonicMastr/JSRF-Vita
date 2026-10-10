#pragma once
// M16-D3: pure NV2A-to-GLSL lowering. The caller supplies expanded inputs,
// numeric constants and the window-to-clip tail; no guest pointers survive.
#include "xshader.h"

namespace xshader {
struct VertexGlslLimits {
    uint16_t declared_inputs = 0xFFFF;
    size_t attributes = 8;
    size_t constants = 96;
    bool relative_constants = false; // explicit admission of the complete 192-slot array
    // Export oPts/oB0/oB1 for backends that consume them. The ordinary entry
    // signature/cache identity and CPU VertexOut stride stay unchanged.
    bool auxiliary_outputs = false;
};

struct VertexGlsl {
    // Declarations/helpers plus nv2a_vertex(out pos, d0, d1, t0..t3, fog).
    // With auxiliary_outputs, append (out pts, out b0, out b1), all vec4.
    // The caller appends main(), including exactly one target conversion.
    std::string source;
    std::vector<uint8_t> inputs;     // attribute locations in this order
    std::vector<uint8_t> constants;  // guest constant slots, biased by 96
    bool relative_constants = false;
    bool auxiliary_outputs = false;
};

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
