#include "blend_keys.h"

namespace rhi::gxm {
namespace {
BlendFactor alpha_factor(BlendFactor factor) {
    // RHI M3b blend contract: color factors use their alpha lane.
    // SRC_ALPHA_SATURATE has alpha factor one, qualified by device pixels.
    switch (factor) {
    case BlendFactor::SrcColor: return BlendFactor::SrcAlpha;
    case BlendFactor::OneMinusSrcColor: return BlendFactor::OneMinusSrcAlpha;
    case BlendFactor::DstColor: return BlendFactor::DstAlpha;
    case BlendFactor::OneMinusDstColor: return BlendFactor::OneMinusDstAlpha;
    case BlendFactor::SrcAlphaSaturate: return BlendFactor::One;
    default: return factor;
    }
}
}
bool operator==(const BlendKey& a, const BlendKey& b) {
    return a.enabled == b.enabled && a.mask == b.mask && a.op == b.op &&
        a.src == b.src && a.dst == b.dst && a.alpha_src == b.alpha_src && a.alpha_dst == b.alpha_dst;
}
BlendKey blend_key(const PipelineState& state) {
    BlendKey key;
    key.mask = state.color_write_mask;
    if (!state.blend_enable || key.mask == 0) return key;
    key.enabled = true;
    key.op = state.blend_op;
    if (key.op == BlendOp::Min || key.op == BlendOp::Max) {
        // SDK graphics guide 4.6: GXM MIN/MAX require ONE factors. These RHI
        // operations select unweighted source/destination, including alpha.
        key.src = key.dst = key.alpha_src = key.alpha_dst = BlendFactor::One;
    } else {
        key.src = state.src; key.dst = state.dst;
        key.alpha_src = alpha_factor(state.src); key.alpha_dst = alpha_factor(state.dst);
    }
    return key;
}
std::optional<unsigned> BlendKeys::add(const BlendKey& key) {
    for (unsigned i = 0; i < size_; ++i) if (keys_[i] == key) return i;
    if (size_ == keys_.size()) return {};
    keys_[size_] = key;
    return size_++;
}
} // namespace rhi::gxm
