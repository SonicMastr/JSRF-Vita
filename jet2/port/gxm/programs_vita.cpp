#include "programs_vita.h"

namespace jet2::gxm {
namespace {

// The pure code's numbers are libgxm's.
static_assert(static_cast<int>(OutputFormat::kUchar4) == SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4 &&
              static_cast<int>(OutputFormat::kHalf4) == SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4, "output formats");
static_assert(static_cast<int>(BlendFunc::kNone) == SCE_GXM_BLEND_FUNC_NONE &&
              static_cast<int>(BlendFunc::kAdd) == SCE_GXM_BLEND_FUNC_ADD &&
              static_cast<int>(BlendFunc::kSubtract) == SCE_GXM_BLEND_FUNC_SUBTRACT &&
              static_cast<int>(BlendFunc::kReverseSubtract) == SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT &&
              static_cast<int>(BlendFunc::kMin) == SCE_GXM_BLEND_FUNC_MIN &&
              static_cast<int>(BlendFunc::kMax) == SCE_GXM_BLEND_FUNC_MAX, "blend functions");
static_assert(static_cast<int>(BlendFactor::kZero) == SCE_GXM_BLEND_FACTOR_ZERO &&
              static_cast<int>(BlendFactor::kOne) == SCE_GXM_BLEND_FACTOR_ONE &&
              static_cast<int>(BlendFactor::kSrcColor) == SCE_GXM_BLEND_FACTOR_SRC_COLOR &&
              static_cast<int>(BlendFactor::kOneMinusSrcColor) == SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR &&
              static_cast<int>(BlendFactor::kSrcAlpha) == SCE_GXM_BLEND_FACTOR_SRC_ALPHA &&
              static_cast<int>(BlendFactor::kOneMinusSrcAlpha) == SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA &&
              static_cast<int>(BlendFactor::kDstColor) == SCE_GXM_BLEND_FACTOR_DST_COLOR &&
              static_cast<int>(BlendFactor::kOneMinusDstColor) == SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR &&
              static_cast<int>(BlendFactor::kDstAlpha) == SCE_GXM_BLEND_FACTOR_DST_ALPHA &&
              static_cast<int>(BlendFactor::kOneMinusDstAlpha) == SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA &&
              static_cast<int>(BlendFactor::kSrcAlphaSaturate) == SCE_GXM_BLEND_FACTOR_SRC_ALPHA_SATURATE &&
              static_cast<int>(BlendFactor::kDstAlphaSaturate) == SCE_GXM_BLEND_FACTOR_DST_ALPHA_SATURATE,
              "blend factors");
static_assert(static_cast<int>(jet2gxm::AttributeFormat::kU8N) == SCE_GXM_ATTRIBUTE_FORMAT_U8N &&
              static_cast<int>(jet2gxm::AttributeFormat::kF32) == SCE_GXM_ATTRIBUTE_FORMAT_F32, "attribute formats");

SceGxmShaderPatcherId patcher_id(uintptr_t id) { return reinterpret_cast<SceGxmShaderPatcherId>(id); }

}  // namespace

bool GxmPatcher::succeeded(int result) {
    if (result == 0) return true;
    last_error_ = result;
    return false;
}

bool GxmPatcher::register_program(const void* gxp, uint32_t, uintptr_t* id) {
    const SceGxmProgram* program = static_cast<const SceGxmProgram*>(gxp);
    if (!succeeded(sceGxmProgramCheck(program))) return false;
    SceGxmShaderPatcherId registered = nullptr;
    if (!succeeded(sceGxmShaderPatcherRegisterProgram(patcher_, program, &registered))) return false;
    *id = reinterpret_cast<uintptr_t>(registered);
    return true;
}

void* GxmPatcher::create_vertex_program(uintptr_t id, const VertexPatch& patch) {
    SceGxmVertexAttribute attributes[kMaximumAttributes];
    for (unsigned i = 0; i < patch.count; ++i) {
        attributes[i].streamIndex = 0;
        attributes[i].offset = patch.slots[i].offset;
        // The patcher's code unpacks to float4 and supplies the components past componentCount (guide 4.4).
        attributes[i].format = static_cast<uint8_t>(patch.slots[i].format);
        attributes[i].componentCount = patch.slots[i].components;
        attributes[i].regIndex = patch.slots[i].reg;
    }
    SceGxmVertexStream stream;
    stream.stride = patch.stride;
    stream.indexSource = patch.index32 ? SCE_GXM_INDEX_SOURCE_INDEX_32BIT : SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    const unsigned streams = patch.count != 0 ? 1 : 0;
    SceGxmVertexProgram* program = nullptr;
    if (!succeeded(sceGxmShaderPatcherCreateVertexProgram(patcher_, patcher_id(id), patch.count ? attributes : nullptr,
                                                          patch.count, streams ? &stream : nullptr, streams, &program)))
        return nullptr;
    return program;
}

void* GxmPatcher::create_fragment_program(uintptr_t id, const FragmentPatch& patch) {
    SceGxmBlendInfo blend;
    blend.colorMask = patch.color_mask;
    blend.colorFunc = static_cast<uint8_t>(patch.color_func);
    blend.alphaFunc = static_cast<uint8_t>(patch.alpha_func);
    blend.colorSrc = static_cast<uint8_t>(patch.color_src);
    blend.colorDst = static_cast<uint8_t>(patch.color_dst);
    blend.alphaSrc = static_cast<uint8_t>(patch.alpha_src);
    blend.alphaDst = static_cast<uint8_t>(patch.alpha_dst);
    SceGxmFragmentProgram* program = nullptr;
    // No vertex program to link with: every one in the bank writes its TEXCOORD outputs from 0 without a gap
    // (build_bank.py refuses one that does not; SDK Graphics Internals Guide 4.5).
    if (!succeeded(sceGxmShaderPatcherCreateFragmentProgram(
            patcher_, patcher_id(id), static_cast<SceGxmOutputRegisterFormat>(patch.format),
            patch.multisampled ? SCE_GXM_MULTISAMPLE_2X : SCE_GXM_MULTISAMPLE_NONE, patch.blended ? &blend : nullptr,
            nullptr, &program)))
        return nullptr;
    return program;
}

void GxmPatcher::release_vertex_program(void* program) {
    succeeded(sceGxmShaderPatcherReleaseVertexProgram(patcher_, static_cast<SceGxmVertexProgram*>(program)));
}

void GxmPatcher::release_fragment_program(void* program) {
    succeeded(sceGxmShaderPatcherReleaseFragmentProgram(patcher_, static_cast<SceGxmFragmentProgram*>(program)));
}

void GxmPatcher::unregister_program(uintptr_t id) {
    succeeded(sceGxmShaderPatcherUnregisterProgram(patcher_, patcher_id(id)));
}

}  // namespace jet2::gxm
