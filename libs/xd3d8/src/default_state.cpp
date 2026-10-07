// The D3D default state (spec M3b-D7, §4.3; facts §5). The order of the calls is that of 0x001919C0 (decompiled):
// transforms, render states 57-145, ZENABLE, the four stages, stage 0's two ops, SetScreenSpaceOffset.
#include "default_state.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "device.h"
#include "guest_ptr.h"
#include "render_states.h"
#include "shadows.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8::detail {
namespace {

const uint8_t* g_tables = nullptr;

// The host address of `bytes` bytes at guest `address`, which must lie in the tables region. Anything else is an
// xd3d8 bug (or set_services was not called), so it stops the process like Shadows does.
const uint8_t* table_bytes(DWORD address, DWORD bytes) {
    if (!g_tables || address < kD3DTablesBase || address + bytes > kD3DTablesEnd) {
        std::fprintf(stderr, "xd3d8: default-state table read at 0x%08X is outside 0x%08X-0x%08X or not attached\n",
                     address, kD3DTablesBase, kD3DTablesEnd);
        std::abort();
    }
    return g_tables + (address - kD3DTablesBase);
}

DWORD table_dword(DWORD address) {
    DWORD v;
    std::memcpy(&v, table_bytes(address, 4), 4);
    return v;
}

// The complex render-state setters for states 117-145 in state order: the pointer table at 0x0019A1B0, matched by
// address to the xd3d8 replacements (facts §5; their slots are 0x0019E0E0 + 4 * state, state.cpp).
using ComplexSetter = void(XBOXAPI*)(DWORD);
const ComplexSetter kComplexSetters[] = {
    &D3DDevice_SetRenderState_PSTextureModes,        // 117
    &D3DDevice_SetRenderState_VertexBlend,           // 118
    &D3DDevice_SetRenderState_FogColor,              // 119
    &D3DDevice_SetRenderState_FillMode,              // 120
    &D3DDevice_SetRenderState_BackFillMode,          // 121
    &D3DDevice_SetRenderState_TwoSidedLighting,      // 122
    &D3DDevice_SetRenderState_NormalizeNormals,      // 123
    &D3DDevice_SetRenderState_ZEnable,               // 124
    &D3DDevice_SetRenderState_StencilEnable,         // 125
    &D3DDevice_SetRenderState_StencilFail,           // 126
    &D3DDevice_SetRenderState_FrontFace,             // 127
    &D3DDevice_SetRenderState_CullMode,              // 128
    &D3DDevice_SetRenderState_TextureFactor,         // 129
    &D3DDevice_SetRenderState_ZBias,                 // 130
    &D3DDevice_SetRenderState_LogicOp,               // 131
    &D3DDevice_SetRenderState_EdgeAntiAlias,         // 132
    &D3DDevice_SetRenderState_MultiSampleAntiAlias,  // 133
    &D3DDevice_SetRenderState_MultiSampleMask,       // 134
    &D3DDevice_SetRenderState_MultiSampleMode,       // 135 (the loop skips it)
    &D3DDevice_SetRenderState_MultiSampleRenderTargetMode,  // 136
    &D3DDevice_SetRenderState_ShadowFunc,            // 137
    &D3DDevice_SetRenderState_LineWidth,             // 138
    &D3DDevice_SetRenderState_Dxt1NoiseEnable,       // 139
    &D3DDevice_SetRenderState_YuvEnable,             // 140
    &D3DDevice_SetRenderState_OcclusionCullEnable,   // 141
    &D3DDevice_SetRenderState_StencilCullEnable,     // 142
    &D3DDevice_SetRenderState_RopZCmpAlwaysRead,     // 143
    &D3DDevice_SetRenderState_RopZRead,              // 144
    &D3DDevice_SetRenderState_DoNotCullUncompressed, // 145
};
static_assert(sizeof kComplexSetters / sizeof kComplexSetters[0] == kRsLast - kRsFirstComplex + 1);

// SetRenderStateNotInline (0x0018E960) for the states the default loop reaches. Below 117 it stores
// D3D_g_RenderState[state] (states below 82 also push an NV2A method and states 82-116 OR a dirty bit; there is no push
// buffer, and the dirty word is read only by the draw code xd3d8 replaces). From 117 on it calls the complex setter,
// which stores the slot and ORs its own dirty bits.
void set_render_state_not_inline(DWORD state, DWORD value) {
    if (state < kRsFirstComplex) shadows().write(kRenderStateBase + state * 4, value);
    else kComplexSetters[state - kRsFirstComplex](value);
}

// SetTextureStageStateNotInline (0x0018F270): states below 22 store D3D_g_DeferredTextureState (their dirty bits, like
// those above, only matter to the replaced draw code); 22-27 go to SetTextureState_BumpEnv, 28 TexCoordIndex,
// 29 BorderColor, 30 ColorKeyColor; 31 is ignored.
void set_texture_stage_state_not_inline(DWORD stage, DWORD t, DWORD value) {
    if (t < kTssBumpEnvMat00) shadows().write(kTextureStateBase + stage * kTextureStageStride + t * 4, value);
    else if (t < kTssTexCoordIndex) D3DDevice_SetTextureState_BumpEnv(stage, t, value);
    else if (t == kTssTexCoordIndex) D3DDevice_SetTextureState_TexCoordIndex(stage, value);
    else if (t == kTssBorderColor) D3DDevice_SetTextureState_BorderColor(stage, value);
    else if (t == kTssColorKeyColor) D3DDevice_SetTextureState_ColorKeyColor(stage, value);
}

}  // namespace

