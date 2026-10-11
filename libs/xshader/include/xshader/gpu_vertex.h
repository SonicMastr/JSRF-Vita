#pragma once
// M16-D3/D8: shared decoded-program bindings for GPU source backends.
#include "xshader.h"

namespace xshader {
struct VertexGpuLimits {
    uint16_t declared_inputs = 0xFFFF;
    size_t attributes = 8;
    size_t constants = 96;
    bool relative_constants = false; // explicit admission of the complete 192-slot array
    // Export oPts/oB0/oB1 without widening the ordinary CPU VertexOut.
    bool auxiliary_outputs = false;
};
struct VertexGpuSource {
    // Helpers plus nv2a_vertex. The backend appends its native entry and
    // exactly one target conversion; numeric bindings do not create variants.
    // Outputs: pos, d0, d1, t0..t3 (vectors), fog (scalar), then optional
    // pts/b0/b1 (vectors). Cg additionally receives inputs[] as arguments.
    std::string source;
    std::vector<uint8_t> inputs;     // compact attribute locations in this order
    std::vector<uint8_t> constants;  // guest constant slots, biased by 96
    bool relative_constants = false;
    bool auxiliary_outputs = false;
};
} // namespace xshader
