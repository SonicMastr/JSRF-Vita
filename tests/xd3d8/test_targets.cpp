// Tiles, render targets and CopyRects (spec M3a §4.3; notes §E, §1 rows 0x0018D0F0, 0x0018D7C0).
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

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
        D3DDevice_GetTile(i, g(&t));
        CHECK(t.pMemory == 0);   // 0x0014F340 looks for a free slot this way
    }
    D3DTILE tile{0x84000001, 0x01230000, 0x12C000, 0xA00, 0x100, 0};
    D3DDevice_SetTile(3, g(&tile));
    D3DTILE back{};
    D3DDevice_GetTile(3, g(&back));
    CHECK(std::memcmp(&back, &tile, sizeof tile) == 0);   // pMemory is later freed with MmFreeContiguousMemory
    D3DDevice_SetTile(3, nullptr);   // 0x0014F4DE / 0x0014E5C6: NULL clears the slot
    D3DDevice_GetTile(3, g(&back));
    CHECK(back.pMemory == 0);
}

TEST_CASE("SetRenderTarget moves Clear's target, and holds a reference on the bound surfaces") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* image = nullptr;
    D3DDevice_CreateImageSurface(64, 64, 0x12, out(image));
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    const DWORD back_data = back->Data;
    REQUIRE(D3DDevice_SetRenderTarget(gp(image), nullptr) == kS_OK);
    CHECK(common_internal_refs(image->Common) == 1);
    // The back buffer lost its "bound as target" reference but keeps the device's own: still alive.
    CHECK(common_internal_refs(back->Common) == 1);
    CHECK(back->Data == back_data);
    CHECK(D3DResource_Release(resource(image)) == 0);   // the game's reference is gone, but the device still holds one
    CHECK(image->Data != 0);
    // A clear of a target that is not the back buffer goes to that target's pass (spec M8-D3), not the screen's.
    D3DDevice_Clear(0, nullptr, kClearTarget, 0xFFFFFFFF, 1.0f, 0);
    D3DDevice_Swap(0);
    rhi::FrameList frame;
    REQUIRE(f.frames.pop_wait(frame, 0));
    CHECK(frame.pass_target(0) != rhi::Target::Backbuffer);
    CHECK_FALSE(frame.pass_clear(0).color);
    REQUIRE(frame.clears().size() == 1);
    CHECK(frame.clears()[0].color);
    REQUIRE(D3DDevice_SetRenderTarget(gp(back), nullptr) == kS_OK);   // drops the image's last reference: destroyed
    D3DResource_Release(resource(back));
}

TEST_CASE("CopyRects copies between linear surfaces of the same format") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* src = nullptr;
    D3DSurface* dst = nullptr;
    D3DDevice_CreateImageSurface(16, 16, 0x12, out(src));
    D3DDevice_CreateImageSurface(16, 16, 0x12, out(dst));
    auto* s = detail::guest_ptr<uint32_t>(src->Data);
    for (int i = 0; i < 16 * 16; ++i) s[i] = 0xFF000000u | uint32_t(i);
    D3DRECT r{4, 4, 8, 8};
    D3DPOINT to{0, 0};
    REQUIRE(D3DDevice_CopyRects(gp(src), g(&r), 1, gp(dst), g(&to)) == kS_OK);
    auto* d = detail::guest_ptr<uint32_t>(dst->Data);
    CHECK(d[0] == (0xFF000000u | uint32_t(4 * 16 + 4)));
    CHECK(d[3 * 16 + 3] == (0xFF000000u | uint32_t(7 * 16 + 7)));
    REQUIRE(D3DDevice_CopyRects(gp(src), nullptr, 0, gp(dst), nullptr) == kS_OK);   // NULL: the whole surface
    CHECK(d[255] == s[255]);
    D3DResource_Release(resource(src));
    D3DResource_Release(resource(dst));
}

TEST_CASE("CopyRects skips a rectangle that does not fit either surface and writes nothing outside them") {
    D3dFixture f;
    create_jsrf_device();
    D3DSurface* src = nullptr;
    D3DSurface* dst = nullptr;
    D3DDevice_CreateImageSurface(16, 16, 0x12, out(src));
    D3DDevice_CreateImageSurface(16, 16, 0x12, out(dst));
    std::memset(detail::guest_ptr<void>(src->Data), 0x55, 16 * 64);
    // The destination's rows are 64 bytes (16 pixels * 4), so the surface is exactly 16 * 64 bytes. A guard byte
    // pattern after it would be outside the allocation; instead check the destination stays untouched.
    D3DRECT past_right_edge{8, 0, 12, 4};   // fits the source...
    D3DPOINT to{14, 0};                     // ...but lands at x = 14..17 in a 16-wide destination
    REQUIRE(D3DDevice_CopyRects(gp(src), g(&past_right_edge), 1, gp(dst), g(&to)) == kS_OK);
    const auto* d = detail::guest_ptr<uint32_t>(dst->Data);
    for (int i = 0; i < 16 * 16; ++i) CHECK(d[i] == 0);
    D3DRECT past_source{12, 12, 20, 20};    // does not fit the source
    REQUIRE(D3DDevice_CopyRects(gp(src), g(&past_source), 1, gp(dst), nullptr) == kS_OK);
    for (int i = 0; i < 16 * 16; ++i) CHECK(d[i] == 0);
    D3DRECT negative{-1, 0, 4, 4};
    REQUIRE(D3DDevice_CopyRects(gp(src), g(&negative), 1, gp(dst), nullptr) == kS_OK);
    for (int i = 0; i < 16 * 16; ++i) CHECK(d[i] == 0);
    D3DResource_Release(resource(src));
    D3DResource_Release(resource(dst));
}

TEST_CASE("a bound surface level keeps its parent texture alive until the target is unbound") {
    D3dFixture f;
    create_jsrf_device();
    // The game's render-texture path (0x0014D3A2 -> 0x0014D3CF -> 0x0014D3D9): GetSurfaceLevel, SetRenderTarget(level),
    // Release(level). FUN_00192910 adds the internal reference to Parent on the level's 0 -> 1 transition.
    D3DTexture* tex = nullptr;
    REQUIRE(D3DDevice_CreateTexture(32, 32, 1, 0, 0x12 /*LIN_A8R8G8B8*/, 0, out(tex)) == kS_OK);
    const DWORD tex_data = tex->Data;
    D3DSurface* level = nullptr;
    REQUIRE(D3DTexture_GetSurfaceLevel(gp(tex), 0, out(level)) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(gp(level), nullptr) == kS_OK);
    CHECK(common_internal_refs(level->Common) == 1);
    CHECK(common_internal_refs(tex->Common) == 1);   // propagated to the parent
    CHECK(D3DResource_Release(resource(level)) == 0);
    CHECK(D3DResource_Release(resource(tex)) == 0);            // the game lets go of both while the level is still bound
    CHECK(tex->Data == tex_data);                    // the texture is still alive: it is the render target's memory
    CHECK(common_internal_refs(tex->Common) == 1);
    CHECK(xkrnl::MmQueryAllocationSize(tex_data) > 0);
    // FUN_00192A10: on the level's 1 -> 0 transition the parent loses the reference and, with nothing left, is destroyed.
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    REQUIRE(D3DDevice_SetRenderTarget(gp(back), nullptr) == kS_OK);
    CHECK(xkrnl::MmQueryAllocationSize(tex_data) == 0);
    D3DResource_Release(resource(back));
}
