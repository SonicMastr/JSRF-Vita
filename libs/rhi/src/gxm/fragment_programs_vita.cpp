#include "fragment_programs_vita.h"
#include "memory_vita.h"
#include "diagnostic_support.h"

namespace rhi::gxm {
namespace {
SceGxmBlendFactor factor(BlendFactor value) {
    switch (value) {
    case BlendFactor::Zero: return SCE_GXM_BLEND_FACTOR_ZERO;
    case BlendFactor::One: return SCE_GXM_BLEND_FACTOR_ONE;
    case BlendFactor::SrcColor: return SCE_GXM_BLEND_FACTOR_SRC_COLOR;
    case BlendFactor::OneMinusSrcColor: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case BlendFactor::SrcAlpha: return SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
    case BlendFactor::OneMinusSrcAlpha: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DstAlpha: return SCE_GXM_BLEND_FACTOR_DST_ALPHA;
    case BlendFactor::OneMinusDstAlpha: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case BlendFactor::DstColor: return SCE_GXM_BLEND_FACTOR_DST_COLOR;
    case BlendFactor::OneMinusDstColor: return SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case BlendFactor::SrcAlphaSaturate: return SCE_GXM_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    }
    return SCE_GXM_BLEND_FACTOR_ZERO; // Whole-frame admission rejects invalid enums.
}
SceGxmBlendFunc operation(const BlendKey& key) {
    if (!key.enabled) return SCE_GXM_BLEND_FUNC_NONE;
    switch (key.op) {
    case BlendOp::Add: return SCE_GXM_BLEND_FUNC_ADD;
    case BlendOp::Subtract: return SCE_GXM_BLEND_FUNC_SUBTRACT;
    case BlendOp::ReverseSubtract: return SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;
    case BlendOp::Min: return SCE_GXM_BLEND_FUNC_MIN;
    case BlendOp::Max: return SCE_GXM_BLEND_FUNC_MAX;
    }
    return SCE_GXM_BLEND_FUNC_NONE;
}
}

SceGxmBlendInfo blend_info(const BlendKey& key) {
    SceGxmBlendInfo info{};
    if (!key.mask) {
        // SDK graphics 4.6: NONE disables fragment processing, losing discard
        // and its depth/stencil effects. Preserve destination through blending
        // while still executing the shader (M16-D8 zero-mask contract).
        info.colorMask = SCE_GXM_COLOR_MASK_ALL;
        info.colorFunc = info.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
        info.colorSrc = info.alphaSrc = SCE_GXM_BLEND_FACTOR_ZERO;
        info.colorDst = info.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
        return info;
    }
    // VitaSDK SceGxmColorMask orders A,R,G,B; RHI orders R,G,B,A.
    info.colorMask = static_cast<uint8_t>(((key.mask & 7) << 1) | ((key.mask >> 3) & 1));
    info.colorFunc = info.alphaFunc = operation(key);
    info.colorSrc = factor(key.src); info.colorDst = factor(key.dst);
    info.alphaSrc = factor(key.alpha_src); info.alphaDst = factor(key.alpha_dst);
    return info;
}
bool FragmentPrograms::create(unsigned slot, const BlendKey& key, std::string& err) {
    const auto info = blend_info(key);
    return check(sceGxmShaderPatcherCreateFragmentProgram(patcher_, id_, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
        SCE_GXM_MULTISAMPLE_NONE, &info, vertex_, &programs_[slot]), "patch blend program", err);
}
bool FragmentPrograms::initialize(SceGxmShaderPatcher* patcher, SceGxmShaderPatcherId id,
                                  const SceGxmProgram* vertex, std::string& err, FragmentFamily family) {
    patcher_ = patcher; id_ = id; vertex_ = vertex;
    family_ = family;
    const auto key = blend_key({});
    const auto slot = keys_.add(key);
    return slot && create(*slot, key, err);
}
bool FragmentPrograms::matches(const DrawCall& draw) const {
    if (full_fragment(draw)) return family_ == FragmentFamily::Full;
    if (family_ == FragmentFamily::Full) return false;
    if (!program_reads_texture(draw.program, 0)) return family_ == FragmentFamily::Color;
    return family_ == (manual_texture_filter(draw.textures[0].sampler) ? FragmentFamily::Linear : FragmentFamily::Point);
}
bool FragmentPrograms::admits(const FrameList& frame, std::string& err, const std::vector<bool>* skip) const {
    if (skip && skip->size() != frame.draws().size()) {
        err = "GXM fragment selection count differs from frame";
        return false;
    }
    // Atomic CPU budget check before creating programs or submitting a scene.
    auto proposed = keys_;
    for (size_t i=0;i<frame.draws().size();++i) if ((!skip || !(*skip)[i]) && matches(frame.draws()[i]) &&
        !proposed.add(blend_key(frame.draws()[i].pipeline))) {
        err = "GXM diagnostic fragment program budget exhausted"; return false;
    }
    return true;
}
PrepareResult FragmentPrograms::prepare(const FrameList& frame, std::string& err, const std::vector<bool>* skip) {
    if (!admits(frame, err, skip)) return PrepareResult::BudgetExceeded;
    auto proposed = keys_;
    for (size_t i=0;i<frame.draws().size();++i) if ((!skip || !(*skip)[i]) && matches(frame.draws()[i]))
        (void)proposed.add(blend_key(frame.draws()[i].pipeline));
    for (unsigned i = keys_.size(); i < proposed.size(); ++i) {
        if (!create(i, proposed[i], err)) return PrepareResult::DriverFailure;
        (void)keys_.add(proposed[i]);
    }
    return PrepareResult::Ready;
}
SceGxmFragmentProgram* FragmentPrograms::get(const PipelineState& state) const {
    const auto key = blend_key(state);
    for (unsigned i = 0; i < keys_.size(); ++i) if (keys_[i] == key) return programs_[i];
    return nullptr;
}
void FragmentPrograms::reset() {
    if (patcher_) for (auto*& program : programs_) {
        if (program) (void)sceGxmShaderPatcherReleaseFragmentProgram(patcher_, program);
        program = nullptr;
    }
    keys_ = {}; patcher_ = nullptr; id_ = nullptr; vertex_ = nullptr;
}
} // namespace rhi::gxm
