#include "vertex_programs_vita.h"
#include <rhi/native_vertices.h>
#include "diagnostic_support.h"
#include "fixed_vertices.h"
#include "gxm_diagnostic_shaders.h"
#include "program_uniforms.h"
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
    if (!zero_.allocate(4096,false,Mapping::ReadOnlyData,err)) return false;
    std::memset(zero_.data(),0,zero_.size());
    const auto defaults=fixed_vertex_defaults();
    std::memcpy(static_cast<uint8_t*>(zero_.data())+kFixedDefaultsOffset,defaults.data(),sizeof defaults);
    return true;
}
bool VertexPrograms::source_id(const SceGxmProgram* program, size_t stored_bytes,
                               SceGxmShaderPatcherId& id, std::string& err) {
    // M16 registration contract: bank storage is immutable for this backend's
    // lifetime. Shared IDs let CreateVertexProgram find existing fetch handles;
    // layouts/blends/fragment links must not re-register the same offline GXP.
    for (unsigned i=0;i<source_count_;++i) if (sources_[i].definition==program) {
        if (sources_[i].stored_bytes!=stored_bytes) {
            err="GXM native vertex bank GXP length mismatch"; return false;
        }
        id=sources_[i].id; return true;
    }
    // The bank is immutable generated build data, not a user byte stream.
    // SceGxmProgram is opaque; use SDK reflection, never sizeof(host type).
    // psp2cgc rounds file storage to four bytes; GetSize excludes that tail.
    // Checked on all 127 native RHI bank files (M16 native-Cg note).
    const uint64_t program_bytes = sceGxmProgramGetSize(program);
    if ((program_bytes + 3) / 4 * 4 != stored_bytes) {
        err = "GXM native vertex bank GXP length mismatch"; return false;
    }
    if (source_count_==sources_.size()) { err="GXM vertex source registration budget exhausted"; return false; }
    auto& source=sources_[source_count_];
    if (!check(sceGxmProgramCheck(program),"check native vertex bank GXP",err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_,program,&source.id),"register native vertex bank",err)) return false;
    source.definition=program; source.stored_bytes=stored_bytes;
    ++source_count_; id=source.id; return true;
}
bool VertexPrograms::create(unsigned slot, const VertexKey& key, const VertexProgramSnapshot* snapshot, std::string& err, SceGxmShaderPatcherId selected_fragment) {
    auto& result = variants_[slot];
    const auto* program = reinterpret_cast<const SceGxmProgram*>(key.fixed_function ?
        generated::kGxmFixedFunctionVertex : key.entry->gxp);
    SceGxmShaderPatcherId id=nullptr;
    if (!source_id(program,key.fixed_function ? sizeof generated::kGxmFixedFunctionVertex : key.entry->gxp_bytes,id,err))
        return false;
    std::vector<SceGxmVertexAttribute> attributes;
    const char* fixed_names[]={"position","normal","color","secondary","uv0","uv1","uv2","uv3","point_size"};
    for (unsigned i=0;i<key.bindings.count;++i) {
        const auto& binding = key.bindings.attributes[i];
        const std::string name = key.fixed_function ? fixed_names[binding.input] : "nv_input_" + std::to_string(binding.input);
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
    if (!check(sceGxmShaderPatcherCreateVertexProgram(patcher_,id,attributes.data(),attributes.size(),
        streams,2,&result.vertex),"patch native compact vertex layout",err)) return false;
    const auto blend = blend_info(key.blend);
    // Graphics guide 5.9: link against this exact vertex GXP to remap sparse
    // TEXCOORD outputs. The fixed diagnostic VP is not a valid substitute.
    if (!check(sceGxmShaderPatcherCreateFragmentProgram(patcher_,selected_fragment ? selected_fragment : fragment_ids_[unsigned(key.fragment)],
        SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,SCE_GXM_MULTISAMPLE_NONE,&blend,program,&result.fragment),
        "link native vertex fragment pair",err)) return false;
    if (key.fixed_function) {
        result.fixed_data=uniform(program,"fixed_data");
        result.fixed_keys={uniform(program,"fixed_key0"),uniform(program,"fixed_key1")};
        if (!result.fixed_data || !result.fixed_keys[0] || !result.fixed_keys[1]) {
            err="GXM fixed vertex uniform reflection mismatch"; return false;
        }
        if (sceGxmProgramParameterGetComponentCount(result.fixed_data)!=4 ||
            sceGxmProgramParameterGetArraySize(result.fixed_data)!=22) {
            err="GXM fixed vertex row block differs from 22 float4 records"; return false;
        }
        return true;
    }
    result.target = uniform(program,"rhi_target");
    for (unsigned i=0;i<4;++i) result.uv[i] = uniform(program,"rhi_uv_scale_"+std::to_string(i));
    result.relative = snapshot->lowered().relative_constants;
    if (result.relative) result.constants.push_back(uniform(program,"nv_constants"));
    else for (auto constant : snapshot->lowered().constants)
        result.constants.push_back(uniform(program,"nv_constant_"+std::to_string(constant)));
    return true;
}
PrepareResult VertexPrograms::prepare(const FrameList& frame, std::vector<std::optional<unsigned>>& draws, std::string& err, const std::vector<CombinerSelection>& selected) {
    return prepare_impl(frame,draws,err,selected,false);
}
PrepareResult VertexPrograms::admits(const FrameList& frame, std::string& err, const std::vector<CombinerSelection>& selected) {
    pending_.reset();
    std::vector<std::optional<unsigned>> draws;
    return prepare_impl(frame,draws,err,selected,true);
}
PrepareResult VertexPrograms::prepare_impl(const FrameList& frame, std::vector<std::optional<unsigned>>& draws,
                                          std::string& err, const std::vector<CombinerSelection>& selected, bool preflight) {
    if (!selected.empty() && selected.size() != frame.draws().size()) {
        err = "GXM vertex fragment selection count differs from frame";
        return PrepareResult::DriverFailure;
    }
    auto proposed = keys_;
    std::array<const VertexProgramSnapshot*,kMaxVertexPrograms> sources{};
    std::array<SceGxmShaderPatcherId,kMaxVertexPrograms> selected_fragments{};
    VertexStatistics delta;
    const bool reuse=!preflight && pending_ && pending_->owner==&frame;
    if (reuse) {
        proposed=pending_->keys; sources=pending_->sources; draws=std::move(pending_->draws); delta=pending_->delta;
        pending_.reset();
        for (size_t i=0;i<draws.size();++i) if (draws[i] && !selected.empty())
            selected_fragments[*draws[i]]=selected[i].id;
    } else {
        draws.assign(frame.draws().size(),{});
        for (size_t i=0;i<frame.draws().size();++i) {
            const auto& draw = frame.draws()[i];
            const bool fixed=draw.program.vertex==VertexMode::FixedFunction;
            if (!fixed && draw.program.vertex != VertexMode::Nv2a) continue;
            VertexKey key; key.fixed_function=fixed; key.blend=blend_key(draw.pipeline);
            const VertexProgramSnapshot* snapshot=nullptr;
            if (fixed) {
                if (!fixed_vertex_binding_plan(draw.layout,key.bindings,err)) return PrepareResult::DriverFailure;
            } else {
                snapshot=&draw.vertex_data->shader();
                key.entry=matches_.match(bank_,draw.vertex_data->shader_snapshot());
                if (!key.entry) { ++delta.bank_misses; ++delta.cpu_draws; continue; }
                std::string fallback;
                if (!native_vertex_bindings_supported(frame,draw,fallback)) {
                    ++delta.numeric_rejections; ++delta.cpu_draws; continue;
                }
                if (!vertex_binding_plan(*snapshot,draw.layout,key.bindings,err)) return PrepareResult::DriverFailure;
            }
            if (program_reads_texture(draw.program,0)) key.fragment = manual_texture_filter(draw.textures[0].sampler) ?
                VertexFragment::Linear : VertexFragment::Point;
            if (full_fragment(draw)) {
                key.fragment=VertexFragment::Full;
                if (!selected.empty()) key.combiner=selected[i].entry;
            }
            const auto index = proposed.add(key);
            if (!index) {
                ++delta.budget_rejections;
                if (fixed) { err="GXM fixed/native vertex pair budget exhausted"; return PrepareResult::BudgetExceeded; }
                ++delta.cpu_draws;
                continue;
            }
            draws[i] = index; sources[*index] = snapshot;
            if (!selected.empty()) selected_fragments[*index]=selected[i].id;
            if (fixed) ++delta.fixed_gpu_draws;
            else ++delta.gpu_draws;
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
        if (preflight) {
            // Reuse this CPU plan after fragment patching. Numeric admission and
            // compact binding scans run once, and the selection vector is moved.
            pending_=Pending{&frame,proposed,std::move(draws),sources,delta};
            return PrepareResult::Ready;
        }
    }
    for (unsigned i=keys_.size();i<proposed.size();++i) {
        if (!create(i,proposed[i],sources[i],err,selected_fragments[i])) return PrepareResult::DriverFailure;
        (void)keys_.add(proposed[i]);
    }
    statistics_.gpu_draws+=delta.gpu_draws; statistics_.cpu_draws+=delta.cpu_draws;
    statistics_.bank_misses+=delta.bank_misses; statistics_.numeric_rejections+=delta.numeric_rejections;
    statistics_.budget_rejections+=delta.budget_rejections; statistics_.fixed_gpu_draws+=delta.fixed_gpu_draws;
    return PrepareResult::Ready;
}
bool VertexPrograms::uniforms(SceGxmContext* context, unsigned index, const DrawCall& draw, std::string& err) {
    const auto& variant = variants_[index];
    void* buffer = nullptr;
    if (!check(sceGxmReserveVertexDefaultUniformBuffer(context,&buffer),"reserve native vertex uniforms",err)) return false;
    if (draw.program.vertex==VertexMode::FixedFunction) {
        const auto keys=detail::vertex_key_uniforms(draw.program,draw.layout);
        const float key0[]={0,float(keys.lighting),float(keys.tex_source[0]),float(keys.tex_source[1])};
        const float key1[]={float(keys.tex_matrix[0]),float(keys.tex_matrix[1]),float(keys.diffuse_bgra),float(keys.specular_bgra)};
        // Copy the 22 packed float4 records into one array for the SDK's
        // contiguous upload, avoiding pointer arithmetic across struct fields.
        std::array<float,88> values;
        std::memcpy(values.data(),&draw.vertex_uniforms,sizeof draw.vertex_uniforms);
        return check(sceGxmSetUniformDataF(buffer,variant.fixed_data,0,values.size(),values.data()),"fixed vertex rows",err) &&
            check(sceGxmSetUniformDataF(buffer,variant.fixed_keys[0],0,4,key0),"fixed vertex key0",err) &&
            check(sceGxmSetUniformDataF(buffer,variant.fixed_keys[1],0,4,key1),"fixed vertex key1",err);
    }
    const auto& data=*draw.vertex_data;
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
unsigned VertexPrograms::registered_sources() const {
    return source_count_;
}
void VertexPrograms::reset() {
    if (patcher_) for (auto& variant : variants_) {
        if (variant.fragment) (void)sceGxmShaderPatcherReleaseFragmentProgram(patcher_,variant.fragment);
        if (variant.vertex) (void)sceGxmShaderPatcherReleaseVertexProgram(patcher_,variant.vertex);
        variant = {};
    }
    // Shared fetch handles acquire one patcher reference per pair. Release
    // all vertex/fragment references before unregistering any source once.
    if (patcher_) for (auto& source : sources_) {
        if (source.id) (void)sceGxmShaderPatcherUnregisterProgram(patcher_,source.id);
        source={};
    }
    source_count_=0;
    keys_ = {}; matches_ = {}; pending_.reset(); patcher_ = nullptr; zero_.reset();
}
} // namespace rhi::gxm
