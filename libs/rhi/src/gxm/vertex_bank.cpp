#include "vertex_bank.h"
#include <algorithm>
namespace rhi::gxm {
namespace {
size_t attribute_bytes(AttribType type) {
    switch (type) {
    case AttribType::Float1: return 4;
    case AttribType::Float2: return 8;
    case AttribType::Float3: return 12;
    case AttribType::Float4: return 16;
    case AttribType::UByte4Norm: return 4;
    }
    return 0;
}
}
const GxmVertexBankEntry* match_vertex_bank(GxmVertexBank bank, const VertexProgramSnapshot& snapshot) {
    const auto& words = snapshot.microcode();
    if (words.empty() || !bank.entries) return nullptr;
    for (size_t i = 0; i < bank.count; ++i) {
        const auto& entry = bank.entries[i];
        if (entry.words && entry.gxp && entry.gxp_bytes && entry.word_count == words.size() &&
            std::equal(words.begin(), words.end(), entry.words)) return &entry;
    }
    return nullptr;
}
const GxmVertexBankEntry* VertexBankMatches::match(GxmVertexBank bank,
    const std::shared_ptr<const VertexProgramSnapshot>& snapshot) {
    if (!snapshot) return nullptr;
    for (const auto& found : matches_)
        if (found.address == snapshot.get() && found.bank.entries == bank.entries && found.bank.count == bank.count &&
            !found.owner.expired()) return found.entry;
    const auto* entry = match_vertex_bank(bank,*snapshot);
    matches_[next_] = {bank,snapshot,snapshot.get(),entry};
    next_ = (next_+1) % unsigned(matches_.size());
    return entry;
}
bool operator==(const VertexBindingPlan& a, const VertexBindingPlan& b) {
    if (a.stride != b.stride || a.count != b.count) return false;
    for (size_t i = 0; i < a.count; ++i) {
        const auto& x = a.attributes[i]; const auto& y = b.attributes[i];
        if (x.input != y.input || x.stream != y.stream || x.type != y.type || x.offset != y.offset) return false;
    }
    return true;
}
bool vertex_binding_plan(const VertexProgramSnapshot& snapshot, const VertexLayout& layout,
                         VertexBindingPlan& out, std::string& reason) {
    out = {}; reason.clear();
    const auto& declared = snapshot.lowered().inputs;
    if (!layout.stride || layout.count > 8 || layout.count != declared.size()) {
        reason = "GXM vertex layout disagrees with its snapshot"; return false;
    }
    for (unsigned i = 0; i < layout.count; ++i) {
        const auto& attribute = layout.attributes[i];
        if (unsigned(attribute.slot) != i || unsigned(attribute.type) > unsigned(AttribType::UByte4Norm) ||
            size_t(attribute.offset) + attribute_bytes(attribute.type) > layout.stride) {
            reason = "GXM vertex attribute outside compact layout"; return false;
        }
    }
    // Compile one program per microcode, independent of declaration masks.
    // Graphics guide 4.4: stride zero is a constant vertex stream. Unbound
    // NV2A registers read float4 zero, unlike typed FLOAT1-3 padding (w=1).
    VertexBindingPlan plan; plan.stride = layout.stride;
    for (auto input : snapshot.used_inputs()) {
        const auto found = std::find(declared.begin(), declared.end(), input);
        if (found == declared.end()) plan.attributes[plan.count++] = {input,1,AttribType::Float4,0};
        else {
            const auto& attribute = layout.attributes[size_t(found - declared.begin())];
            plan.attributes[plan.count++] = {input,0,attribute.type,attribute.offset};
        }
    }
    out = std::move(plan); return true;
}
bool build_vertex_cg(const xshader::Program& program, xshader::VertexCg& out, std::string& reason) {
    xshader::VertexCgLimits limits;
    limits.attributes = 16; limits.constants = 192;
    limits.relative_constants = true; limits.auxiliary_outputs = true;
    limits.cg_constant_buffer = false;   // vertex_programs_vita.cpp binds nv_constant_<slot> / nv_constants by name
    if (!xshader::build_cg_vertex(program, limits, out, reason)) return false;
    out.source += R"(
uniform float4 rhi_target;
uniform float2 rhi_uv_scale_0;
uniform float2 rhi_uv_scale_1;
uniform float2 rhi_uv_scale_2;
uniform float2 rhi_uv_scale_3;
float rhi_window_w(float value) {
    if (value != value) return value;
    bool positive = value > 0.0 || (value == 0.0 && 1.0 / value > 0.0);
    return positive ? min(max(value, 5.42101086242752217e-20), 18446744073709551616.0)
                    : min(max(value, -18446744073709551616.0), -5.42101086242752217e-20);
}
float4 rhi_clip(float4 window) {
    float w = rhi_window_w(window.w);
    float2 snapped = sign(window.xy) * floor(abs(window.xy * 16.0)) / 16.0;
    float x = (2.0 * snapped.x / rhi_target.x - 1.0) * w;
    float y = (1.0 - 2.0 * snapped.y / rhi_target.y) * w;
    float depth = (window.z / rhi_target.z) * w;
    return float4(x, y, 2.0 * depth - w, w);
}
void main()";
    // GXM viewport zOffset=zScale=0.5 turns this clip z back into D3D's
    // depth [0,1] (SDK context.h sceGxmSetViewport pseudo-code). XY and W
    // follow xshader::window_to_clip, including the NV2A 1/16-pixel grid.
    bool first = true;
    for (auto input : out.inputs) {
        if (!first) out.source += ", ";
        first = false;
        const auto name = std::to_string(input);
        out.source += "float4 nv_input_" + name + " : ATTR" + name;
    }
    if (!first) out.source += ", ";
    out.source += R"(out float4 nv_pos : POSITION, out float4 nv_d0 : COLOR0, out float4 nv_d1 : COLOR1,
    out float4 nv_uv0 : TEXCOORD0, out float4 nv_uv1 : TEXCOORD1,
    out float4 nv_uv2 : TEXCOORD2, out float4 nv_uv3 : TEXCOORD3,
    out float nv_fog : FOG, out float4 nv_b0 : TEXCOORD4, out float4 nv_b1 : TEXCOORD5,
    out float point_size : PSIZE) {
    float4 nv_pts;
    nv2a_vertex(nv_pos, nv_d0, nv_d1, nv_uv0, nv_uv1, nv_uv2, nv_uv3, nv_fog, nv_pts, nv_b0, nv_b1)";
    for (auto input : out.inputs) out.source += ", nv_input_" + std::to_string(input);
    out.source += R"();
    nv_pos = rhi_clip(nv_pos);
    nv_uv0.xy *= rhi_uv_scale_0;
    nv_uv1.xy *= rhi_uv_scale_1;
    nv_uv2.xy *= rhi_uv_scale_2;
    nv_uv3.xy *= rhi_uv_scale_3;
    point_size = nv_pts.x;
}
)";
    return true;
}
} // namespace rhi::gxm
