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

struct Services {
    rhi::FrameQueue* frames = nullptr;   // where Swap hands frames to the render thread; null drops them (tests)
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

}  // namespace xd3d8