void attach_default_state_tables(const uint8_t* base) {
    g_tables = base;
}

void load_default_state(Device& d) {
    // FUN_00192090 (CreateDevice's init) calls SetRenderTarget(device+0x207C, device+0x2088), the back buffer and the
    // auto depth surface, just before 0x001919C0; its tail resets the viewport to the whole target (targets.cpp;
    // carry-over "initial viewport").
    D3DDevice_SetRenderTarget(as_guest(d.back[0]), as_guest(d.depth));

    D3DMATRIX identity;
    std::memcpy(&identity, table_bytes(kIdentityMatrix, sizeof identity), sizeof identity);
    for (DWORD t = 0; t < 10; ++t) set_transform(t, identity);   // VIEW, PROJECTION, TEXTURE0-3, WORLD0-3

    // States 57-145, one dword each. The loop skips table offsets 0xEC (116 SWAPFILTER) and 0x138 (135
    // MULTISAMPLEMODE), whose entries are 0xDEADBEEF placeholders.
    for (DWORD state = kRsFirstDefault; state <= kRsLast; ++state) {
        if (state == kRsSwapFilter || state == kRsMultiSampleMode) continue;
        set_render_state_not_inline(state, table_dword(kDefaultRenderStates + (state - kRsFirstDefault) * 4));
    }
    // ZENABLE = whether the device has an auto depth surface (device+0x2088 != 0); the table's 2 is overwritten.
    set_render_state_not_inline(kRsZEnable, d.depth ? 1 : 0);

    // Every stage gets the same 32 byte-sized defaults, then TEXCOORDINDEX = its own number.
    const uint8_t* stage_defaults = table_bytes(kDefaultStageStates, kTssCount);
    for (DWORD stage = 0; stage < kStages; ++stage) {
        for (DWORD t = 0; t < kTssCount; ++t) set_texture_stage_state_not_inline(stage, t, stage_defaults[t]);
        set_texture_stage_state_not_inline(stage, kTssTexCoordIndex, stage);
    }
    // Only stage 0 is enabled: COLOROP MODULATE, ALPHAOP SELECTARG1. Stages 1-3 keep DISABLE.
    set_texture_stage_state_not_inline(0, kTssColorOp, kTopModulate);
    set_texture_stage_state_not_inline(0, kTssAlphaOp, kTopSelectArg1);
    // SetScreenSpaceOffset(0, 0): kScreenSpaceOffset (default_state.h).
}

}  // namespace xd3d8::detail
