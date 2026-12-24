// The pass type the GPU's hidden-surface removal sees for a draw: whether its fragment program can discard
// (punch-through) and whether it blends (translucent). Graphics Internals Guide 11.2 groups them opaque, then
// punch-through, then translucent; the census counts the draws of each and the changes between them.
#pragma once

#include <cstdint>

namespace jet2::gxm {

enum class PassType : uint8_t { kOpaque, kOpaqueDiscard, kBlended, kBlendedDiscard, kCount };

inline PassType pass_type(bool blended, bool discards) {
    return static_cast<PassType>((blended ? 2 : 0) + (discards ? 1 : 0));
}

}  // namespace jet2::gxm
