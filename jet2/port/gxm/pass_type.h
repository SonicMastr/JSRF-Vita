// The pass type the GPU's hidden-surface removal sees for a draw: whether its fragment program can discard
// (punch-through) and whether it blends (translucent). Graphics Internals Guide 11.2 groups them opaque, then
// punch-through, then translucent; the census counts the draws of each and the changes between them.
#pragma once

#include <cstdint>
#include <cstring>

namespace jet2::gxm {

enum class PassType : uint8_t { kOpaque, kOpaqueDiscard, kBlended, kBlendedDiscard, kCount };

inline PassType pass_type(bool blended, bool discards) {
    return static_cast<PassType>((blended ? 2 : 0) + (discards ? 1 : 0));
}

// The pass type JET2_GXM_SKIP_PASS names; kCount for anything else, which leaves nothing out.
inline PassType pass_type_named(const char* name) {
    static const char* const kNames[] = {"opaque", "opaque-discard", "blended", "blended-discard"};
    static_assert(sizeof kNames / sizeof kNames[0] == static_cast<int>(PassType::kCount), "a name a pass type");
    for (int i = 0; name != nullptr && i < static_cast<int>(PassType::kCount); ++i)
        if (std::strcmp(name, kNames[i]) == 0) return static_cast<PassType>(i);
    return PassType::kCount;
}

}  // namespace jet2::gxm
