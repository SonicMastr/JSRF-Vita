#pragma once
#include <rhi/gxm_combiner_bank.h>
#include <rhi/draw_types.h>
#include <string>

namespace rhi::gxm {
GxmCombinerKey combiner_key(const DrawCall&);
const GxmCombinerBankEntry* match_combiner_bank(GxmCombinerBank, const DrawCall&);
// Offline only. Shares the stage/final arithmetic lowering with GLSL;
// native sampling preserves the qualified point/float interpolation path.
bool build_combiner_cg(const GxmCombinerKey&, std::string&, std::string& reason);
} // namespace rhi::gxm
