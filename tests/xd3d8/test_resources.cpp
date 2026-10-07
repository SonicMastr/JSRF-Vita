// Resource creation, registration and locking (spec M3a §4.3; notes §A, §C, §2.3).
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include <cstring>

#include "d3d_fixture.h"
#include "guest_ptr.h"
#include "resources.h"

using namespace xd3d8;
using detail::guest_ptr;

TEST_CASE("CreateTexture builds a swizzled header with full pointers and packed mip levels") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    // 0x0014F7BC: Width = Height, Levels from the game's descriptor, Usage 0, Pool 0.
    REQUIRE(D3DDevice_CreateTexture(64, 64, 0, 0, 0x06 /*A8R8G8B8*/, 0, out(tex)) == kS_OK);
    REQUIRE(tex);
    CHECK(tex->Common == (kCommonTypeTexture | kCommonD3DCreated | 1));
    CHECK(format_code(tex->Format) == 0x06);
    CHECK(format_levels(tex->Format) == 7);   // Levels 0 = the full chain: 64, 32, 16, 8, 4, 2, 1
    CHECK(format_log2_width(tex->Format) == 6);
    CHECK(tex->Size == 0);                    // swizzled: dimensions come from Format
    const detail::LevelLayout l0 = detail::level_layout(*tex, 0);
    const detail::LevelLayout l1 = detail::level_layout(*tex, 1);
    CHECK(l0.offset == 0);
    CHECK(l0.bytes == 64 * 64 * 4);
    CHECK(l1.offset == l0.bytes);
    CHECK(l1.width == 32);
    CHECK(l1.pitch == 32 * 4);

    D3DLOCKED_RECT rect{};
    REQUIRE(D3DTexture_LockRect(gp(tex), 1, g(&rect), nullptr, 0) == kS_OK);
    CHECK(rect.pBits == tex->Data + l1.offset);   // Data + offset, no 0x80000000 (notes §A)
    CHECK(rect.Pitch == 128);
    std::memset(guest_ptr<void>(rect.pBits), 0xAB, l1.bytes);   // the game writes through it
    CHECK(D3DResource_Release(resource(tex)) == 0);
}

TEST_CASE("DXT texture levels use 4x4 blocks") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(16, 16, 3, 0, 0x0C /*DXT1*/, 0, out(tex)) == kS_OK);
    CHECK(detail::level_layout(*tex, 0).bytes == 4 * 4 * 8);   // 16 blocks of 8 bytes
    CHECK(detail::level_layout(*tex, 2).bytes == 8);           // a 4x4 level is one block
    D3DLOCKED_RECT rect{};
    D3DTexture_LockRect(gp(tex), 0, g(&rect), nullptr, 0);
    CHECK(rect.Pitch == 32);   // DXT1 pitch = width * 2 (notes §2.3)
    D3DResource_Release(resource(tex));
}

TEST_CASE("a linear-format texture gets a Size field and one level") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    // 0x0014F96B: the render-target texture uses the back buffer format, a linear one.
    REQUIRE(D3DDevice_CreateTexture(100, 50, 1, 0, 0x11 /*LIN_R5G6B5*/, 0, out(tex)) == kS_OK);
    CHECK(size_width(tex->Size) == 100);
    CHECK(size_height(tex->Size) == 50);
    CHECK(size_pitch(tex->Size) == 256);   // 200 bytes rounded up to 64
    D3DResource_Release(resource(tex));
}

TEST_CASE("CreateVolumeTexture and LockBox") {
    D3dFixture f;
    create_jsrf_device();
    D3DVolumeTexture* vol = nullptr;
    REQUIRE(D3DDevice_CreateVolumeTexture(8, 8, 4, 1, 0, 0x06, 0, out(vol)) == kS_OK);
    CHECK(format_dimension(vol->Format) == 3);
    CHECK(format_log2_depth(vol->Format) == 2);
    D3DLOCKED_BOX box{};
    REQUIRE(D3DVolumeTexture_LockBox(gp(vol), 0, g(&box), 0, 0) == kS_OK);
    CHECK(box.RowPitch == 32);
    CHECK(box.SlicePitch == 256);
    CHECK(box.pBits == vol->Data);
    D3DResource_Release(resource(vol));
}

