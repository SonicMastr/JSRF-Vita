// Tiles, render targets and CopyRects (spec M3a §4.3; notes §E, §1 rows 0x0018D0F0, 0x0018D7C0).
#include <doctest/doctest.h>

#include <cstring>

#include "d3d_fixture.h"
#include "guest_ptr.h"

using namespace xd3d8;

TEST_CASE("unused tiles read back as zeros, and SetTile/GetTile round-trip pMemory exactly") {
    D3dFixture f;
    create_jsrf_device();
    for (DWORD i = 0; i < 8; ++i) {
        D3DTILE t{};
        t.pMemory = 0xFFFFFFFF;
        D3DDevice_GetTile(i, &t);
        CHECK(t.pMemory == 0);   // 0x0014F340 looks for a free slot this way
    }
    D3DTILE tile{0x84000001, 0x01230000, 0x12C000, 0xA00, 0x100, 0};
    D3DDevice_SetTile(3, &tile);
    D3DTILE back{};
    D3DDevice_GetTile(3, &back);
    CHECK(std::memcmp(&back, &tile, sizeof tile) == 0);   // pMemory is later freed with MmFreeContiguousMemory
    D3DDevice_SetTile(3, nullptr);   // 0x0014F4DE / 0x0014E5C6: NULL clears the slot
    D3DDevice_GetTile(3, &back);
    CHECK(back.pMemory == 0);
}

TEST_CASE("SetRenderTarget moves Clear's target, and holds a reference on the bound surfaces") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* image = nullptr;
    D3DDevice_CreateImageSurface(64, 64, 0x12, &image);
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, &back);
    const DWORD back_data = back->Data;
    REQUIRE(D3DDevice_SetRenderTarget(image, nullptr) == kS_OK);
    CHECK(common_internal_refs(image->Common) == 1);
    // The back buffer lost its "bound as target" reference but keeps the device's own: still alive.
    CHECK(common_internal_refs(back->Common) == 1);
    CHECK(back->Data == back_data);
    CHECK(D3DResource_Release(image) == 0);   // the game's reference is gone, but the device still holds one
    CHECK(image->Data != 0);
    // A clear of a target that is not the back buffer does not reach the screen.
    D3DDevice_Clear(0, nullptr, kClearTarget, 0xFFFFFFFF, 1.0f, 0);
    D3DDevice_Swap(0);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    CHECK_FALSE(frame.pass_clear(0).color);
    REQUIRE(D3DDevice_SetRenderTarget(back, nullptr) == kS_OK);   // drops the image's last reference: destroyed
    D3DResource_Release(back);
}

TEST_CASE("CopyRects copies between linear surfaces of the same format") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* src = nullptr;
    D3DSurface* dst = nullptr;
    D3DDevice_CreateImageSurface(16, 16, 0x12, &src);
    D3DDevice_CreateImageSurface(16, 16, 0x12, &dst);
    auto* s = detail::guest_ptr<uint32_t>(src->Data);
    for (int i = 0; i < 16 * 16; ++i) s[i] = 0xFF000000u | uint32_t(i);
    D3DRECT r{4, 4, 8, 8};
    D3DPOINT to{0, 0};
    REQUIRE(D3DDevice_CopyRects(src, &r, 1, dst, &to) == kS_OK);
    auto* d = detail::guest_ptr<uint32_t>(dst->Data);
    CHECK(d[0] == (0xFF000000u | uint32_t(4 * 16 + 4)));
    CHECK(d[3 * 16 + 3] == (0xFF000000u | uint32_t(7 * 16 + 7)));
    REQUIRE(D3DDevice_CopyRects(src, nullptr, 0, dst, nullptr) == kS_OK);   // NULL: the whole surface
    CHECK(d[255] == s[255]);
    D3DResource_Release(src);
    D3DResource_Release(dst);
}

TEST_CASE("CopyRects skips a rectangle that does not fit either surface and writes nothing outside them") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* src = nullptr;
    D3DSurface* dst = nullptr;
    D3DDevice_CreateImageSurface(16, 16, 0x12, &src);
    D3DDevice_CreateImageSurface(16, 16, 0x12, &dst);
    std::memset(detail::guest_ptr<void>(src->Data), 0x55, 16 * 64);
    // The destination's rows are 64 bytes (16 pixels * 4), so the surface is exactly 16 * 64 bytes. A guard byte
    // pattern after it would be outside the allocation; instead check the destination stays untouched.
    D3DRECT past_right_edge{8, 0, 12, 4};   // fits the source...
    D3DPOINT to{14, 0};                     // ...but lands at x = 14..17 in a 16-wide destination
    REQUIRE(D3DDevice_CopyRects(src, &past_right_edge, 1, dst, &to) == kS_OK);
    const auto* d = detail::guest_ptr<uint32_t>(dst->Data);
    for (int i = 0; i < 16 * 16; ++i) CHECK(d[i] == 0);
    D3DRECT past_source{12, 12, 20, 20};    // does not fit the source
    REQUIRE(D3DDevice_CopyRects(src, &past_source, 1, dst, nullptr) == kS_OK);
    for (int i = 0; i < 16 * 16; ++i) CHECK(d[i] == 0);
    D3DRECT negative{-1, 0, 4, 4};
    REQUIRE(D3DDevice_CopyRects(src, &negative, 1, dst, nullptr) == kS_OK);
    for (int i = 0; i < 16 * 16; ++i) CHECK(d[i] == 0);
    D3DResource_Release(src);
    D3DResource_Release(dst);
}
