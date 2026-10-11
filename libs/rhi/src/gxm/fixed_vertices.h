#pragma once
#include "vertex_bank.h"

namespace rhi::gxm {
// Keep native NV2A's all-zero stream at offset zero. Fixed defaults live in
// separate float4 records (M3b section 4.4; M16 fixed vertex contract).
constexpr uint16_t kFixedDefaultsOffset = 256;
using FixedVertexDefaults = std::array<std::array<float,4>,9>;
FixedVertexDefaults fixed_vertex_defaults();
bool fixed_vertex_binding_plan(const VertexLayout&, VertexBindingPlan&, std::string&);
} // namespace rhi::gxm
