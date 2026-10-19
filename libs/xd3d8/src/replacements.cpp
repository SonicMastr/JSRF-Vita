// The D3D8 functions xd3d8 replaces, named as in symbols/xdk.csv. Conventions: plan Task 1 (notes §1).
#include "xd3d8/xd3d8.h"

#include <cstring>

namespace xd3d8 {

RowClass replacement_class(const char* name) {
    // Spec M18-D4.1. A row is front plus packet when some path through it sends a packet: it changes what the back
    // records. That is the frame's lifecycle (Clear, Swap, the target), a texture (created, uploaded at a draw's bind,
    // destroyed with its memory), the transforms, lights, material, viewport and vertex constants the back keeps
    // (BackState), a draw, or a retired vertex shader. Reset sets the target and clears; CreateDevice sends the
    // device's parameters and the default state's transforms and viewport; CreateTexture makes the rhi texture at once
    // (spec M3b-D6), which opens the frame; the two multisample modes re-run SetRenderTarget (0x0018E8A0,
    // 0x0018E8D0); D3DResource_Release, SetTexture, SetStreamSource and SetIndices may let go of the last reference
    // to a resource, whose textures, and the render targets on its memory, are then destroyed. Every other row
    // touches front state only. tests/xd3d8/test_row_classes.cpp drives every row and checks its class by what it does.
    static const char* const kPacketRows[] = {
        "Direct3D_CreateDevice", "D3DDevice_Reset", "D3DResource_Release", "D3DDevice_Clear", "D3DDevice_Swap",
        "D3DDevice_SetRenderTarget", "D3DDevice_SetTransform", "D3DDevice_SetMaterial", "D3DDevice_SetLight",
        "D3DDevice_LightEnable", "D3DDevice_SetViewport", "D3DDevice_DeleteVertexShader",
        "D3DDevice_SetVertexShaderConstant", "D3DDevice_DrawVertices", "D3DDevice_DrawIndexedVertices",
        "D3DDevice_DrawVerticesUP", "D3DDevice_DrawIndexedVerticesUP", "D3DDevice_End", "D3DDevice_CreateTexture",
        "D3DDevice_SetRenderState_MultiSampleMode", "D3DDevice_SetRenderState_MultiSampleRenderTargetMode",
        "D3DDevice_SetTexture", "D3DDevice_SetStreamSource", "D3DDevice_SetIndices",
    };
    static const char* const kExemptRows[] = {"D3DDevice_BlockUntilVerticalBlank", "d3d__FUN_0018D660"};
    for (const char* row : kPacketRows)
        if (std::strcmp(row, name) == 0) return RowClass::FrontAndPacket;
    for (const char* row : kExemptRows)
        if (std::strcmp(row, name) == 0) return RowClass::Exempt;
    return RowClass::FrontOnly;
}
const std::vector<xkrnl::XdkReplacement>& replacements() {
    static const std::vector<xkrnl::XdkReplacement> list = {
        // Device (spec M3a §4.3)
        xkrnl::xdk_row<&Direct3D_CreateDevice, xkrnl::CallConv::Stdcall>("Direct3D_CreateDevice"),
        xkrnl::xdk_row<&D3DDevice_AddRef, xkrnl::CallConv::Stdcall>("D3DDevice_AddRef"),
        xkrnl::xdk_row<&D3DDevice_Release, xkrnl::CallConv::Stdcall>("D3DDevice_Release"),
        xkrnl::xdk_row<&D3DDevice_Reset, xkrnl::CallConv::Stdcall>("D3DDevice_Reset"),
        xkrnl::xdk_row<&D3DDevice_GetBackBuffer, xkrnl::CallConv::Stdcall>("D3DDevice_GetBackBuffer"),
        xkrnl::xdk_row<&D3DDevice_GetDepthStencilSurface, xkrnl::CallConv::Stdcall>("D3DDevice_GetDepthStencilSurface"),
        xkrnl::xdk_row<&D3DResource_Release, xkrnl::CallConv::Stdcall>("D3DResource_Release"),
        // Present and vblank
        xkrnl::xdk_row<&D3DDevice_Clear, xkrnl::CallConv::Stdcall>("D3DDevice_Clear"),
        xkrnl::xdk_row<&D3DDevice_Swap, xkrnl::CallConv::Stdcall>("D3DDevice_Swap"),
        xkrnl::xdk_row<&D3DDevice_SetVerticalBlankCallback, xkrnl::CallConv::Stdcall>("D3DDevice_SetVerticalBlankCallback"),
        xkrnl::xdk_row<&D3DDevice_BlockUntilVerticalBlank, xkrnl::CallConv::Stdcall>("D3DDevice_BlockUntilVerticalBlank"),
        xkrnl::xdk_row<&d3d__FUN_0018D660, xkrnl::CallConv::Stdcall>("d3d__FUN_0018D660"),
        // Resources
        xkrnl::xdk_row<&D3DDevice_CreateTexture, xkrnl::CallConv::Stdcall>("D3DDevice_CreateTexture"),
        xkrnl::xdk_row<&D3DDevice_CreateVolumeTexture, xkrnl::CallConv::Stdcall>("D3DDevice_CreateVolumeTexture"),
        xkrnl::xdk_row<&D3DDevice_CreateImageSurface, xkrnl::CallConv::Stdcall>("D3DDevice_CreateImageSurface"),
        xkrnl::xdk_row<&D3DDevice_CreateVertexBuffer, xkrnl::CallConv::Stdcall>("D3DDevice_CreateVertexBuffer"),
        xkrnl::xdk_row<&D3DDevice_CreateIndexBuffer, xkrnl::CallConv::Stdcall>("D3DDevice_CreateIndexBuffer"),
        xkrnl::xdk_row<&D3DResource_Register, xkrnl::CallConv::Stdcall>("D3DResource_Register"),
        xkrnl::xdk_row<&D3DTexture_GetSurfaceLevel, xkrnl::CallConv::Stdcall>("D3DTexture_GetSurfaceLevel"),
        xkrnl::xdk_row<&D3DTexture_LockRect, xkrnl::CallConv::Stdcall>("D3DTexture_LockRect"),
        xkrnl::xdk_row<&D3DSurface_LockRect, xkrnl::CallConv::Stdcall>("D3DSurface_LockRect"),
        xkrnl::xdk_row<&D3DVolumeTexture_LockBox, xkrnl::CallConv::Stdcall>("D3DVolumeTexture_LockBox"),
        xkrnl::xdk_row<&D3DVertexBuffer_Lock, xkrnl::CallConv::Stdcall>("D3DVertexBuffer_Lock"),
        xkrnl::xdk_row<&D3DSurface_GetDesc, xkrnl::CallConv::Stdcall>("D3DSurface_GetDesc"),
        xkrnl::xdk_row<&Get2DSurfaceDesc, xkrnl::CallConv::Stdcall>("Get2DSurfaceDesc"),
        // Tiles, targets, copies
        xkrnl::xdk_row<&D3DDevice_GetTile, xkrnl::CallConv::Stdcall>("D3DDevice_GetTile"),
        xkrnl::xdk_row<&D3DDevice_SetTile, xkrnl::CallConv::Stdcall>("D3DDevice_SetTile"),
        xkrnl::xdk_row<&D3DDevice_SetRenderTarget, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderTarget"),
        xkrnl::xdk_row<&D3DDevice_CopyRects, xkrnl::CallConv::Stdcall>("D3DDevice_CopyRects"),
        // State (state.cpp)
        xkrnl::xdk_row<&D3DDevice_SetRenderState_PSTextureModes, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_PSTextureModes"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_VertexBlend, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_VertexBlend"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_FogColor, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_FogColor"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_FillMode, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_FillMode"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_BackFillMode, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_BackFillMode"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_TwoSidedLighting, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_TwoSidedLighting"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_NormalizeNormals, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_NormalizeNormals"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_ZEnable, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_ZEnable"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_StencilEnable, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_StencilEnable"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_StencilFail, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_StencilFail"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_FrontFace, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_FrontFace"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_CullMode, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_CullMode"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_TextureFactor, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_TextureFactor"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_ZBias, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_ZBias"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_LogicOp, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_LogicOp"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_EdgeAntiAlias, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_EdgeAntiAlias"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_MultiSampleAntiAlias, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_MultiSampleAntiAlias"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_MultiSampleMask, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_MultiSampleMask"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_MultiSampleMode, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_MultiSampleMode"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_MultiSampleRenderTargetMode, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_MultiSampleRenderTargetMode"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_ShadowFunc, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_ShadowFunc"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_LineWidth, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_LineWidth"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_Dxt1NoiseEnable, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_Dxt1NoiseEnable"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_YuvEnable, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_YuvEnable"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_OcclusionCullEnable, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_OcclusionCullEnable"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_StencilCullEnable, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_StencilCullEnable"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_RopZCmpAlwaysRead, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_RopZCmpAlwaysRead"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_RopZRead, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_RopZRead"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_DoNotCullUncompressed, xkrnl::CallConv::Stdcall>("D3DDevice_SetRenderState_DoNotCullUncompressed"),
        xkrnl::xdk_row<&D3DDevice_SetRenderState_Simple, xkrnl::CallConv::Fastcall>("D3DDevice_SetRenderState_Simple"),
        xkrnl::xdk_row<&D3DDevice_SetTextureState_TexCoordIndex, xkrnl::CallConv::Stdcall>("D3DDevice_SetTextureState_TexCoordIndex"),
        xkrnl::xdk_row<&D3DDevice_SetTextureState_BumpEnv, xkrnl::CallConv::Stdcall>("D3DDevice_SetTextureState_BumpEnv"),
        xkrnl::xdk_row<&D3DDevice_SetTextureState_BorderColor, xkrnl::CallConv::Stdcall>("D3DDevice_SetTextureState_BorderColor"),
        xkrnl::xdk_row<&D3DDevice_SetTextureState_ColorKeyColor, xkrnl::CallConv::Stdcall>("D3DDevice_SetTextureState_ColorKeyColor"),
        xkrnl::xdk_row<&D3DDevice_SetTransform, xkrnl::CallConv::Stdcall>("D3DDevice_SetTransform"),
        xkrnl::xdk_row<&D3DDevice_GetTransform, xkrnl::CallConv::Stdcall>("D3DDevice_GetTransform"),
        xkrnl::xdk_row<&D3DDevice_SetMaterial, xkrnl::CallConv::Stdcall>("D3DDevice_SetMaterial"),
        xkrnl::xdk_row<&D3DDevice_SetLight, xkrnl::CallConv::Stdcall>("D3DDevice_SetLight"),
        xkrnl::xdk_row<&D3DDevice_LightEnable, xkrnl::CallConv::Stdcall>("D3DDevice_LightEnable"),
        xkrnl::xdk_row<&D3DDevice_SetViewport, xkrnl::CallConv::Stdcall>("D3DDevice_SetViewport"),
        xkrnl::xdk_row<&D3DDevice_SetGammaRamp, xkrnl::CallConv::Stdcall>("D3DDevice_SetGammaRamp"),
        xkrnl::xdk_row<&D3DDevice_GetGammaRamp, xkrnl::CallConv::Stdcall>("D3DDevice_GetGammaRamp"),
        xkrnl::xdk_row<&D3DDevice_SetTexture, xkrnl::CallConv::Stdcall>("D3DDevice_SetTexture"),
        xkrnl::xdk_row<&D3DDevice_GetTexture2, xkrnl::CallConv::Stdcall>("D3DDevice_GetTexture2"),
        xkrnl::xdk_row<&D3DDevice_SetStreamSource, xkrnl::CallConv::Stdcall>("D3DDevice_SetStreamSource"),
        xkrnl::xdk_row<&D3DDevice_SetIndices, xkrnl::CallConv::Stdcall>("D3DDevice_SetIndices"),
        xkrnl::xdk_row<&D3DDevice_SetShaderConstantMode, xkrnl::CallConv::Stdcall>("D3DDevice_SetShaderConstantMode"),
        // Shaders and draws (shaders.cpp, draws.cpp)
        xkrnl::xdk_row<&D3DDevice_CreateVertexShader, xkrnl::CallConv::Stdcall>("D3DDevice_CreateVertexShader"),
        xkrnl::xdk_row<&D3DDevice_DeleteVertexShader, xkrnl::CallConv::Stdcall>("D3DDevice_DeleteVertexShader"),
        xkrnl::xdk_row<&D3DDevice_SetVertexShader, xkrnl::CallConv::Stdcall>("D3DDevice_SetVertexShader"),
        xkrnl::xdk_row<&D3DDevice_SetVertexShaderConstant, xkrnl::CallConv::Stdcall>("D3DDevice_SetVertexShaderConstant"),
        xkrnl::xdk_row<&D3DDevice_CreatePixelShader, xkrnl::CallConv::Stdcall>("D3DDevice_CreatePixelShader"),
        xkrnl::xdk_row<&D3DDevice_DeletePixelShader, xkrnl::CallConv::Stdcall>("D3DDevice_DeletePixelShader"),
        xkrnl::xdk_row<&D3DDevice_SetPixelShader, xkrnl::CallConv::Stdcall>("D3DDevice_SetPixelShader"),
        xkrnl::xdk_row<&D3DDevice_SetPixelShaderConstant, xkrnl::CallConv::Stdcall>("D3DDevice_SetPixelShaderConstant"),
        xkrnl::xdk_row<&D3DDevice_DrawVertices, xkrnl::CallConv::Stdcall>("D3DDevice_DrawVertices"),
        xkrnl::xdk_row<&D3DDevice_DrawIndexedVertices, xkrnl::CallConv::Stdcall>("D3DDevice_DrawIndexedVertices"),
        xkrnl::xdk_row<&D3DDevice_DrawVerticesUP, xkrnl::CallConv::Stdcall>("D3DDevice_DrawVerticesUP"),
        xkrnl::xdk_row<&D3DDevice_DrawIndexedVerticesUP, xkrnl::CallConv::Stdcall>("D3DDevice_DrawIndexedVerticesUP"),
        xkrnl::xdk_row<&D3DDevice_Begin, xkrnl::CallConv::Stdcall>("D3DDevice_Begin"),
        xkrnl::xdk_row<&D3DDevice_End, xkrnl::CallConv::Stdcall>("D3DDevice_End"),
        xkrnl::xdk_row<&D3DDevice_SetVertexData2f, xkrnl::CallConv::Stdcall>("D3DDevice_SetVertexData2f"),
        xkrnl::xdk_row<&D3DDevice_SetVertexData4f, xkrnl::CallConv::Stdcall>("D3DDevice_SetVertexData4f"),
    };
    return list;
}

}  // namespace xd3d8
