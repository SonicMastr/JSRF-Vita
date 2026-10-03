// The D3D8 functions xd3d8 replaces, named as in symbols/xdk.csv. Conventions: plan Task 1 (notes §1).
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace {

template <typename F>
xkrnl::XdkReplacement stdcall_row(const char* name, F* function) {
    return xkrnl::XdkReplacement{name, reinterpret_cast<const void*>(function), xkrnl::CallConv::Stdcall};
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
    };
    return list;
}

}  // namespace xd3d8
