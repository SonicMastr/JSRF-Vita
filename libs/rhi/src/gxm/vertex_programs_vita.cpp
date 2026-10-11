#include "vertex_programs_vita.h"
#include <rhi/native_vertices.h>
#include "diagnostic_support.h"
#include <cstring>

namespace rhi::gxm {
namespace {
unsigned components(AttribType type) {
    switch (type) {
    case AttribType::Float1: return 1;
    case AttribType::Float2: return 2;
    case AttribType::Float3: return 3;
    case AttribType::Float4: case AttribType::UByte4Norm: return 4;
    }
    return 0;
}
const SceGxmProgramParameter* uniform(const SceGxmProgram* program, const std::string& name) {
    const auto* parameter = sceGxmProgramFindParameterByName(program,name.c_str());
    return parameter && sceGxmProgramParameterGetCategory(parameter) == SCE_GXM_PARAMETER_CATEGORY_UNIFORM ? parameter : nullptr;
}
}
bool VertexPrograms::initialize(SceGxmShaderPatcher* patcher, GxmVertexBank bank,
                               const std::array<SceGxmShaderPatcherId,4>& fragments, std::string& err) {
    patcher_ = patcher; bank_ = bank; fragment_ids_ = fragments;
    // Graphics guide 4.4: constant stream, with room for typed fetch overread.
    // Immutable read-only main memory; no draw-sized CDRAM zero expansion.
    if (bank.count && !zero_.allocate(4096,false,Mapping::ReadOnlyData,err)) return false;
    if (zero_.data()) std::memset(zero_.data(),0,zero_.size());
    return true;
}
bool VertexPrograms::create(unsigned slot, const VertexKey& key, const VertexProgramSnapshot& snapshot, std::string& err, SceGxmShaderPatcherId selected_fragment) {
    auto& result = variants_[slot];
    const auto* program = reinterpret_cast<const SceGxmProgram*>(key.entry->gxp);
    // The bank is immutable generated build data, not a user byte stream.
    // SceGxmProgram is opaque; use SDK reflection, never sizeof(host type).
    // psp2cgc rounds file storage to four bytes; GetSize excludes that tail.
    // Checked on all 127 native RHI bank files (M16 native-Cg note).
    const uint64_t program_bytes = sceGxmProgramGetSize(program);
    if ((program_bytes + 3) / 4 * 4 != key.entry->gxp_bytes) {
        err = "GXM native vertex bank GXP length mismatch"; return false;
    }
    if (!check(sceGxmProgramCheck(program),"check native vertex bank GXP",err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_,program,&result.id),"register native vertex bank",err)) return false;
    std::vector<SceGxmVertexAttribute> attributes;
    for (unsigned i=0;i<key.bindings.count;++i) {
        const auto& binding = key.bindings.attributes[i];
        const auto name = "nv_input_" + std::to_string(binding.input);
        const auto* parameter = sceGxmProgramFindParameterByName(program,name.c_str());
        if (!parameter) continue; // The offline optimizer may remove an unused source.
        if (sceGxmProgramParameterGetCategory(parameter) != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE ||
            sceGxmProgramParameterGetComponentCount(parameter) != 4) {
            err = "GXM native vertex attribute reflection mismatch"; return false;
        }
        SceGxmVertexAttribute attribute{};
        attribute.streamIndex = binding.stream; attribute.offset = binding.offset;
        attribute.format = binding.type == AttribType::UByte4Norm ? SCE_GXM_ATTRIBUTE_FORMAT_U8N : SCE_GXM_ATTRIBUTE_FORMAT_F32;
        attribute.componentCount = uint8_t(components(binding.type));
        attribute.regIndex = uint16_t(sceGxmProgramParameterGetResourceIndex(parameter));
        attributes.push_back(attribute);
    }
    const SceGxmVertexStream streams[] = {{key.bindings.stride,SCE_GXM_INDEX_SOURCE_INDEX_16BIT},
                                          {0,SCE_GXM_INDEX_SOURCE_INDEX_16BIT}};
    if (!check(sceGxmShaderPatcherCreateVertexProgram(patcher_,result.id,attributes.data(),attributes.size(),
        streams,2,&result.vertex),"patch native compact vertex layout",err)) return false;
    const auto blend = blend_info(key.blend);
    // Graphics guide 5.9: link against this exact vertex GXP to remap sparse
    // TEXCOORD outputs. The fixed diagnostic VP is not a valid substitute.
    if (!check(sceGxmShaderPatcherCreateFragmentProgram(patcher_,selected_fragment ? selected_fragment : fragment_ids_[unsigned(key.fragment)],
        SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&blend,program,&result.fragment),
        "link native vertex fragment pair",err)) return false;
    result.target = uniform(program,"rhi_target");
    for (unsigned i=0;i<4;++i) result.uv[i] = uniform(program,"rhi_uv_scale_"+std::to_string(i));
    result.relative = snapshot.lowered().relative_constants;
    if (result.relative) result.constants.push_back(uniform(program,"nv_constants"));
    else for (auto constant : snapshot.lowered().constants)
        result.constants.push_back(uniform(program,"nv_constant_"+std::to_string(constant)));
    return true;
}
PrepareResult VertexPrograms::prepare(const FrameList& frame, std::vector<std::optional<unsigned>>& draws, std::string& err, const std::vector<CombinerSelection>& selected) {
    if (!selected.empty() && selected.size() != frame.draws().size()) {
        err = "GXM vertex fragment selection count differs from frame";
        return PrepareResult::DriverFailure;
    }
    auto proposed = keys_;
    std::array<const VertexProgramSnapshot*,kMaxVertexPrograms> sources{};
    std::array<SceGxmShaderPatcherId,kMaxVertexPrograms> selected_fragments{};
    draws.assign(frame.draws().size(),{});
    for (size_t i=0;i<frame.draws().size();++i) {
        const auto& draw = frame.draws()[i];
        if (draw.program.vertex != VertexMode::Nv2a) continue;
        const auto& snapshot = draw.vertex_data->shader();
        const auto* entry = matches_.match(bank_,draw.vertex_data->shader_snapshot());
        if (!entry) { ++statistics_.bank_misses; ++statistics_.cpu_draws; continue; }
        std::string fallback;
        if (!native_vertex_bindings_supported(frame,draw,fallback)) {
            ++statistics_.numeric_rejections; ++statistics_.cpu_draws; continue;
        }
        VertexKey key; key.entry = entry; key.blend = blend_key(draw.pipeline);
        if (!vertex_binding_plan(snapshot,draw.layout,key.bindings,err)) return PrepareResult::DriverFailure;
        if (program_reads_texture(draw.program,0)) key.fragment = manual_texture_filter(draw.textures[0].sampler) ?
            VertexFragment::Linear : VertexFragment::Point;
        if (full_fragment(draw)) {
            key.fragment=VertexFragment::Full;
            if (!selected.empty()) key.combiner=selected[i].entry;
        }
        const auto index = proposed.add(key);
        if (!index) { ++statistics_.budget_rejections; ++statistics_.cpu_draws; continue; }
        draws[i] = index; sources[*index] = &snapshot;
        if (!selected.empty()) selected_fragments[*index]=selected[i].id;
        ++statistics_.gpu_draws;
    }
    for (size_t i=0;i<draws.size();++i) if (!draws[i] && frame.draws()[i].program.vertex == VertexMode::Nv2a) {
        auto packed = frame.draws()[i];
        const uint64_t size = uint64_t(packed.vertices.size / packed.layout.stride) *
            ((full_fragment(packed) ? 112u : (program_reads_texture(packed.program,0) ? 48u : 32u)) +
             (packed.prim==Prim::PointList ? 4u : 0u));
        if (size > UINT32_MAX) { err = "GXM CPU vertex fallback size overflow"; return PrepareResult::BudgetExceeded; }
        packed.vertices.size = uint32_t(size);
        if (diagnostic_draw_bytes(packed) > kDiagnosticSlotBytes) {
            err = "GXM CPU vertex fallback exceeds a bounded geometry slot"; return PrepareResult::BudgetExceeded;
        }
    }
    for (unsigned i=keys_.size();i<proposed.size();++i) {
        if (!create(i,proposed[i],*sources[i],err,selected_fragments[i])) return PrepareResult::DriverFailure;
        (void)keys_.add(proposed[i]);
    }
    return PrepareResult::Ready;
}
bool VertexPrograms::uniforms(SceGxmContext* context, unsigned index, const DrawCall& draw, std::string& err) {
    const auto& variant = variants_[index]; const auto& data = *draw.vertex_data;
    void* buffer = nullptr;
    if (!check(sceGxmReserveVertexDefaultUniformBuffer(context,&buffer),"reserve native vertex uniforms",err)) return false;
    const float target[] = {data.width(),data.height(),data.depth_scale(),0};
    if (variant.target && !check(sceGxmSetUniformDataF(buffer,variant.target,0,4,target),"native vertex target",err)) return false;
    for (unsigned i=0;i<4;++i) if (variant.uv[i] &&
        !check(sceGxmSetUniformDataF(buffer,variant.uv[i],0,2,draw.vertex_texture_scale[i]),"native vertex UV scale",err)) return false;
    if (variant.relative) {
        if (data.constants().size() != 192) { err = "GXM relative constant snapshot differs from bank"; return false; }
        return !variant.constants[0] || check(sceGxmSetUniformDataF(buffer,variant.constants[0],0,768,
            data.constants().front().data()),"native relative vertex constants",err);
    }
    if (variant.constants.size() != data.constants().size()) { err = "GXM constant snapshot differs from bank"; return false; }
    for (size_t i=0;i<variant.constants.size();++i) if (variant.constants[i] &&
        !check(sceGxmSetUniformDataF(buffer,variant.constants[i],0,4,data.constants()[i].data()),"native vertex constant",err)) return false;
    return true;
}
bool VertexPrograms::zero_stream(SceGxmContext* context, std::string& err) {
    return check(sceGxmSetVertexStream(context,1,zero_.data()),"native undeclared zero stream",err);
}
void VertexPrograms::reset() {
    if (patcher_) for (auto& variant : variants_) {
        if (variant.fragment) (void)sceGxmShaderPatcherReleaseFragmentProgram(patcher_,variant.fragment);
        if (variant.vertex) (void)sceGxmShaderPatcherReleaseVertexProgram(patcher_,variant.vertex);
        if (variant.id) (void)sceGxmShaderPatcherUnregisterProgram(patcher_,variant.id);
        variant = {};
    }
    keys_ = {}; matches_ = {}; patcher_ = nullptr; zero_.reset();
}
} // namespace rhi::gxm