TEST_CASE("vertex and index buffers hold real memory the game writes through") {
    D3dFixture f;
    create_jsrf_device();
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(256, 0, 0x142, 0, out(vb)) == kS_OK);
    CHECK(vb->Common == (kCommonTypeVertexBuffer | kCommonD3DCreated | 1));
    BYTE* p = nullptr;
    REQUIRE(D3DVertexBuffer_Lock(gp(vb), 16, 0, out(p), 0) == kS_OK);
    CHECK(detail::guest_address(p) == vb->Data + 16);
    std::memset(p, 1, 240);

    D3DIndexBuffer* ib = nullptr;
    // 0x0014D570: Length = (count*2 + 0x1F) & ~0x1F, Format 0x65 (D3DFMT_INDEX16).
    REQUIRE(D3DDevice_CreateIndexBuffer(64, 0, 0x65, 0, out(ib)) == kS_OK);
    CHECK(ib->Common == (kCommonTypeIndexBuffer | kCommonD3DCreated | 1));
    // 0x0015603B: the game reads ib->Data as a plain pointer and writes indices through it.
    std::memset(guest_ptr<void>(ib->Data), 2, 64);
    D3DResource_Release(resource(vb));
    D3DResource_Release(resource(ib));
}

TEST_CASE("Register adds the base without masking (the game's render-target and user-buffer path)") {
    D3dFixture f;
    create_jsrf_device();
    // 0x0014F408-0x0014F453: header from the game, XGSetSurfaceHeader leaves Data = 0, then Register(hdr, mem).
    xkrnl::PVOID mem = xkrnl::MmAllocateContiguousMemoryEx(4096, 0, 0x7FFFFFFF, 0x4000, 4);
    // The headers are the game's, in guest memory.
    D3DSurface& header = f.block.object<D3DSurface>();
    header.Common = 0x50001;   // what XGSetSurfaceHeader writes (notes §A)
    D3DResource_Register(resource(&header), mem);
    CHECK(header.Data == mem);   // the whole guest address, not & 0x3FFFFFF
    D3DResource& offset_header = f.block.object<D3DResource>();
    offset_header.Data = 0x100;
    D3DResource_Register(resource(&offset_header), mem);
    CHECK(offset_header.Data == mem + 0x100);
    xkrnl::MmFreeContiguousMemory(mem);
}

TEST_CASE("GetSurfaceLevel makes a surface that points into the texture and keeps it alive") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    D3DDevice_CreateTexture(32, 32, 2, 0, 0x06, 0, out(tex));
    D3DSurface* level1 = nullptr;
    REQUIRE(D3DTexture_GetSurfaceLevel(gp(tex), 1, out(level1)) == kS_OK);
    CHECK(level1->Parent == detail::guest_address(tex));
    CHECK(level1->Data == tex->Data + detail::level_layout(*tex, 1).offset);
    CHECK(common_refcount(tex->Common) == 2);   // the surface holds a reference on its texture
    D3DSURFACE_DESC desc{};
    REQUIRE(D3DSurface_GetDesc(gp(level1), g(&desc)) == kS_OK);
    CHECK(desc.Width == 16);
    CHECK(desc.Height == 16);
    CHECK(desc.Format == 0x06);
    CHECK(desc.Type == kTypeSurface);
    CHECK(desc.Size == 16 * 16 * 4);
    CHECK(D3DResource_Release(resource(level1)) == 0);   // releases the parent's reference too
    CHECK(common_refcount(tex->Common) == 1);
    D3DResource_Release(resource(tex));
}

