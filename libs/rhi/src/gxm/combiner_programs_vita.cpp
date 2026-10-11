#include "combiner_programs_vita.h"
#include "gxm_diagnostic_shaders.h"
#include "gles2/program_inputs.h"
#include "combiner_bank.h"
#include "diagnostic_support.h"
#include <cstring>
#include <algorithm>

namespace rhi::gxm {
bool CombinerPrograms::initialize(SceGxmShaderPatcher* patcher, GxmCombinerBank bank, std::string& err) {
    patcher_ = patcher;
    bank_ = bank;
    const auto* vp = reinterpret_cast<const SceGxmProgram*>(generated::kGxmCombinerVertex);
    vertex_definition_ = vp;
    const auto* fp = reinterpret_cast<const SceGxmProgram*>(generated::kGxmCombinerFragment);
    if (!check(sceGxmProgramCheck(vp), "check full varying vertex", err) ||
        !check(sceGxmProgramCheck(fp), "check full combiner fragment", err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, vp, &vertex_id_), "register full varying vertex",
               err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, fp, &fragment_id_), "register combiner fragment",
               err))
        return false;
    const char* inputs[] = {"position", "color", "secondary", "uv0", "uv1", "uv2", "uv3"};
    SceGxmVertexAttribute attributes[7]{};
    for (unsigned i = 0; i < 7; ++i) {
        const auto* parameter = sceGxmProgramFindParameterByName(vp, inputs[i]);
        if (!parameter ||
            sceGxmProgramParameterGetCategory(parameter) != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE ||
            sceGxmProgramParameterGetComponentCount(parameter) != 4) {
            err = "GXM full varying attribute reflection mismatch";
            return false;
        }
        attributes[i].streamIndex = 0;
        attributes[i].offset = i * 16;
        attributes[i].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
        attributes[i].componentCount = 4;
        attributes[i].regIndex = sceGxmProgramParameterGetResourceIndex(parameter);
    }
    const SceGxmVertexStream stream{112, SCE_GXM_INDEX_SOURCE_INDEX_16BIT};
    // Select stage coordinates through typed vertex fetch. These four static
    // variants keep all bytes/varyings intact and add no draw-sized copies or
    // vertex uniforms. Fragment linkage uses the same unchanged GXP.
    for (unsigned variant=0; variant<vertices_.size(); ++variant) {
        attributes[3].offset=(variant&1) ? 64 : 48;
        attributes[4].offset=(variant&2) ? 64 : 48;
        if (!check(sceGxmShaderPatcherCreateVertexProgram(patcher_,vertex_id_,attributes,7,&stream,1,
                   &vertices_[variant]),"patch full varying UV selection",err)) return false;
    }
    if (!fragments_.initialize(patcher_, fragment_id_, vp, err, FragmentFamily::Full))
        return false;
    const char* names[] = {
        "rgb_inputs", "alpha_inputs", "rgb_outputs",       "alpha_outputs",   "stage_c0",
        "stage_c1",   "final_c0",     "final_c1",          "fog_color",       "bump",
        "final_abcd", "final_efg",    "combiner_settings", "combiner_extras", "texture_modes",
        "sampling",   "stage_color",  "stage_alpha",       "pixel_settings", "sampling_filters", "sampling_addressing"};
    for (unsigned i = 0; i < uniforms_.size(); ++i) {
        uniforms_[i] = sceGxmProgramFindParameterByName(fp, names[i]);
        if (!uniforms_[i] ||
            sceGxmProgramParameterGetCategory(uniforms_[i]) != SCE_GXM_PARAMETER_CATEGORY_UNIFORM ||
            sceGxmProgramParameterGetComponentCount(uniforms_[i]) != 4) {
            err = "GXM combiner uniform reflection mismatch: " + std::string(names[i]);
            return false;
        }
    }
    for (unsigned i = 0; i < 4; ++i) {
        const auto name = "stage_texture" + std::to_string(i);
        const auto* parameter = sceGxmProgramFindParameterByName(fp, name.c_str());
        if (!parameter ||
            sceGxmProgramParameterGetCategory(parameter) != SCE_GXM_PARAMETER_CATEGORY_SAMPLER ||
            sceGxmProgramParameterGetResourceIndex(parameter) != i) {
            err = "GXM combiner sampler reflection mismatch";
            return false;
        }
    }
    // SDK graphics 2.6: the compiler may hoist nondependent queries. Bind a
    // valid immutable white descriptor even for disabled/missing stages.
    // One read-only 4 KiB main block; no per-draw texture expansion or upload.
    if (!white_memory_.allocate(4096, MemoryPool::UncachedMain, Mapping::ReadOnlyData, err))
        return false;
    std::memset(white_memory_.data(), 255, white_memory_.size());
    return check(sceGxmTextureInitLinear(&white_, white_memory_.data(), SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, 1, 1,
                                         1),
                 "initialize inactive combiner texture", err) &&
           check(sceGxmTextureValidate(&white_), "validate inactive combiner texture", err);
}
SceGxmVertexProgram* CombinerPrograms::vertex(const DrawCall& draw) const {
    return vertices_[diagnostic_uv_variant(draw)];
}
bool CombinerPrograms::uniforms(SceGxmContext* context, const DrawCall& draw, const TextureDraw& images,
                                const TextureDescriptors& descriptors, std::string& err,
                                unsigned draw_index) {
    // Pure float/byte packing is shared with GLES2; no GL API reaches GXM.
    float sampling[4][4]{}, filters[4][4]{}, addressing[4][4]{};
    for (unsigned i = 0; i < 4; ++i) {
        sampling[i][0] = sampling[i][1] = 1;
        if (images[i]) {
            const auto state=texture_sampling(images[i]->desc,draw.textures[i].sampler);
            std::copy(state.size.begin(),state.size.end(),sampling[i]);
            std::copy(state.filters.begin(),state.filters.end(),filters[i]);
            std::copy(state.addressing.begin(),state.addressing.end(),addressing[i]);
        }
        if (!check(sceGxmSetFragmentTexture(context, i, descriptors[i] ? &*descriptors[i] : &white_),
                   "bind combiner texture stage", err))
            return false;
    }
    if (selections_[draw_index].slot)
        return specialized_uniforms(context, draw, images, *selections_[draw_index].slot, err);
    const auto unpacked = gles2::combiner_inputs(draw.combiner);
    float color[2][4]{}, alpha[2][4]{};
    for (unsigned i = 0; i < 2; ++i)
        if (program_stage_active(draw.program, int(i))) {
            const auto& stage = draw.program.stages[i];
            color[i][0] = float(stage.color_op);
            color[i][1] = float(stage.color_arg1);
            color[i][2] = float(stage.color_arg2);
            alpha[i][0] = float(stage.alpha_op);
            alpha[i][1] = float(stage.alpha_arg1);
            alpha[i][2] = float(stage.alpha_arg2);
        }
    const float settings[] = {draw.program.combiners ? 1.0f : 0.0f, float(draw.program.alpha_test),
                              draw.pixel_uniforms.alpha_ref, 0};
    const float* values[] = {unpacked.rgb_inputs[0],
                             unpacked.alpha_inputs[0],
                             unpacked.rgb_outputs[0],
                             unpacked.alpha_outputs[0],
                             draw.combiner.c0[0],
                             draw.combiner.c1[0],
                             draw.combiner.final_c0,
                             draw.combiner.final_c1,
                             draw.combiner.fog_color,
                             draw.combiner.bump[0],
                             unpacked.final_abcd,
                             unpacked.final_efg,
                             unpacked.settings,
                             unpacked.extras,
                             unpacked.texture_modes,
                             sampling[0],
                             color[0],
                             alpha[0],
                             settings, filters[0], addressing[0]};
    const unsigned counts[] = {32, 32, 32, 32, 32, 32, 4, 4, 4, 16, 4, 4, 4, 4, 4, 16, 8, 8, 4, 16, 16};
    void* buffer = nullptr;
    if (!check(sceGxmReserveFragmentDefaultUniformBuffer(context, &buffer), "reserve combiner uniforms", err))
        return false;
    for (unsigned i = 0; i < uniforms_.size(); ++i)
        if (!check(sceGxmSetUniformDataF(buffer, uniforms_[i], 0, counts[i], values[i]),
                   "set combiner uniforms", err))
            return false;
    return true;
}
void CombinerPrograms::plan(const FrameList& frame, CombinerKeys& proposed,
                            std::vector<CombinerSelection>& selections, std::vector<bool>& skip) const {
    selections.assign(frame.draws().size(), {});
    skip.assign(frame.draws().size(), false);
    for (size_t i = 0; i < frame.draws().size(); ++i) {
        const auto& draw = frame.draws()[i];
        const auto* entry = match_combiner_bank(bank_, draw);
        if (!entry)
            continue;
        const auto slot = proposed.add({entry, blend_key(draw.pipeline)});
        if (!slot)
            continue; // Counted generic fallback; retained programs do not rotate.
        selections[i].entry = entry;
        selections[i].slot = slot;
        skip[i] = true;
    }
}
bool CombinerPrograms::admits(const FrameList& frame, std::string& err) const {
    auto proposed = keys_;
    std::vector<CombinerSelection> selections;
    std::vector<bool> skip;
    plan(frame, proposed, selections, skip);
    return fragments_.admits(frame, err, &skip);
}
bool CombinerPrograms::create(unsigned slot, const CombinerProgramKey& key, std::string& err) {
    unsigned source = 0;
    while (source < source_count_ && sources_[source].entry != key.entry)
        ++source;
    if (source == source_count_) {
        auto& stored = sources_[source_count_++];
        stored.entry = key.entry;
        const auto* program = reinterpret_cast<const SceGxmProgram*>(key.entry->gxp);
        if (!check(sceGxmProgramCheck(program), "check direct combiner GXP", err))
            return false;
        if ((uint64_t(sceGxmProgramGetSize(program)) + 3) / 4 * 4 != key.entry->gxp_bytes) {
            err = "GXM direct combiner GXP length mismatch";
            return false;
        }
        if (!check(sceGxmShaderPatcherRegisterProgram(patcher_, program, &stored.id),
                   "register direct combiner", err))
            return false;
        for (unsigned i = 0; i < stored.uniforms.size(); ++i) {
            std::string name;
            if (i < 8)
                name = "stage_c0_" + std::to_string(i);
            else if (i < 16)
                name = "stage_c1_" + std::to_string(i - 8);
            else if (i < 19)
                name = i == 16 ? "final_c0" : (i == 17 ? "final_c1" : "fog_color");
            else if (i < 23)
                name = "bump_" + std::to_string(i - 19);
            else if (i < 27)
                name = "native_sampling_" + std::to_string(i - 23);
            else if (i == 27)
                name = "alpha_test";
            else if (i < 32)
                name = "native_filters_" + std::to_string(i-28);
            else
                name = "native_addressing_" + std::to_string(i-32);
            const auto* parameter = sceGxmProgramFindParameterByName(program, name.c_str());
            if (parameter &&
                (sceGxmProgramParameterGetCategory(parameter) != SCE_GXM_PARAMETER_CATEGORY_UNIFORM ||
                 sceGxmProgramParameterGetComponentCount(parameter) != 4)) {
                err = "GXM direct combiner uniform mismatch: " + name;
                return false;
            }
            stored.uniforms[i] = parameter; // Offline dead-code removal may omit numeric inputs.
        }
        for (unsigned i = 0; i < 4; ++i) {
            const auto name = "stage_texture" + std::to_string(i);
            const auto* parameter = sceGxmProgramFindParameterByName(program, name.c_str());
            if (parameter &&
                (sceGxmProgramParameterGetCategory(parameter) != SCE_GXM_PARAMETER_CATEGORY_SAMPLER ||
                 sceGxmProgramParameterGetResourceIndex(parameter) != i)) {
                err = "GXM direct combiner sampler slot mismatch";
                return false;
            }
        }
    }
    auto& material = materials_[slot];
    material.source = source;
    const auto blend = blend_info(key.blend);
    return check(sceGxmShaderPatcherCreateFragmentProgram(
                     patcher_, sources_[source].id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                     SCE_GXM_MULTISAMPLE_NONE, &blend, vertex_definition_, &material.program),
                 "patch direct combiner blend", err);
}
PrepareResult CombinerPrograms::prepare(const FrameList& frame, std::string& err) {
    auto proposed = keys_;
    std::vector<bool> skip;
    plan(frame, proposed, selections_, skip);
    if (!fragments_.admits(frame, err, &skip))
        return PrepareResult::BudgetExceeded;
    for (unsigned i = keys_.size(); i < proposed.size(); ++i) {
        if (!create(i, proposed[i], err))
            return PrepareResult::DriverFailure;
        (void)keys_.add(proposed[i]);
    }
    const auto result = fragments_.prepare(frame, err, &skip);
    if (result != PrepareResult::Ready)
        return result;
    for (size_t i = 0; i < selections_.size(); ++i) {
        auto& selected = selections_[i];
        const auto& draw = frame.draws()[i];
        if (!full_fragment(draw))
            continue;
        if (selected.slot) {
            selected.id = sources_[materials_[*selected.slot].source].id;
            ++specialized_draws_;
        } else {
            ++generic_draws_;
            if (draw.program.combiners) {
                if (match_combiner_bank(bank_, draw))
                    ++budget_rejections_;
                else
                    ++bank_misses_;
            }
        }
    }
    return PrepareResult::Ready;
}
std::vector<CombinerSelection> CombinerPrograms::preview(const FrameList& frame) const {
    auto proposed=keys_; std::vector<CombinerSelection> selected; std::vector<bool> skip;
    plan(frame,proposed,selected,skip);
    return selected;
}
SceGxmFragmentProgram* CombinerPrograms::fragment(const PipelineState& pipeline, unsigned draw_index) const {
    const auto slot = selections_[draw_index].slot;
    return slot ? materials_[*slot].program : fragments_.get(pipeline);
}
bool CombinerPrograms::specialized_uniforms(SceGxmContext* context, const DrawCall& draw,
                                            const TextureDraw& images, unsigned slot, std::string& err) {
    float sampling[4][4]{}, filters[4][4]{}, addressing[4][4]{};
    for (unsigned i = 0; i < 4; ++i) {
        sampling[i][0] = sampling[i][1] = 1;
        if (images[i]) {
            const auto state=texture_sampling(images[i]->desc,draw.textures[i].sampler);
            std::copy(state.size.begin(),state.size.end(),sampling[i]);
            std::copy(state.filters.begin(),state.filters.end(),filters[i]);
            std::copy(state.addressing.begin(),state.addressing.end(),addressing[i]);
        }
    }
    const auto& parameters = sources_[materials_[slot].source].uniforms;
    if (std::none_of(parameters.begin(), parameters.end(),
                     [](const auto* parameter) { return parameter != nullptr; }))
        return true;
    const float alpha[] = {0, draw.pixel_uniforms.alpha_ref, 0, 0};
    void* buffer = nullptr;
    if (!check(sceGxmReserveFragmentDefaultUniformBuffer(context, &buffer),
               "reserve direct combiner uniforms", err))
        return false;
    for (unsigned i = 0; i < parameters.size(); ++i)
        if (parameters[i]) {
            const float* value = nullptr;
            if (i < 8)
                value = draw.combiner.c0[i];
            else if (i < 16)
                value = draw.combiner.c1[i - 8];
            else if (i == 16)
                value = draw.combiner.final_c0;
            else if (i == 17)
                value = draw.combiner.final_c1;
            else if (i == 18)
                value = draw.combiner.fog_color;
            else if (i < 23)
                value = draw.combiner.bump[i - 19];
            else if (i < 27)
                value = sampling[i - 23];
            else if (i == 27)
                value = alpha;
            else if (i < 32)
                value = filters[i-28];
            else
                value = addressing[i-32];
            if (!check(sceGxmSetUniformDataF(buffer, parameters[i], 0, 4, value),
                       "set direct combiner uniform", err))
                return false;
        }
    return true;
}
void CombinerPrograms::reset() {
    if (patcher_) {
        for (auto& material : materials_)
            if (material.program) {
                (void)sceGxmShaderPatcherReleaseFragmentProgram(patcher_, material.program);
                material.program = nullptr;
            }
        for (auto& source : sources_)
            if (source.id) {
                (void)sceGxmShaderPatcherUnregisterProgram(patcher_, source.id);
                source.id = nullptr;
            }
        fragments_.reset();
        for (auto& vertex : vertices_) if (vertex) {
            (void)sceGxmShaderPatcherReleaseVertexProgram(patcher_,vertex); vertex=nullptr;
        }
        if (fragment_id_)
            (void)sceGxmShaderPatcherUnregisterProgram(patcher_, fragment_id_);
        if (vertex_id_)
            (void)sceGxmShaderPatcherUnregisterProgram(patcher_, vertex_id_);
    }
    patcher_ = nullptr;
    fragment_id_ = nullptr;
    vertex_id_ = nullptr;
    white_memory_.reset();
}
} // namespace rhi::gxm
