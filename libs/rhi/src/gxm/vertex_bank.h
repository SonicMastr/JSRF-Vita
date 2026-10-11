#pragma once
#include <rhi/gxm_vertex_bank.h>
#include <rhi/vertex_payload.h>
#include <rhi/draw_types.h>
#include <xshader/cg_vertex.h>

namespace rhi::gxm {
const GxmVertexBankEntry* match_vertex_bank(GxmVertexBank, const VertexProgramSnapshot&);
class VertexBankMatches {
public:
    const GxmVertexBankEntry* match(GxmVertexBank, const std::shared_ptr<const VertexProgramSnapshot>&);
private:
    // Weak identity protects against reused host addresses after game shader
    // deletion. CPU lookup entries may rotate; patched GPU handles may not.
    struct Match {
        GxmVertexBank bank;
        std::weak_ptr<const VertexProgramSnapshot> owner;
        const VertexProgramSnapshot* address = nullptr;
        const GxmVertexBankEntry* entry = nullptr;
    };
    std::array<Match,32> matches_{};
    unsigned next_ = 0;
};

struct VertexBinding {
    uint8_t input = 0; // NV2A v0..v15, not the compact RHI slot
    uint8_t stream = 0; // 0 = raw draw bytes, 1 = immutable float4 zero
    AttribType type = AttribType::Float4;
    uint16_t offset = 0;
};
struct VertexBindingPlan {
    uint16_t stride = 0;
    uint8_t count = 0;
    std::array<VertexBinding,16> attributes{};
};
bool operator==(const VertexBindingPlan&, const VertexBindingPlan&);
bool vertex_binding_plan(const VertexProgramSnapshot&, const VertexLayout&, VertexBindingPlan&, std::string& reason);
// Native entry ABI: compact typed inputs, owned constants/target/UV scales,
// one window-to-clip conversion. No vitaGL or runtime compiler is involved.
bool build_vertex_cg(const xshader::Program&, xshader::VertexCg&, std::string& reason);
} // namespace rhi::gxm
