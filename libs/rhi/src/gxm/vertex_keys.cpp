#include "vertex_keys.h"
#include "diagnostic_support.h"
namespace rhi::gxm {
VertexFragment vertex_fragment(const DrawCall& draw) {
    if (full_fragment(draw)) return VertexFragment::Full;
    if (!program_reads_texture(draw.program,0)) return VertexFragment::Color;
    return manual_texture_filter(draw.textures[0].sampler) ? VertexFragment::Linear : VertexFragment::Point;
}
bool operator==(const VertexKey& a, const VertexKey& b) {
    return a.fixed_function == b.fixed_function && a.entry == b.entry && a.bindings == b.bindings && a.fragment == b.fragment && a.blend == b.blend && a.combiner == b.combiner;
}
std::optional<unsigned> VertexKeys::add(const VertexKey& key) {
    for (unsigned i = 0; i < size_; ++i) if (keys_[i] == key) return i;
    if (size_ == keys_.size()) return {};
    keys_[size_] = key;
    return size_++;
}
} // namespace rhi::gxm
