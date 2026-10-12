#pragma once
#include "xshader.h"
#include <array>

namespace xshader {
// M16-D3: conservative bounds collected from expanded, admitted bindings.
// Zero-initialized rows represent undeclared inputs/out-of-range constants.
struct VertexRange { float lower = 0, upper = 0; };
using VertexRange4 = std::array<VertexRange, 4>;
using VertexInputRanges = std::array<VertexRange4, 16>;
using VertexConstantRanges = std::array<VertexRange4, 192>;

struct VertexDomainOptions {
    bool require_nonnegative_point_size = false;
    // Enable only after the driver's strict vertex profile qualifies RCC's
    // finite clamps at signed zero (M16-D3). RCP/RSQ remain conservative.
    bool clamped_reciprocal_zero = false;
};

// Propagate one group of input ranges through a validated decoded program.
// Reject possible nonfinite arithmetic, including finite-binding RCP(0).
// This does not qualify GPU rounding, denormal intermediates or raster tails;
// driver/image qualification remains required (M16-D3/D8). Point draws can
// additionally require a nonnegative final oPts.x range (default zero).
bool vertex_intermediates_supported(const Program&, const VertexInputRanges&,
                                   const VertexConstantRanges&, std::string& reason,
                                   bool require_nonnegative_point_size = false);
bool vertex_intermediates_supported(const Program&, const VertexInputRanges&,
                                   const VertexConstantRanges&, std::string& reason,
                                   const VertexDomainOptions&);
} // namespace xshader
