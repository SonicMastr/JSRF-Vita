#pragma once
// Xbox D3D state numbers and value enums xd3d8 reads (XDK 4134, as this binary indexes D3D_g_RenderState and
// D3D_g_DeferredTextureState). Source: docs/superpowers/notes/2026-10-04-m3b-facts.md §5 (render states, checked
// against the setter tables 0x001C4248, 0x001C41B8, 0x0019A1B0) and §7 (texture-stage states, D3DTOP, D3DTA, D3DTEXF,
// D3DTADDRESS). Cxbx's X_D3DRS_* numbers are a different, 5933-based superset and must not be used (facts §5).
//
// Spec M18-D4.1: the numbers, the shadow addresses and the snapshot range are shared by both halves of xd3d8, so they
// live in the back (xd3d8_back) with no accessor: the front reads the live shadows (render_states.h), the back the
// snapshot's bytes (shadow_view.h).
#include <cstddef>

#include "xd3d8_back/d3d_layouts.h"

namespace xd3d8::detail {

constexpr DWORD kTextureStateBase = 0x0019DEE0;     // D3D_g_DeferredTextureState: 0x80 bytes per stage
constexpr DWORD kTextureStageStride = 0x80;
constexpr DWORD kRenderStateBase = 0x0019E0E0;      // D3D_g_RenderState: index = (address - base) / 4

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

// D3D_g_DeferredTextureState (4 stages x 0x80 bytes from 0x0019DEE0) and, right after it, D3D_g_RenderState[0..145]
// (0x0019E0E0 + 4 * state; state 145, DONOTCULLUNCOMPRESSED, is the last one, kRsLast): the bytes every draw's state is
// computed from, which the front compares at each draw and the back reads from a snapshot (spec M18-D4.2).
constexpr DWORD kSnapshotBegin = kTextureStateBase;                   // 0x0019DEE0
constexpr DWORD kSnapshotEnd = kRenderStateBase + (kRsLast + 1) * 4;  // 0x0019E328
constexpr size_t kSnapshotBytes = kSnapshotEnd - kSnapshotBegin;      // 0x448
static_assert(kSnapshotBegin + kStages * kTextureStageStride == kRenderStateBase,
              "the stage states end where the render states begin");

// SetScreenSpaceOffset(0, 0), the last call of the XDK's default state 0x001919C0, stores 0.53125 + 0 in both
// coordinates (0x0018E3C0; the constant at 0x0019A040): the NV2A pixel-centre bias that every pre-transformed position
// gets (facts §2). xd3d8 does not replace SetScreenSpaceOffset (xdk.csv row 0x0018E3C0), so this default is the value
// the vertex path uses (xyzrhw_to_clip; c[-37]).
constexpr float kScreenSpaceOffset = 0.53125f;

}  // namespace xd3d8::detail
