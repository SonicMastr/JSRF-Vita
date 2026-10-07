// Direct3D_CreateDevice and the device's surfaces (spec M3a §4.3; notes §B, §1 rows 0x0018D620, 0x0018DA70).
#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include "d3d_fixture.h"
#include "guest_ptr.h"
#include "surfaces.h"

using namespace xd3d8;

TEST_CASE("CreateDevice and GetBackBuffer write guest addresses into the game's slots (spec M14-D3)") {
    D3dFixture f;
    D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
    // The slots are guest dwords. A host pointer written there would not fit on x64, where the test's guest memory is
    // above 4 GB; what the slots receive must be guest addresses of pool blocks.
    xmem::GuestAddr& device = f.block.object<xmem::GuestAddr>();
    REQUIRE(Direct3D_CreateDevice(0, 1, 0, 0x40, g(&p), gp(&device)) == kS_OK);
    CHECK(xkrnl::ExQueryPoolBlockSize(device) == 16);   // the device token
    CHECK(device == detail::device().token);
    xmem::GuestAddr& back = f.block.object<xmem::GuestAddr>();
    REQUIRE(D3DDevice_GetBackBuffer(0, 0, gp(&back)) == kS_OK);
    CHECK(back == detail::guest_address(detail::device().back[0]));
    CHECK(xkrnl::ExQueryPoolBlockSize(back) == sizeof(D3DSurface));   // 0x18, the Xbox header
    D3DResource_Release(xmem::GuestPtr<D3DResource>::at(back));
}

TEST_CASE("CreateDevice makes a front buffer, two back buffers and a depth surface of the requested formats") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    CHECK(count_log_lines_starting_with("d3d: CreateDevice 640x480, 2 back buffers, interval ONE") == 1);

    D3DSurface* back = nullptr;
    REQUIRE(D3DDevice_GetBackBuffer(0, 0, out(back)) == kS_OK);
    REQUIRE(back);
    CHECK(common_type(back->Common) == kCommonTypeSurface);
    CHECK(format_code(back->Format) == 0x11);
    CHECK(size_width(back->Size) == 640);
    CHECK(size_height(back->Size) == 480);
    CHECK(size_pitch(back->Size) == 1280);   // 640 * 2 bytes, already a multiple of 64
    CHECK(back->Data != 0);
    CHECK(common_refcount(back->Common) == 1);   // GetBackBuffer AddRefs

    D3DSurface* front = nullptr;
    D3DSurface* second = nullptr;
    REQUIRE(D3DDevice_GetBackBuffer(-1, 0, out(front)) == kS_OK);
    REQUIRE(D3DDevice_GetBackBuffer(1, 0, out(second)) == kS_OK);
    CHECK(front != back);
    CHECK(second != back);
    CHECK(second != front);

    D3DSurface* depth = nullptr;
    REQUIRE(D3DDevice_GetDepthStencilSurface(out(depth)) == kS_OK);
    CHECK(format_code(depth->Format) == 0x2E);
    CHECK(size_pitch(depth->Size) == 2560);

    // The bound targets hold one internal reference more than the device's own (SetRenderTarget drops it again).
    CHECK(common_internal_refs(back->Common) == 2);
    CHECK(common_internal_refs(depth->Common) == 2);
    CHECK(common_internal_refs(front->Common) == 1);
    CHECK(common_internal_refs(second->Common) == 1);
}

TEST_CASE("the game's GetBackBuffer + Release pattern never destroys the device's surfaces") {
    D3dFixture f;
    create_jsrf_device();
    // 0x00156D33-0x00156D4C: GetBackBuffer then Release at once, keeping the pointer without a reference.
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    const DWORD data = back->Data;
    CHECK(D3DResource_Release(resource(back)) == 0);
    CHECK(back->Data == data);   // still alive: the device holds an internal reference
    D3DSurface* again = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(again));
    CHECK(again == back);
    CHECK(common_refcount(again->Common) == 1);
}

TEST_CASE("D3DDevice_AddRef and Release count the device's references") {
    D3dFixture f;
    create_jsrf_device();
    CHECK(D3DDevice_AddRef() == 2);   // CreateDevice hands out the first reference
    CHECK(D3DDevice_Release() == 1);
    CHECK(D3DDevice_Release() == 0);
    CHECK(D3DDevice_Release() == 0);   // the game's teardown loop (0x00155020) stops at 0; it must not wrap
}

TEST_CASE("Reset with the same parameters succeeds; a different size is refused") {
    D3dFixture f;
    create_jsrf_device();
    D3DPRESENT_PARAMETERS same = jsrf_present_parameters();
    CHECK(D3DDevice_Reset(g(&same)) == kS_OK);
    D3DPRESENT_PARAMETERS bigger = jsrf_present_parameters();
    bigger.BackBufferWidth = 1280;
    CHECK(D3DDevice_Reset(g(&bigger)) == kInvalidCall);
}

TEST_CASE("D3DResource_Release destroys a created surface at its last reference") {
    D3dFixture f;
    D3DSurface* s = detail::create_linear_surface(16, 16, 0x12, 0);   // LIN_A8R8G8B8, no internal reference
    s->Common += 1;   // one reference, as a Create* function hands out
    void* data = detail::guest_ptr<void>(s->Data);
    CHECK(xkrnl::MmQueryAllocationSize(xmem::guest(data)) > 0);
    CHECK(D3DResource_Release(resource(s)) == 0);
    // Destroyed: its contiguous memory went back to the kernel, which no longer knows the address.
    CHECK(xkrnl::MmQueryAllocationSize(xmem::guest(data)) == 0);
}
