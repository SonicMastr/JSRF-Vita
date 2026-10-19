// The xd3d8 registration table: each row's name, function and convention, exactly (the pattern of test_xpp.cpp).
// A swapped name/function pair would corrupt the guest's stack; this test catches it.
#include <doctest/doctest.h>
#include <xd3d8/xd3d8.h>

#include <cstddef>
#include <map>
#include <string>

namespace {

struct Expected {
    const void* function;
    xkrnl::CallConv conv;
    size_t argument_bytes = 0;   // the stack the function's parameters take
    size_t ret = 0;              // the original's RET n (xd3d8.h, notes §1)
};

// The stack a stdcall function's parameters take: each is passed as whole dwords (x86 ABI). Every pointer parameter is
// a GuestPtr or GuestAddr (spec M14-D3), 4 bytes on every host, so the sum is the same on x86 and x64 and must be the
// original's RET n: a parameter that grew to 8 bytes would shift every argument after it.
template <typename R, typename... A>
constexpr size_t argument_bytes(R(XBOXAPI*)(A...)) {
    return (size_t(0) + ... + ((sizeof(A) + 3) / 4 * 4));
}

template <typename R, typename... A>
Expected stdcall_row(R(XBOXAPI* f)(A...), size_t ret) {
    return Expected{reinterpret_cast<const void*>(f), xkrnl::CallConv::Stdcall, argument_bytes(f), ret};
}

// The one fastcall row takes both its arguments in ECX and EDX: nothing on the stack (RET 0).
template <typename F>
Expected fastcall_row(F* f) {
    return Expected{reinterpret_cast<const void*>(f), xkrnl::CallConv::Fastcall, 0, 0};
}

}  // namespace

