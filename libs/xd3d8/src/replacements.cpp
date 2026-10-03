// The D3D8 functions xd3d8 replaces, named as in symbols/xdk.csv. Conventions: plan Task 1 (notes §1).
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

template <typename F>
xkrnl::XdkReplacement stdcall_row(const char* name, F* function) {
    return xkrnl::XdkReplacement{name, reinterpret_cast<const void*>(function), xkrnl::CallConv::Stdcall};
}

template <typename F>
xkrnl::XdkReplacement fastcall_row(const char* name, F* function) {
    return xkrnl::XdkReplacement{name, reinterpret_cast<const void*>(function), xkrnl::CallConv::Fastcall};
}

}  // namespace

const std::vector<xkrnl::XdkReplacement>& replacements() {
    static const std::vector<xkrnl::XdkReplacement> list = {
        // Device (spec M3a §4.3)
        stdcall_row("Direct3D_CreateDevice", &Direct3D_CreateDevice),
        stdcall_row("D3DDevice_AddRef", &D3DDevice_AddRef),
        stdcall_row("D3DDevice_Release", &D3DDevice_Release),
        stdcall_row("D3DDevice_Reset", &D3DDevice_Reset),
        stdcall_row("D3DDevice_GetBackBuffer", &D3DDevice_GetBackBuffer),
        stdcall_row("D3DDevice_GetDepthStencilSurface", &D3DDevice_GetDepthStencilSurface),
        stdcall_row("D3DResource_Release", &D3DResource_Release),
        // Present and vblank
        stdcall_row("D3DDevice_Clear", &D3DDevice_Clear),
        stdcall_row("D3DDevice_Swap", &D3DDevice_Swap),
        stdcall_row("D3DDevice_SetVerticalBlankCallback", &D3DDevice_SetVerticalBlankCallback),
        stdcall_row("D3DDevice_BlockUntilVerticalBlank", &D3DDevice_BlockUntilVerticalBlank),
        stdcall_row("d3d__FUN_0018D660", &d3d__FUN_0018D660),
        // Resources
        stdcall_row("D3DDevice_CreateTexture", &D3DDevice_CreateTexture),
        stdcall_row("D3DDevice_CreateVolumeTexture", &D3DDevice_CreateVolumeTexture),
        stdcall_row("D3DDevice_CreateImageSurface", &D3DDevice_CreateImageSurface),
        stdcall_row("D3DDevice_CreateVertexBuffer", &D3DDevice_CreateVertexBuffer),
        stdcall_row("D3DDevice_CreateIndexBuffer", &D3DDevice_CreateIndexBuffer),
        stdcall_row("D3DResource_Register", &D3DResource_Register),
        stdcall_row("D3DTexture_GetSurfaceLevel", &D3DTexture_GetSurfaceLevel),
        stdcall_row("D3DTexture_LockRect", &D3DTexture_LockRect),
        stdcall_row("D3DSurface_LockRect", &D3DSurface_LockRect),
        stdcall_row("D3DVolumeTexture_LockBox", &D3DVolumeTexture_LockBox),
        stdcall_row("D3DVertexBuffer_Lock", &D3DVertexBuffer_Lock),
        stdcall_row("D3DSurface_GetDesc", &D3DSurface_GetDesc),
        stdcall_row("Get2DSurfaceDesc", &Get2DSurfaceDesc),
        // Tiles, targets, copies
        stdcall_row("D3DDevice_GetTile", &D3DDevice_GetTile),
        stdcall_row("D3DDevice_SetTile", &D3DDevice_SetTile),
        stdcall_row("D3DDevice_SetRenderTarget", &D3DDevice_SetRenderTarget),
        stdcall_row("D3DDevice_CopyRects", &D3DDevice_CopyRects),
        // State (state.cpp)
        stdcall_row("D3DDevice_SetRenderState_PSTextureModes", &D3DDevice_SetRenderState_PSTextureModes),
        stdcall_row("D3DDevice_SetRenderState_VertexBlend", &D3DDevice_SetRenderState_VertexBlend),
        stdcall_row("D3DDevice_SetRenderState_FogColor", &D3DDevice_SetRenderState_FogColor),
        stdcall_row("D3DDevice_SetRenderState_FillMode", &D3DDevice_SetRenderState_FillMode),
        stdcall_row("D3DDevice_SetRenderState_BackFillMode", &D3DDevice_SetRenderState_BackFillMode),
        stdcall_row("D3DDevice_SetRenderState_TwoSidedLighting", &D3DDevice_SetRenderState_TwoSidedLighting),
        stdcall_row("D3DDevice_SetRenderState_NormalizeNormals", &D3DDevice_SetRenderState_NormalizeNormals),
        stdcall_row("D3DDevice_SetRenderState_ZEnable", &D3DDevice_SetRenderState_ZEnable),
        stdcall_row("D3DDevice_SetRenderState_StencilEnable", &D3DDevice_SetRenderState_StencilEnable),
        stdcall_row("D3DDevice_SetRenderState_StencilFail", &D3DDevice_SetRenderState_StencilFail),
        stdcall_row("D3DDevice_SetRenderState_FrontFace", &D3DDevice_SetRenderState_FrontFace),
        stdcall_row("D3DDevice_SetRenderState_CullMode", &D3DDevice_SetRenderState_CullMode),
        stdcall_row("D3DDevice_SetRenderState_TextureFactor", &D3DDevice_SetRenderState_TextureFactor),
        stdcall_row("D3DDevice_SetRenderState_ZBias", &D3DDevice_SetRenderState_ZBias),
        stdcall_row("D3DDevice_SetRenderState_LogicOp", &D3DDevice_SetRenderState_LogicOp),
        stdcall_row("D3DDevice_SetRenderState_EdgeAntiAlias", &D3DDevice_SetRenderState_EdgeAntiAlias),
        stdcall_row("D3DDevice_SetRenderState_MultiSampleAntiAlias", &D3DDevice_SetRenderState_MultiSampleAntiAlias),
        stdcall_row("D3DDevice_SetRenderState_MultiSampleMask", &D3DDevice_SetRenderState_MultiSampleMask),
        stdcall_row("D3DDevice_SetRenderState_MultiSampleMode", &D3DDevice_SetRenderState_MultiSampleMode),
        stdcall_row("D3DDevice_SetRenderState_MultiSampleRenderTargetMode", &D3DDevice_SetRenderState_MultiSampleRenderTargetMode),
        stdcall_row("D3DDevice_SetRenderState_ShadowFunc", &D3DDevice_SetRenderState_ShadowFunc),
        stdcall_row("D3DDevice_SetRenderState_LineWidth", &D3DDevice_SetRenderState_LineWidth),
        stdcall_row("D3DDevice_SetRenderState_Dxt1NoiseEnable", &D3DDevice_SetRenderState_Dxt1NoiseEnable),
        stdcall_row("D3DDevice_SetRenderState_YuvEnable", &D3DDevice_SetRenderState_YuvEnable),
        stdcall_row("D3DDevice_SetRenderState_OcclusionCullEnable", &D3DDevice_SetRenderState_OcclusionCullEnable),
        stdcall_row("D3DDevice_SetRenderState_StencilCullEnable", &D3DDevice_SetRenderState_StencilCullEnable),
        stdcall_row("D3DDevice_SetRenderState_RopZCmpAlwaysRead", &D3DDevice_SetRenderState_RopZCmpAlwaysRead),
        stdcall_row("D3DDevice_SetRenderState_RopZRead", &D3DDevice_SetRenderState_RopZRead),
        stdcall_row("D3DDevice_SetRenderState_DoNotCullUncompressed", &D3DDevice_SetRenderState_DoNotCullUncompressed),
        fastcall_row("D3DDevice_SetRenderState_Simple", &D3DDevice_SetRenderState_Simple),
        stdcall_row("D3DDevice_SetTextureState_TexCoordIndex", &D3DDevice_SetTextureState_TexCoordIndex),
        stdcall_row("D3DDevice_SetTextureState_BumpEnv", &D3DDevice_SetTextureState_BumpEnv),
        stdcall_row("D3DDevice_SetTextureState_BorderColor", &D3DDevice_SetTextureState_BorderColor),
        stdcall_row("D3DDevice_SetTextureState_ColorKeyColor", &D3DDevice_SetTextureState_ColorKeyColor),
        stdcall_row("D3DDevice_SetTransform", &D3DDevice_SetTransform),
        stdcall_row("D3DDevice_GetTransform", &D3DDevice_GetTransform),
        stdcall_row("D3DDevice_SetMaterial", &D3DDevice_SetMaterial),
        stdcall_row("D3DDevice_SetLight", &D3DDevice_SetLight),
        stdcall_row("D3DDevice_LightEnable", &D3DDevice_LightEnable),
        stdcall_row("D3DDevice_SetViewport", &D3DDevice_SetViewport),
        stdcall_row("D3DDevice_SetGammaRamp", &D3DDevice_SetGammaRamp),
        stdcall_row("D3DDevice_GetGammaRamp", &D3DDevice_GetGammaRamp),
        stdcall_row("D3DDevice_SetTexture", &D3DDevice_SetTexture),
        stdcall_row("D3DDevice_GetTexture2", &D3DDevice_GetTexture2),
        stdcall_row("D3DDevice_SetStreamSource", &D3DDevice_SetStreamSource),
        stdcall_row("D3DDevice_SetIndices", &D3DDevice_SetIndices),
        stdcall_row("D3DDevice_SetShaderConstantMode", &D3DDevice_SetShaderConstantMode),
        // Shaders and draws (shaders.cpp, draws.cpp)
        stdcall_row("D3DDevice_CreateVertexShader", &D3DDevice_CreateVertexShader),
        stdcall_row("D3DDevice_DeleteVertexShader", &D3DDevice_DeleteVertexShader),
        stdcall_row("D3DDevice_SetVertexShader", &D3DDevice_SetVertexShader),
        stdcall_row("D3DDevice_SetVertexShaderConstant", &D3DDevice_SetVertexShaderConstant),
        stdcall_row("D3DDevice_CreatePixelShader", &D3DDevice_CreatePixelShader),
        stdcall_row("D3DDevice_DeletePixelShader", &D3DDevice_DeletePixelShader),
        stdcall_row("D3DDevice_SetPixelShader", &D3DDevice_SetPixelShader),
        stdcall_row("D3DDevice_SetPixelShaderConstant", &D3DDevice_SetPixelShaderConstant),
        stdcall_row("D3DDevice_DrawVertices", &D3DDevice_DrawVertices),
        stdcall_row("D3DDevice_DrawIndexedVertices", &D3DDevice_DrawIndexedVertices),
        stdcall_row("D3DDevice_DrawVerticesUP", &D3DDevice_DrawVerticesUP),
        stdcall_row("D3DDevice_DrawIndexedVerticesUP", &D3DDevice_DrawIndexedVerticesUP),
        stdcall_row("D3DDevice_Begin", &D3DDevice_Begin),
        stdcall_row("D3DDevice_End", &D3DDevice_End),
        stdcall_row("D3DDevice_SetVertexData2f", &D3DDevice_SetVertexData2f),
        stdcall_row("D3DDevice_SetVertexData4f", &D3DDevice_SetVertexData4f),
    };
    return list;
}

}  // namespace xd3d8
