#pragma once
// Xbox D3D state numbers and value enums xd3d8 reads (XDK 4134, as this binary indexes D3D_g_RenderState and
// D3D_g_DeferredTextureState). Source: docs/superpowers/notes/2026-10-04-m3b-facts.md §5 (render states, checked
// against the setter tables 0x001C4248, 0x001C41B8, 0x0019A1B0) and §7 (texture-stage states, D3DTOP, D3DTA, D3DTEXF,
// D3DTADDRESS). Cxbx's X_D3DRS_* numbers are a different, 5933-based superset and must not be used (facts §5).
#include "shadows.h"

namespace xd3d8::detail {

enum RenderState : DWORD {
    kRsZFunc = 57,
    kRsAlphaFunc = 58,
    kRsAlphaBlendEnable = 59,
    kRsAlphaTestEnable = 60,
    kRsAlphaRef = 61,
    kRsSrcBlend = 62,
    kRsDestBlend = 63,
    kRsZWriteEnable = 64,
    kRsColorWriteEnable = 67,
    kRsStencilZFail = 68,
    kRsStencilPass = 69,
    kRsStencilFunc = 70,
    kRsStencilRef = 71,
    kRsStencilMask = 72,
    kRsStencilWriteMask = 73,
    kRsBlendOp = 74,
    kRsFogEnable = 82,
    kRsLighting = 92,
    kRsSpecularEnable = 93,
    kRsAmbient = 105,
    kRsSwapFilter = 116,          // skipped by the default-state loop
    kRsFirstComplex = 117,        // PSTEXTUREMODES: from here on, every state has a complex setter
    kRsPsTextureModes = 117,      // 5 bits per stage (spec M5-D3)
    kRsFogColor = 119,
    kRsZEnable = 124,
    kRsStencilEnable = 125,
    kRsStencilFail = 126,
    kRsFrontFace = 127,
    kRsCullMode = 128,
    kRsMultiSampleMode = 135,     // skipped by the default-state loop
    kRsLast = 145,                // DONOTCULLUNCOMPRESSED
};
constexpr DWORD kRsFirstDefault = kRsZFunc;   // the default-state loop starts at state 57

enum TextureStageState : DWORD {
    kTssAddressU = 0,
    kTssAddressV = 1,
    kTssMagFilter = 3,
    kTssMinFilter = 4,
    kTssMipFilter = 5,
    kTssMipMapLodBias = 6,        // a float, stored as its bits
    kTssColorOp = 12,
    kTssColorArg1 = 14,
    kTssColorArg2 = 15,
    kTssAlphaOp = 16,
    kTssAlphaArg1 = 18,
    kTssAlphaArg2 = 19,
    kTssTextureTransformFlags = 21,   // D3DTTFF: 0 DISABLE, 2 COUNT2 (the only value the game sets; facts §7, §8)
    // The bump matrix, floats stored as their bits. Slot 24 is M11 and 25 is M10 (facts §7 table, from
    // SetTextureStageStateNotInline 0x0018F270): SetTextureState_BumpEnv (0x0018F180) pushes the slots to the NV2A in
    // slot order, so the hardware's words are 00, 01, 11, 10.
    kTssBumpEnvMat00 = 22,
    kTssBumpEnvMat01 = 23,
    kTssBumpEnvMat11 = 24,
    kTssBumpEnvMat10 = 25,
    kTssTexCoordIndex = 28,       // low word: coordinate set; high word: generation mode (0x10000 camera-space normal)
    kTssBorderColor = 29,
    kTssColorKeyColor = 30,
    kTssCount = 32,
};
constexpr DWORD kStages = 4;

// D3DTOP, Xbox numbering (it differs from the PC's after ADDSMOOTH).
enum : DWORD { kTopDisable = 1, kTopSelectArg1 = 2, kTopSelectArg2 = 3, kTopModulate = 4, kTopBlendTextureAlpha = 14 };
// D3DTA. Values with modifier bits (0x10 COMPLEMENT, 0x20 ALPHAREPLICATE) match none of these.
enum : DWORD { kTaDiffuse = 0, kTaCurrent = 1, kTaTexture = 2 };
// D3DTEXF and D3DTADDRESS.
enum : DWORD { kTexfNone = 0, kTexfPoint = 1, kTexfLinear = 2 };
enum : DWORD { kTaddressWrap = 1, kTaddressMirror = 2, kTaddressClamp = 3, kTaddressBorder = 4, kTaddressClampToEdge = 5 };

// D3D_g_RenderState[state] (0x0019E0E0 + 4 * state), the slot the game reads back with GetRenderState.
inline DWORD render_state(DWORD state) { return shadows().read(kRenderStateBase + state * 4); }
// D3D_g_DeferredTextureState[stage * 32 + t] (0x0019DEE0 + stage * 0x80 + t * 4).
inline DWORD stage_state(DWORD stage, DWORD t) {
    return shadows().read(kTextureStateBase + stage * kTextureStageStride + t * 4);
}

}  // namespace xd3d8::detail