TEST_CASE("xd3d8::replacements lists every replacement with its exact function and convention") {
    using namespace xd3d8;
    const std::map<std::string, Expected> expected = {
        {"Direct3D_CreateDevice", stdcall_row(&Direct3D_CreateDevice, 0x18)},
        {"D3DDevice_AddRef", stdcall_row(&D3DDevice_AddRef, 0x0)},
        {"D3DDevice_Release", stdcall_row(&D3DDevice_Release, 0x0)},
        {"D3DDevice_Reset", stdcall_row(&D3DDevice_Reset, 0x4)},
        {"D3DDevice_GetBackBuffer", stdcall_row(&D3DDevice_GetBackBuffer, 0xC)},
        {"D3DDevice_GetDepthStencilSurface", stdcall_row(&D3DDevice_GetDepthStencilSurface, 0x4)},
        {"D3DResource_Release", stdcall_row(&D3DResource_Release, 0x4)},
        {"D3DDevice_Clear", stdcall_row(&D3DDevice_Clear, 0x18)},
        {"D3DDevice_Swap", stdcall_row(&D3DDevice_Swap, 0x4)},
        {"D3DDevice_SetVerticalBlankCallback", stdcall_row(&D3DDevice_SetVerticalBlankCallback, 0x4)},
        {"D3DDevice_BlockUntilVerticalBlank", stdcall_row(&D3DDevice_BlockUntilVerticalBlank, 0x0)},
        {"d3d__FUN_0018D660", stdcall_row(&d3d__FUN_0018D660, 0x4)},
        {"D3DDevice_CreateTexture", stdcall_row(&D3DDevice_CreateTexture, 0x1C)},
        {"D3DDevice_CreateVolumeTexture", stdcall_row(&D3DDevice_CreateVolumeTexture, 0x20)},
        {"D3DDevice_CreateImageSurface", stdcall_row(&D3DDevice_CreateImageSurface, 0x10)},
        {"D3DDevice_CreateVertexBuffer", stdcall_row(&D3DDevice_CreateVertexBuffer, 0x14)},
        {"D3DDevice_CreateIndexBuffer", stdcall_row(&D3DDevice_CreateIndexBuffer, 0x14)},
        {"D3DResource_Register", stdcall_row(&D3DResource_Register, 0x8)},
        {"D3DTexture_GetSurfaceLevel", stdcall_row(&D3DTexture_GetSurfaceLevel, 0xC)},
        {"D3DTexture_LockRect", stdcall_row(&D3DTexture_LockRect, 0x14)},
        {"D3DSurface_LockRect", stdcall_row(&D3DSurface_LockRect, 0x10)},
        {"D3DVolumeTexture_LockBox", stdcall_row(&D3DVolumeTexture_LockBox, 0x14)},
        {"D3DVertexBuffer_Lock", stdcall_row(&D3DVertexBuffer_Lock, 0x14)},
        {"D3DSurface_GetDesc", stdcall_row(&D3DSurface_GetDesc, 0x8)},
        {"Get2DSurfaceDesc", stdcall_row(&Get2DSurfaceDesc, 0xC)},
        {"D3DDevice_GetTile", stdcall_row(&D3DDevice_GetTile, 0x8)},
        {"D3DDevice_SetTile", stdcall_row(&D3DDevice_SetTile, 0x8)},
        {"D3DDevice_SetRenderTarget", stdcall_row(&D3DDevice_SetRenderTarget, 0x8)},
        {"D3DDevice_CopyRects", stdcall_row(&D3DDevice_CopyRects, 0x14)},
        {"D3DDevice_SetRenderState_PSTextureModes", stdcall_row(&D3DDevice_SetRenderState_PSTextureModes, 0x4)},
        {"D3DDevice_SetRenderState_VertexBlend", stdcall_row(&D3DDevice_SetRenderState_VertexBlend, 0x4)},
        {"D3DDevice_SetRenderState_FogColor", stdcall_row(&D3DDevice_SetRenderState_FogColor, 0x4)},
        {"D3DDevice_SetRenderState_FillMode", stdcall_row(&D3DDevice_SetRenderState_FillMode, 0x4)},
        {"D3DDevice_SetRenderState_BackFillMode", stdcall_row(&D3DDevice_SetRenderState_BackFillMode, 0x4)},
        {"D3DDevice_SetRenderState_TwoSidedLighting", stdcall_row(&D3DDevice_SetRenderState_TwoSidedLighting, 0x4)},
        {"D3DDevice_SetRenderState_NormalizeNormals", stdcall_row(&D3DDevice_SetRenderState_NormalizeNormals, 0x4)},
        {"D3DDevice_SetRenderState_ZEnable", stdcall_row(&D3DDevice_SetRenderState_ZEnable, 0x4)},
        {"D3DDevice_SetRenderState_StencilEnable", stdcall_row(&D3DDevice_SetRenderState_StencilEnable, 0x4)},
        {"D3DDevice_SetRenderState_StencilFail", stdcall_row(&D3DDevice_SetRenderState_StencilFail, 0x4)},
        {"D3DDevice_SetRenderState_FrontFace", stdcall_row(&D3DDevice_SetRenderState_FrontFace, 0x4)},
        {"D3DDevice_SetRenderState_CullMode", stdcall_row(&D3DDevice_SetRenderState_CullMode, 0x4)},
        {"D3DDevice_SetRenderState_TextureFactor", stdcall_row(&D3DDevice_SetRenderState_TextureFactor, 0x4)},
        {"D3DDevice_SetRenderState_ZBias", stdcall_row(&D3DDevice_SetRenderState_ZBias, 0x4)},
        {"D3DDevice_SetRenderState_LogicOp", stdcall_row(&D3DDevice_SetRenderState_LogicOp, 0x4)},
        {"D3DDevice_SetRenderState_EdgeAntiAlias", stdcall_row(&D3DDevice_SetRenderState_EdgeAntiAlias, 0x4)},
        {"D3DDevice_SetRenderState_MultiSampleAntiAlias", stdcall_row(&D3DDevice_SetRenderState_MultiSampleAntiAlias, 0x4)},
        {"D3DDevice_SetRenderState_MultiSampleMask", stdcall_row(&D3DDevice_SetRenderState_MultiSampleMask, 0x4)},
        {"D3DDevice_SetRenderState_MultiSampleMode", stdcall_row(&D3DDevice_SetRenderState_MultiSampleMode, 0x4)},
        {"D3DDevice_SetRenderState_MultiSampleRenderTargetMode", stdcall_row(&D3DDevice_SetRenderState_MultiSampleRenderTargetMode, 0x4)},
        {"D3DDevice_SetRenderState_ShadowFunc", stdcall_row(&D3DDevice_SetRenderState_ShadowFunc, 0x4)},
        {"D3DDevice_SetRenderState_LineWidth", stdcall_row(&D3DDevice_SetRenderState_LineWidth, 0x4)},
        {"D3DDevice_SetRenderState_Dxt1NoiseEnable", stdcall_row(&D3DDevice_SetRenderState_Dxt1NoiseEnable, 0x4)},
        {"D3DDevice_SetRenderState_YuvEnable", stdcall_row(&D3DDevice_SetRenderState_YuvEnable, 0x4)},
        {"D3DDevice_SetRenderState_OcclusionCullEnable", stdcall_row(&D3DDevice_SetRenderState_OcclusionCullEnable, 0x4)},
        {"D3DDevice_SetRenderState_StencilCullEnable", stdcall_row(&D3DDevice_SetRenderState_StencilCullEnable, 0x4)},
        {"D3DDevice_SetRenderState_RopZCmpAlwaysRead", stdcall_row(&D3DDevice_SetRenderState_RopZCmpAlwaysRead, 0x4)},
        {"D3DDevice_SetRenderState_RopZRead", stdcall_row(&D3DDevice_SetRenderState_RopZRead, 0x4)},
        {"D3DDevice_SetRenderState_DoNotCullUncompressed", stdcall_row(&D3DDevice_SetRenderState_DoNotCullUncompressed, 0x4)},
        {"D3DDevice_SetRenderState_Simple", fastcall_row(&D3DDevice_SetRenderState_Simple)},
        {"D3DDevice_SetTextureState_TexCoordIndex", stdcall_row(&D3DDevice_SetTextureState_TexCoordIndex, 0x8)},
        {"D3DDevice_SetTextureState_BumpEnv", stdcall_row(&D3DDevice_SetTextureState_BumpEnv, 0xC)},
        {"D3DDevice_SetTextureState_BorderColor", stdcall_row(&D3DDevice_SetTextureState_BorderColor, 0x8)},
        {"D3DDevice_SetTextureState_ColorKeyColor", stdcall_row(&D3DDevice_SetTextureState_ColorKeyColor, 0x8)},
        {"D3DDevice_SetTransform", stdcall_row(&D3DDevice_SetTransform, 0x8)},
        {"D3DDevice_GetTransform", stdcall_row(&D3DDevice_GetTransform, 0x8)},
        {"D3DDevice_SetMaterial", stdcall_row(&D3DDevice_SetMaterial, 0x4)},
        {"D3DDevice_SetLight", stdcall_row(&D3DDevice_SetLight, 0x8)},
        {"D3DDevice_LightEnable", stdcall_row(&D3DDevice_LightEnable, 0x8)},
        {"D3DDevice_SetViewport", stdcall_row(&D3DDevice_SetViewport, 0x4)},
        {"D3DDevice_SetGammaRamp", stdcall_row(&D3DDevice_SetGammaRamp, 0x8)},
        {"D3DDevice_GetGammaRamp", stdcall_row(&D3DDevice_GetGammaRamp, 0x4)},
        {"D3DDevice_SetTexture", stdcall_row(&D3DDevice_SetTexture, 0x8)},
        {"D3DDevice_GetTexture2", stdcall_row(&D3DDevice_GetTexture2, 0x8)},
        {"D3DDevice_SetStreamSource", stdcall_row(&D3DDevice_SetStreamSource, 0xC)},
        {"D3DDevice_SetIndices", stdcall_row(&D3DDevice_SetIndices, 0x8)},
        {"D3DDevice_SetShaderConstantMode", stdcall_row(&D3DDevice_SetShaderConstantMode, 0x4)},
        {"D3DDevice_CreateVertexShader", stdcall_row(&D3DDevice_CreateVertexShader, 0x10)},
        {"D3DDevice_DeleteVertexShader", stdcall_row(&D3DDevice_DeleteVertexShader, 0x4)},
        {"D3DDevice_SetVertexShader", stdcall_row(&D3DDevice_SetVertexShader, 0x4)},
        {"D3DDevice_SetVertexShaderConstant", stdcall_row(&D3DDevice_SetVertexShaderConstant, 0xC)},
        {"D3DDevice_CreatePixelShader", stdcall_row(&D3DDevice_CreatePixelShader, 0x8)},
        {"D3DDevice_DeletePixelShader", stdcall_row(&D3DDevice_DeletePixelShader, 0x4)},
        {"D3DDevice_SetPixelShader", stdcall_row(&D3DDevice_SetPixelShader, 0x4)},
        {"D3DDevice_SetPixelShaderConstant", stdcall_row(&D3DDevice_SetPixelShaderConstant, 0xC)},
        {"D3DDevice_DrawVertices", stdcall_row(&D3DDevice_DrawVertices, 0xC)},
        {"D3DDevice_DrawIndexedVertices", stdcall_row(&D3DDevice_DrawIndexedVertices, 0xC)},
        {"D3DDevice_DrawVerticesUP", stdcall_row(&D3DDevice_DrawVerticesUP, 0x10)},
        {"D3DDevice_DrawIndexedVerticesUP", stdcall_row(&D3DDevice_DrawIndexedVerticesUP, 0x14)},
        {"D3DDevice_Begin", stdcall_row(&D3DDevice_Begin, 0x4)},
        {"D3DDevice_End", stdcall_row(&D3DDevice_End, 0x0)},
        {"D3DDevice_SetVertexData2f", stdcall_row(&D3DDevice_SetVertexData2f, 0xC)},
        {"D3DDevice_SetVertexData4f", stdcall_row(&D3DDevice_SetVertexData4f, 0x14)},
    };
    const auto& table = replacements();
    CHECK(table.size() == expected.size());
    for (const xkrnl::XdkReplacement& row : table) {
        INFO(row.name);
        const auto it = expected.find(row.name);
        REQUIRE(it != expected.end());
        CHECK(row.function == it->second.function);
        CHECK(row.conv == it->second.conv);
        CHECK(it->second.argument_bytes == it->second.ret);
    }
}