TEST_CASE("Get2DSurfaceDesc describes a texture level; LockRect on a surface") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    D3DDevice_CreateTexture(64, 64, 1, 0, 0x0F /*DXT4/5*/, 0, out(tex));
    D3DSURFACE_DESC desc{};
    REQUIRE(Get2DSurfaceDesc(gp(tex), 0, g(&desc)) == kS_OK);
    CHECK(desc.Format == 0x0F);   // 0x0014F047 tests Format == 0xE or 0xF
    CHECK(desc.Width == 64);
    CHECK(desc.Height == 64);
    CHECK(desc.MultiSampleType == kMultisampleNone);
    D3DResource_Release(resource(tex));

    D3DSurface* image = nullptr;
    // 0x00152718: CreateImageSurface, then D3DSurface_LockRect (0x00152754) returns pBits and Pitch.
    REQUIRE(D3DDevice_CreateImageSurface(320, 240, 0x12 /*LIN_A8R8G8B8*/, out(image)) == kS_OK);
    CHECK((image->Common & kCommonSurfaceOwnsMemory) != 0);
    D3DLOCKED_RECT rect{};
    REQUIRE(D3DSurface_LockRect(gp(image), g(&rect), nullptr, 0) == kS_OK);
    CHECK(rect.pBits == image->Data);
    CHECK(rect.Pitch == 1280);
    D3DResource_Release(resource(image));
}

TEST_CASE("Release of a header the game built itself drops the count and frees nothing") {
    D3dFixture f;
    create_jsrf_device();
    // The game's user-memory vertex buffer (0x0014D640): malloc'd header, XGSetVertexBufferHeader (Common 1, no
    // kCommonD3DCreated), then Register with the game's own memory. Header and memory stay the game's.
    xkrnl::PVOID mem = xkrnl::MmAllocateContiguousMemoryEx(4096, 0, 0x7FFFFFFF, 0x4000, 4);
    D3DResource& header = f.block.object<D3DResource>();
    header.Common = 1;
    D3DResource_Register(resource(&header), mem);
    CHECK(D3DResource_Release(resource(&header)) == 0);
    CHECK(header.Common == 0);                       // the count really reached 0 (it used to stay at 1)
    CHECK(xkrnl::MmQueryAllocationSize(mem) > 0);    // the game's memory was not freed
    xkrnl::MmFreeContiguousMemory(mem);

    // A surface header of the same kind, bound as a render target: the device's reference keeps it.
    xkrnl::PVOID surface_mem = xkrnl::MmAllocateContiguousMemoryEx(4096, 0, 0x7FFFFFFF, 0x4000, 4);
    D3DSurface& surface = f.block.object<D3DSurface>();
    surface.Common = 0x50001;   // XGSetSurfaceHeader (notes §A)
    surface.Format = make_format(0x12, 2, 1, 0, 0, 0);
    surface.Size = make_size(16, 16, 64);
    D3DResource_Register(resource(&surface), surface_mem);
    REQUIRE(D3DDevice_SetRenderTarget(gp(&surface), nullptr) == kS_OK);
    CHECK(D3DResource_Release(resource(&surface)) == 0);
    CHECK(surface.Common == (0x50000 | kCommonInternalRefOne));
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    REQUIRE(D3DDevice_SetRenderTarget(gp(back), nullptr) == kS_OK);   // unbinds the game's surface: nothing is freed
    CHECK(surface.Common == 0x50000);
    CHECK(xkrnl::MmQueryAllocationSize(surface_mem) > 0);
    D3DResource_Release(resource(back));
    xkrnl::MmFreeContiguousMemory(surface_mem);
}

TEST_CASE("Get2DSurfaceDesc reports the resource's type and a usage only for level 0") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* tex = nullptr;
    D3DDevice_CreateTexture(32, 32, 2, 0, 0x12 /*LIN_A8R8G8B8*/, 0, out(tex));   // renderable, linear: one level
    D3DSURFACE_DESC desc{};
    Get2DSurfaceDesc(gp(tex), 0, g(&desc));
    CHECK(desc.Type == kTypeTexture);   // Get2DSurfaceDesc stores D3DResource_GetType (0x00192F50)
    CHECK(desc.Usage == 1);
    CHECK(desc.Size == 32 * 128);
    D3DResource_Release(resource(tex));
    D3DDevice_CreateTexture(32, 32, 3, 0, 0x06 /*A8R8G8B8: swizzled, renderable*/, 0, out(tex));
    Get2DSurfaceDesc(gp(tex), 1, g(&desc));
    CHECK(desc.Usage == 0);             // the Usage test is guarded by Level == 0
    CHECK(desc.Width == 16);
    D3DResource_Release(resource(tex));
}
