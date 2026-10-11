#pragma once
#include <rhi/gxm_combiner_bank.h>
#include "blend_keys.h"

namespace rhi::gxm {
struct CombinerProgramKey {
    const GxmCombinerBankEntry* entry = nullptr;
    BlendKey blend;
};
bool operator==(const CombinerProgramKey&, const CombinerProgramKey&);
// No eviction while fragment commands may retain patched programs.
class CombinerKeys {
  public:
    std::optional<unsigned> add(const CombinerProgramKey&);
    unsigned size() const { return size_; }
    const CombinerProgramKey& operator[](unsigned i) const { return keys_[i]; }

  private:
    unsigned size_ = 0;
    std::array<CombinerProgramKey, 32> keys_{};
};
} // namespace rhi::gxm