TEST_CASE("xd3d8 replaces exactly the 92 D3D8 functions of plan Task 1") {
    // Task 1's table: every D3D8 function the game calls that is not NATIVE-SAFE or already native, 92 in all. The
    // 12 redirect=no functions are never registered (plan ruling P3).
    CHECK(xd3d8::replacements().size() == 92);
}

TEST_CASE("M18-D4.1: every row has its class: front only, front plus packet, or exempt from the entry check") {
    using xd3d8::RowClass;
    // Spec M18-D4.1. The rows that change what the back records send packets; the two vblank rows may run on any
    // thread; every other row touches front state only.
    const std::map<std::string, RowClass> packet_or_exempt = {
        {"Direct3D_CreateDevice", RowClass::FrontAndPacket},
        {"D3DDevice_Release", RowClass::FrontAndPacket},
        {"D3DDevice_Reset", RowClass::FrontAndPacket},
        {"D3DResource_Release", RowClass::FrontAndPacket},
        {"D3DDevice_Clear", RowClass::FrontAndPacket},
        {"D3DDevice_Swap", RowClass::FrontAndPacket},
        {"D3DDevice_SetRenderTarget", RowClass::FrontAndPacket},
        {"D3DDevice_SetTransform", RowClass::FrontAndPacket},
        {"D3DDevice_SetMaterial", RowClass::FrontAndPacket},
        {"D3DDevice_SetLight", RowClass::FrontAndPacket},
        {"D3DDevice_LightEnable", RowClass::FrontAndPacket},
        {"D3DDevice_SetViewport", RowClass::FrontAndPacket},
        {"D3DDevice_DeleteVertexShader", RowClass::FrontAndPacket},
        {"D3DDevice_SetVertexShaderConstant", RowClass::FrontAndPacket},
        {"D3DDevice_DrawVertices", RowClass::FrontAndPacket},
        {"D3DDevice_DrawIndexedVertices", RowClass::FrontAndPacket},
        {"D3DDevice_DrawVerticesUP", RowClass::FrontAndPacket},
        {"D3DDevice_DrawIndexedVerticesUP", RowClass::FrontAndPacket},
        {"D3DDevice_End", RowClass::FrontAndPacket},
        {"D3DDevice_BlockUntilVerticalBlank", RowClass::Exempt},
        {"d3d__FUN_0018D660", RowClass::Exempt},
    };
    size_t front_only = 0;
    for (const xkrnl::XdkReplacement& row : xd3d8::replacements()) {
        INFO(row.name);
        const auto it = packet_or_exempt.find(row.name);
        const RowClass expected = it == packet_or_exempt.end() ? RowClass::FrontOnly : it->second;
        CHECK(xd3d8::replacement_class(row.name) == expected);
        front_only += expected == RowClass::FrontOnly;
    }
    CHECK(front_only == 92 - packet_or_exempt.size());   // 71 front-only rows: every name above is a row
}
