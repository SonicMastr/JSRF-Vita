// The xd3d8 registration table: each row's name, function and convention, exactly (the pattern of test_xpp.cpp).
// A swapped name/function pair would corrupt the guest's stack; this test catches it.
#include <doctest/doctest.h>
#include <xd3d8/xd3d8.h>

#include <map>
#include <string>

namespace {

struct Expected {
    const void* function;
    xkrnl::CallConv conv;
};

template <typename F>
Expected stdcall_row(F* f) {
    return Expected{reinterpret_cast<const void*>(f), xkrnl::CallConv::Stdcall};
}

}  // namespace

TEST_CASE("xd3d8::replacements lists every replacement with its exact function and convention") {
    using namespace xd3d8;
    const std::map<std::string, Expected> expected = {
        {"Direct3D_CreateDevice", stdcall_row(&Direct3D_CreateDevice)},
        {"D3DDevice_AddRef", stdcall_row(&D3DDevice_AddRef)},
        {"D3DDevice_Release", stdcall_row(&D3DDevice_Release)},
        {"D3DDevice_Reset", stdcall_row(&D3DDevice_Reset)},
        {"D3DDevice_GetBackBuffer", stdcall_row(&D3DDevice_GetBackBuffer)},
        {"D3DDevice_GetDepthStencilSurface", stdcall_row(&D3DDevice_GetDepthStencilSurface)},
        {"D3DResource_Release", stdcall_row(&D3DResource_Release)},
        {"D3DDevice_Clear", stdcall_row(&D3DDevice_Clear)},
        {"D3DDevice_Swap", stdcall_row(&D3DDevice_Swap)},
        {"D3DDevice_SetVerticalBlankCallback", stdcall_row(&D3DDevice_SetVerticalBlankCallback)},
        {"D3DDevice_BlockUntilVerticalBlank", stdcall_row(&D3DDevice_BlockUntilVerticalBlank)},
        {"d3d__FUN_0018D660", stdcall_row(&d3d__FUN_0018D660)},
        {"D3DDevice_CreateTexture", stdcall_row(&D3DDevice_CreateTexture)},
        {"D3DDevice_CreateVolumeTexture", stdcall_row(&D3DDevice_CreateVolumeTexture)},
        {"D3DDevice_CreateImageSurface", stdcall_row(&D3DDevice_CreateImageSurface)},
        {"D3DDevice_CreateVertexBuffer", stdcall_row(&D3DDevice_CreateVertexBuffer)},
        {"D3DDevice_CreateIndexBuffer", stdcall_row(&D3DDevice_CreateIndexBuffer)},
        {"D3DResource_Register", stdcall_row(&D3DResource_Register)},
        {"D3DTexture_GetSurfaceLevel", stdcall_row(&D3DTexture_GetSurfaceLevel)},
        {"D3DTexture_LockRect", stdcall_row(&D3DTexture_LockRect)},
        {"D3DSurface_LockRect", stdcall_row(&D3DSurface_LockRect)},
        {"D3DVolumeTexture_LockBox", stdcall_row(&D3DVolumeTexture_LockBox)},
        {"D3DVertexBuffer_Lock", stdcall_row(&D3DVertexBuffer_Lock)},
        {"D3DSurface_GetDesc", stdcall_row(&D3DSurface_GetDesc)},
        {"Get2DSurfaceDesc", stdcall_row(&Get2DSurfaceDesc)},
        {"D3DDevice_GetTile", stdcall_row(&D3DDevice_GetTile)},
        {"D3DDevice_SetTile", stdcall_row(&D3DDevice_SetTile)},
        {"D3DDevice_SetRenderTarget", stdcall_row(&D3DDevice_SetRenderTarget)},
        {"D3DDevice_CopyRects", stdcall_row(&D3DDevice_CopyRects)},
    };
    const auto& table = replacements();
    CHECK(table.size() == expected.size());
    for (const xkrnl::XdkReplacement& row : table) {
        INFO(row.name);
        const auto it = expected.find(row.name);
        REQUIRE(it != expected.end());
        CHECK(row.function == it->second.function);
        CHECK(row.conv == it->second.conv);
    }
}
