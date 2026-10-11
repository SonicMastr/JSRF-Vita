#pragma once
#include "vertex_bank.h"
#include "blend_keys.h"
#include <rhi/gxm_combiner_bank.h>
#include <optional>

namespace rhi::gxm {
enum class VertexFragment { Color, Point, Linear, Full };
VertexFragment vertex_fragment(const DrawCall&);
struct VertexKey {
    bool fixed_function = false;
    const GxmVertexBankEntry* entry = nullptr;
    VertexBindingPlan bindings;
    VertexFragment fragment = VertexFragment::Color;
    BlendKey blend;
    const GxmCombinerBankEntry* combiner = nullptr;
};
bool operator==(const VertexKey&, const VertexKey&);
// Whole-frame preflight copies these CPU keys before creating GPU handles.
// No eviction while submitted vertex or fragment work can retain a handle.
constexpr unsigned kMaxVertexPrograms = 32;
class VertexKeys {
public:
    std::optional<unsigned> add(const VertexKey&);
    unsigned size() const { return size_; }
    const VertexKey& operator[](unsigned i) const { return keys_[i]; }
private:
    unsigned size_ = 0;
    std::array<VertexKey, kMaxVertexPrograms> keys_{};
};
} // namespace rhi::gxm
