#pragma once
// The loops over texels of the alpha scan (alpha.cpp) and of the alpha grid (region.cpp): rows of BGRA8 alphas and of
// BC1 blocks, in plain code and in NEON (alpha_rows_neon.cpp; `rows` is the one the target has, and tests/mem compares
// the two against the same answers), and the alphas of a BC block. No division, and no branch that depends on a texel in
// the NEON form: the Cortex-A9 runs these over every texture it loads.
#include <cstddef>
#include <cstdint>

#include "gpu.h"

namespace jet2::gxm {

namespace portable {
// column[i] = min(column[i], values[i]) for i < count.
void lower_column(const uint8_t* values, uint32_t count, uint8_t* column);
// The same with values[i] the alpha of BGRA8 texel i of `row`.
void lower_column_bgra8(const uint8_t* row, uint32_t width, uint8_t* column);
// The smallest alpha of `width` BGRA8 texels; 255 for none.
uint8_t smallest_alpha_bgra8(const uint8_t* row, uint32_t width);
// How many of `width` BGRA8 texels have alpha 0.
uint32_t zero_alphas_bgra8(const uint8_t* row, uint32_t width);
// Whether any texel of `count` BC1 blocks is transparent: index 3 of a block of three colours (colour0 <= colour1).
bool transparent_in_bc1(const uint8_t* blocks, uint32_t count);
}  // namespace portable

namespace neon {
void lower_column(const uint8_t* values, uint32_t count, uint8_t* column);
void lower_column_bgra8(const uint8_t* row, uint32_t width, uint8_t* column);
uint8_t smallest_alpha_bgra8(const uint8_t* row, uint32_t width);
uint32_t zero_alphas_bgra8(const uint8_t* row, uint32_t width);
bool transparent_in_bc1(const uint8_t* blocks, uint32_t count);
}  // namespace neon

#if defined(__ARM_NEON)
namespace rows = neon;
#else
namespace rows = portable;
#endif

// The alphas of the 16 texels of a BC block, as block_texel_alpha (alpha.h) gives them one by one.
void block_alphas(gpu::Format format, const uint8_t* block, uint8_t (&alphas)[16]);

}  // namespace jet2::gxm
