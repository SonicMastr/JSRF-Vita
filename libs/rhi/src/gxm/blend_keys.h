#pragma once
#include <rhi/draw_types.h>
#include <array>
#include <optional>

namespace rhi::gxm {
// GXM patches blend/mask into a fragment program (SDK graphics guide 4.6).
// Keep only state that changes that program; dynamic raster/depth state is
// independent. This bring-up bound is not the production USSE budget.
// The owning cache fixes its source program/profile/layout/output format.
// This diagnostic fragment shader has no discard or depth side effects;
// SDK guide 4.6 warns that a zero mask disables fragment execution.
struct BlendKey {
    bool enabled = false;
    uint8_t mask = 15;
    BlendOp op = BlendOp::Add;
    BlendFactor src = BlendFactor::One, dst = BlendFactor::Zero;
    BlendFactor alpha_src = BlendFactor::One, alpha_dst = BlendFactor::Zero;
};
bool operator==(const BlendKey& a, const BlendKey& b);
BlendKey blend_key(const PipelineState& state);
constexpr unsigned kMaxBlendPrograms = 32;
class BlendKeys {
public:
    // No eviction: programs can be referenced by outstanding fragment work.
    // A copied registry can preflight an entire frame atomically.
    std::optional<unsigned> add(const BlendKey& key);
    unsigned size() const { return size_; }
    const BlendKey& operator[](unsigned index) const { return keys_[index]; }
private:
    std::array<BlendKey, kMaxBlendPrograms> keys_{};
    unsigned size_ = 0;
};
} // namespace rhi::gxm
