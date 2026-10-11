#include "combiner_programs_vita.h"
#include "gxm_diagnostic_shaders.h"
#include "gles2/program_inputs.h"
#include <cstring>

namespace rhi::gxm {
bool CombinerPrograms::initialize(SceGxmShaderPatcher *patcher, std::string &err) {
    patcher_ = patcher;
    const auto *vp = reinterpret_cast<const SceGxmProgram *>(generated::kGxmCombinerVertex);
    const auto *fp = reinterpret_cast<const SceGxmProgram *>(generated::kGxmCombinerFragment);
    if (!check(sceGxmProgramCheck(vp), "check full varying vertex", err) ||
        !check(sceGxmProgramCheck(fp), "check full combiner fragment", err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, vp, &vertex_id_), "register full varying vertex",
               err) ||
        !check(sceGxmShaderPatcherRegisterProgram(patcher_, fp, &fragment_id_), "register combiner fragment",
               err))
        return false;
    const char *inputs[] = {"position", "color", "secondary", "uv0", "uv1", "uv2", "uv3"};
    SceGxmVertexAttribute attributes[7]{};
    for (unsigned i = 0; i < 7; ++i) {
        const auto *parameter = sceGxmProgramFindParameterByName(vp, inputs[i]);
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
    if (!check(
            sceGxmShaderPatcherCreateVertexProgram(patcher_, vertex_id_, attributes, 7, &stream, 1, &vertex_),
            "patch full varying vertex", err) ||
        !fragments_.initialize(patcher_, fragment_id_, vp, err, FragmentFamily::Full))
        return false;
    const char *names[] = {
        "rgb_inputs", "alpha_inputs", "rgb_outputs",       "alpha_outputs",   "stage_c0",
        "stage_c1",   "final_c0",     "final_c1",          "fog_color",       "bump",
        "final_abcd", "final_efg",    "combiner_settings", "combiner_extras", "texture_modes",
        "sampling",   "stage_color",  "stage_alpha",       "pixel_settings"};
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
        const auto *parameter = sceGxmProgramFindParameterByName(fp, name.c_str());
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
    if (!white_memory_.allocate(4096, false, Mapping::ReadOnlyData, err))
        return false;
    std::memset(white_memory_.data(), 255, white_memory_.size());
    return check(sceGxmTextureInitLinear(&white_, white_memory_.data(), SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, 1, 1,
                                         1),
                 "initialize inactive combiner texture", err) &&
           check(sceGxmTextureValidate(&white_), "validate inactive combiner texture", err);
}
bool CombinerPrograms::uniforms(SceGxmContext *context, const DrawCall &draw, const TextureDraw &images,
                                const TextureDescriptors &descriptors, std::string &err) {
    // Pure float/byte packing is shared with GLES2; no GL API reaches GXM.
    const auto unpacked = gles2::combiner_inputs(draw.combiner);
    float sampling[4][4]{};
    for (unsigned i = 0; i < 4; ++i) {
        sampling[i][0] = sampling[i][1] = 1;
        if (images[i]) {
            sampling[i][0] = float(images[i]->desc.width);
            sampling[i][1] = float(images[i]->desc.height);
            sampling[i][2] = manual_linear_filter(images[i]->desc, draw.textures[i].sampler) ? 1.0f : 0.0f;
            sampling[i][3] = 1;
        }
        if (!check(sceGxmSetFragmentTexture(context, i, descriptors[i] ? &*descriptors[i] : &white_),
                   "bind combiner texture stage", err))
            return false;
    }
    float color[2][4]{}, alpha[2][4]{};
    for (unsigned i = 0; i < 2; ++i)
        if (program_stage_active(draw.program, int(i))) {
            const auto &stage = draw.program.stages[i];
            color[i][0] = float(stage.color_op);
            color[i][1] = float(stage.color_arg1);
            color[i][2] = float(stage.color_arg2);
            alpha[i][0] = float(stage.alpha_op);
            alpha[i][1] = float(stage.alpha_arg1);
            alpha[i][2] = float(stage.alpha_arg2);
        }
    const float settings[] = {draw.program.combiners ? 1.0f : 0.0f, float(draw.program.alpha_test),
                              draw.pixel_uniforms.alpha_ref, 0};
    const float *values[] = {unpacked.rgb_inputs[0],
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
                             settings};
    const unsigned counts[] = {32, 32, 32, 32, 32, 32, 4, 4, 4, 16, 4, 4, 4, 4, 4, 16, 8, 8, 4};
    void *buffer = nullptr;
    if (!check(sceGxmReserveFragmentDefaultUniformBuffer(context, &buffer), "reserve combiner uniforms", err))
        return false;
    for (unsigned i = 0; i < uniforms_.size(); ++i)
        if (!check(sceGxmSetUniformDataF(buffer, uniforms_[i], 0, counts[i], values[i]),
                   "set combiner uniforms", err))
            return false;
    return true;
}
void CombinerPrograms::reset() {
    if (patcher_) {
        fragments_.reset();
        if (vertex_)
            (void)sceGxmShaderPatcherReleaseVertexProgram(patcher_, vertex_);
        if (fragment_id_)
            (void)sceGxmShaderPatcherUnregisterProgram(patcher_, fragment_id_);
        if (vertex_id_)
            (void)sceGxmShaderPatcherUnregisterProgram(patcher_, vertex_id_);
    }
    patcher_ = nullptr;
    vertex_ = nullptr;
    fragment_id_ = nullptr;
    vertex_id_ = nullptr;
    white_memory_.reset();
}
} // namespace rhi::gxm
