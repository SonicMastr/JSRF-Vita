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
DWORD XBOXAPI D3DResource_Release(D3DResource* pResource);                                             // RET 4

// ---- Present and vblank (present.cpp) ----
void XBOXAPI D3DDevice_Clear(DWORD Count, const D3DRECT* pRects, DWORD Flags, D3DCOLOR Color, float Z,
                             DWORD Stencil);                                                           // RET 0x18
DWORD XBOXAPI D3DDevice_Swap(DWORD Flags);                                                             // RET 4
void XBOXAPI D3DDevice_SetVerticalBlankCallback(D3DVBLANKCALLBACK pCallback);                          // RET 4
void XBOXAPI D3DDevice_BlockUntilVerticalBlank();                                                      // RET 0
HRESULT XBOXAPI d3d__FUN_0018D660(D3DRASTER_STATUS* pRasterStatus);   // GetRasterStatus-shaped, RET 4

}  // namespace xd3d8
