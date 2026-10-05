#pragma once
// xd3d8: Xbox D3D8 replacements (spec M3a §4.3). The host registers every row of replacements() as an XDK
// replacement; each function's convention is the one xdk.csv records for it (plan Task 1). M3a records frames for the
// render thread and keeps the game-visible state coherent; draws are counted no-ops.
#include <rhi/rhi.h>
#include <xkrnl/callconv.h>
#include <xkrnl/xdk_replacement.h>

#include <vector>

#include "xd3d8/d3d_types.h"

namespace xd3d8 {

// The XDK's D3D data in the XBE image (spec M3a-D5): D3D_g_pDevice (0x0019DCE0) up to just past D3D_SetPushBufferSize's
// globals (0x0019E32C). Game code reads and writes slots in here directly (notes survey §2).
constexpr DWORD kD3DGlobalsBase = 0x0019DCE0;
constexpr DWORD kD3DGlobalsEnd = 0x0019E340;

// The XDK's default-state tables in the XBE image (spec M3b-D7; facts §5), all in the D3D section: the 4x4 identity
// matrix at 0x0019A170, the texture-stage byte table at 0x0019A5A0 (32 bytes) and the render-state dword table at
// 0x0019A5C0 (89 dwords, states 57-145, ending at 0x0019A724). xd3d8 reads them at CreateDevice only: Reset keeps
// the state (0x0018D040).
constexpr DWORD kD3DTablesBase = 0x0019A170;
constexpr DWORD kD3DTablesEnd = 0x0019A724;

struct Services {
    rhi::FrameQueue* frames = nullptr;   // where Swap hands frames to the render thread; null drops them (tests)
    uint8_t* d3d_globals = nullptr;      // host address of guest 0x0019DCE0 (the mapped XBE), or a test buffer
    const uint8_t* d3d_tables = nullptr; // host address of guest kD3DTablesBase (the mapped XBE), or a test buffer
    // Called by Swap with the presented frame's number, on the game thread, after the frame is handed over and before
    // the vblank wait: the host's per-frame lockstep hash (spec M4b-D8). Null: nothing (normal runs, tests).
    void (*frame_presented)(uint64_t frame) = nullptr;
};
void set_services(const Services& services);

const std::vector<xkrnl::XdkReplacement>& replacements();

// ---- Device (device.cpp). Prototypes and RET n: notes §1. ----
HRESULT XBOXAPI Direct3D_CreateDevice(UINT Adapter, DWORD DeviceType, DWORD hFocusWindow, DWORD BehaviorFlags,
                                      D3DPRESENT_PARAMETERS* pPresentationParameters,
                                      void** ppReturnedDeviceInterface);                              // RET 0x18
DWORD XBOXAPI D3DDevice_AddRef();                                                                      // RET 0
DWORD XBOXAPI D3DDevice_Release();                                                                     // RET 0
HRESULT XBOXAPI D3DDevice_Reset(D3DPRESENT_PARAMETERS* pPresentationParameters);                       // RET 4
HRESULT XBOXAPI D3DDevice_GetBackBuffer(INT BackBuffer, DWORD Type, D3DSurface** ppBackBuffer);       // RET 0xC
HRESULT XBOXAPI D3DDevice_GetDepthStencilSurface(D3DSurface** ppZStencilSurface);                     // RET 4
// Takes void*: one function releases textures, surfaces and buffers alike (Ghidra: D3DResource_Release(void*)).
DWORD XBOXAPI D3DResource_Release(void* pResource);                                                    // RET 4

// ---- Present and vblank (present.cpp) ----
void XBOXAPI D3DDevice_Clear(DWORD Count, const D3DRECT* pRects, DWORD Flags, D3DCOLOR Color, float Z,
                             DWORD Stencil);                                                           // RET 0x18
DWORD XBOXAPI D3DDevice_Swap(DWORD Flags);                                                             // RET 4
void XBOXAPI D3DDevice_SetVerticalBlankCallback(D3DVBLANKCALLBACK pCallback);                          // RET 4
void XBOXAPI D3DDevice_BlockUntilVerticalBlank();                                                      // RET 0
HRESULT XBOXAPI d3d__FUN_0018D660(D3DRASTER_STATUS* pRasterStatus);   // GetRasterStatus-shaped, RET 4

// ---- Resources (resources.cpp). Prototypes and RET n: notes §1. ----
HRESULT XBOXAPI D3DDevice_CreateTexture(UINT Width, UINT Height, UINT Levels, DWORD Usage, DWORD Format, DWORD Pool,
                                        D3DTexture** ppTexture);                                       // RET 0x1C
HRESULT XBOXAPI D3DDevice_CreateVolumeTexture(UINT Width, UINT Height, UINT Depth, UINT Levels, DWORD Usage,
                                              DWORD Format, DWORD Pool, D3DVolumeTexture** ppVolumeTexture);  // 0x20
HRESULT XBOXAPI D3DDevice_CreateImageSurface(UINT Width, UINT Height, DWORD Format, D3DSurface** ppSurface);  // 0x10
HRESULT XBOXAPI D3DDevice_CreateVertexBuffer(UINT Length, DWORD Usage, DWORD FVF, DWORD Pool,
                                             D3DVertexBuffer** ppVertexBuffer);                        // RET 0x14
HRESULT XBOXAPI D3DDevice_CreateIndexBuffer(UINT Length, DWORD Usage, DWORD Format, DWORD Pool,
                                            D3DIndexBuffer** ppIndexBuffer);                           // RET 0x14
void XBOXAPI D3DResource_Register(D3DResource* pResource, void* pBase);                               // RET 8
HRESULT XBOXAPI D3DTexture_GetSurfaceLevel(D3DTexture* pTexture, UINT Level, D3DSurface** ppSurfaceLevel); // 0xC
HRESULT XBOXAPI D3DTexture_LockRect(D3DTexture* pTexture, UINT Level, D3DLOCKED_RECT* pLockedRect,
                                    const D3DRECT* pRect, DWORD Flags);                                // RET 0x14
HRESULT XBOXAPI D3DSurface_LockRect(D3DSurface* pSurface, D3DLOCKED_RECT* pLockedRect, const D3DRECT* pRect,
                                    DWORD Flags);                                                      // RET 0x10
HRESULT XBOXAPI D3DVolumeTexture_LockBox(D3DVolumeTexture* pVolumeTexture, UINT Level, D3DLOCKED_BOX* pLockedVolume,
                                         const void* pBox, DWORD Flags);                               // RET 0x14
HRESULT XBOXAPI D3DVertexBuffer_Lock(D3DVertexBuffer* pVertexBuffer, UINT OffsetToLock, UINT SizeToLock,
                                     BYTE** ppbData, DWORD Flags);                                     // RET 0x14
HRESULT XBOXAPI D3DSurface_GetDesc(D3DSurface* pSurface, D3DSURFACE_DESC* pDesc);                     // RET 8
HRESULT XBOXAPI Get2DSurfaceDesc(D3DPixelContainer* pPixels, DWORD Level, D3DSURFACE_DESC* pDesc);    // RET 0xC

// ---- Tiles, render targets, copies (targets.cpp) ----
void XBOXAPI D3DDevice_GetTile(DWORD Index, D3DTILE* pTile);                                           // RET 8
void XBOXAPI D3DDevice_SetTile(DWORD Index, const D3DTILE* pTile);                                     // RET 8
HRESULT XBOXAPI D3DDevice_SetRenderTarget(D3DSurface* pRenderTarget, D3DSurface* pNewZStencil);       // RET 8
HRESULT XBOXAPI D3DDevice_CopyRects(D3DSurface* pSourceSurface, const D3DRECT* pSourceRectsArray, UINT cRects,
                                    D3DSurface* pDestinationSurface, const D3DPOINT* pDestPointsArray); // RET 0x14

// ---- State (state.cpp). Prototypes and RET n: notes §1; shadow slots and dirty bits: notes §2.2. ----
// Every complex render-state setter is D3DDevice_SetRenderState_<Name>(DWORD Value), RET 4.
void XBOXAPI D3DDevice_SetRenderState_PSTextureModes(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_VertexBlend(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_FogColor(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_FillMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_BackFillMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_TwoSidedLighting(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_NormalizeNormals(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_ZEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_StencilEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_StencilFail(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_FrontFace(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_CullMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_TextureFactor(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_ZBias(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_LogicOp(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_EdgeAntiAlias(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_MultiSampleAntiAlias(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_MultiSampleMask(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_MultiSampleMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_MultiSampleRenderTargetMode(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_ShadowFunc(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_LineWidth(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_Dxt1NoiseEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_YuvEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_OcclusionCullEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_StencilCullEnable(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_RopZCmpAlwaysRead(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_RopZRead(DWORD Value);
void XBOXAPI D3DDevice_SetRenderState_DoNotCullUncompressed(DWORD Value);
// ECX = NV2A method, EDX = value; RET 0 (notes §2.1). The only fastcall function in xd3d8.
void XFASTCALL D3DDevice_SetRenderState_Simple(DWORD Method, DWORD Value);
void XBOXAPI D3DDevice_SetTextureState_TexCoordIndex(DWORD Stage, DWORD Value);                      // RET 8
void XBOXAPI D3DDevice_SetTextureState_BumpEnv(DWORD Stage, DWORD Type, DWORD Value);                // RET 0xC
void XBOXAPI D3DDevice_SetTextureState_BorderColor(DWORD Stage, DWORD Value);                        // RET 8
void XBOXAPI D3DDevice_SetTextureState_ColorKeyColor(DWORD Stage, DWORD Value);                      // RET 8
void XBOXAPI D3DDevice_SetTransform(DWORD State, const D3DMATRIX* pMatrix);                          // RET 8
void XBOXAPI D3DDevice_GetTransform(DWORD State, D3DMATRIX* pMatrix);                                // RET 8
void XBOXAPI D3DDevice_SetMaterial(const D3DMATERIAL8* pMaterial);                                   // RET 4
void XBOXAPI D3DDevice_SetLight(DWORD Index, const D3DLIGHT8* pLight);                               // RET 8
void XBOXAPI D3DDevice_LightEnable(DWORD Index, BOOL Enable);                                        // RET 8
void XBOXAPI D3DDevice_SetViewport(const D3DVIEWPORT8* pViewport);                                   // RET 4
HRESULT XBOXAPI D3DDevice_SetGammaRamp(DWORD Flags, const D3DGAMMARAMP* pRamp);                      // RET 8
void XBOXAPI D3DDevice_GetGammaRamp(D3DGAMMARAMP* pRamp);                                            // RET 4
void XBOXAPI D3DDevice_SetTexture(DWORD Stage, D3DBaseTexture* pTexture);                            // RET 8
HRESULT XBOXAPI D3DDevice_GetTexture2(DWORD Stage, D3DBaseTexture** ppTexture);                      // RET 8
void XBOXAPI D3DDevice_SetStreamSource(UINT StreamNumber, D3DVertexBuffer* pStreamData, UINT Stride); // RET 0xC
void XBOXAPI D3DDevice_SetIndices(D3DIndexBuffer* pIndexData, UINT BaseVertexIndex);                 // RET 8
void XBOXAPI D3DDevice_SetShaderConstantMode(DWORD Mode);                                            // RET 4

// ---- Shaders (shaders.cpp). Prototypes and RET n: notes §1. ----
HRESULT XBOXAPI D3DDevice_CreateVertexShader(const DWORD* pDeclaration, const DWORD* pFunction, DWORD* pHandle,
                                             DWORD Usage);                                             // RET 0x10
void XBOXAPI D3DDevice_DeleteVertexShader(DWORD Handle);                                               // RET 4
void XBOXAPI D3DDevice_SetVertexShader(DWORD Handle);                                                  // RET 4
void XBOXAPI D3DDevice_SetVertexShaderConstant(INT Register, const void* pConstantData, DWORD ConstantCount);  // 0xC
HRESULT XBOXAPI D3DDevice_CreatePixelShader(const void* pPSDef, DWORD* pHandle);                       // RET 8
void XBOXAPI D3DDevice_DeletePixelShader(DWORD Handle);                                                // RET 4
void XBOXAPI D3DDevice_SetPixelShader(DWORD Handle);                                                   // RET 4
void XBOXAPI D3DDevice_SetPixelShaderConstant(DWORD Register, const void* pConstantData, DWORD ConstantCount); // 0xC

// ---- Draws (draws.cpp) ----
void XBOXAPI D3DDevice_DrawVertices(DWORD PrimitiveType, UINT StartVertex, UINT VertexCount);         // RET 0xC
void XBOXAPI D3DDevice_DrawIndexedVertices(DWORD PrimitiveType, UINT VertexCount, const uint16_t* pIndexData); // 0xC
void XBOXAPI D3DDevice_DrawVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void* pVertexStreamZeroData,
                                      UINT VertexStreamZeroStride);                                    // RET 0x10
void XBOXAPI D3DDevice_DrawIndexedVerticesUP(DWORD PrimitiveType, UINT VertexCount, const void* pIndexData,
                                             const void* pVertexStreamZeroData, UINT VertexStreamZeroStride); // 0x14
void XBOXAPI D3DDevice_Begin(DWORD PrimitiveType);                                                     // RET 4
void XBOXAPI D3DDevice_End();                                                                          // RET 0
void XBOXAPI D3DDevice_SetVertexData2f(INT Register, float a, float b);                               // RET 0xC
void XBOXAPI D3DDevice_SetVertexData4f(INT Register, float a, float b, float c, float d);             // RET 0x14

}  // namespace xd3d8
