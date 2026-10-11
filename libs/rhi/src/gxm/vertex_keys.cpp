#include "vertex_keys.h"
namespace rhi::gxm {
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
