#pragma once
// A kernel with its service threads running (timers and DPCs drive the vblank source), xd3d8 wired to a frame queue
// the test owns, and the device destroyed at the end so every test case starts without one.
#include <rhi/rhi.h>
#include <xplat/xplat.h>
#include <xd3d8/xd3d8.h>

#include <cstring>
#include <vector>

#include "../xkrnl/kernel_fixture.h"
#include "device.h"

struct D3dFixture : KernelFixture {
    rhi::FrameQueue frames{2};
    // Stands in for the XBE's D3D data at 0x0019DCE0-0x0019E340 (spec M3a-D5).
    std::vector<uint8_t> d3d_globals = std::vector<uint8_t>(xd3d8::kD3DGlobalsEnd - xd3d8::kD3DGlobalsBase, 0);

    explicit D3dFixture(xkrnl::HostHooks hooks = {}) : KernelFixture(hooks) {
        // The same precise-timer request the host makes at startup: the unit-test binary has created hidden windows by
        // now, and without it timed waits wake on the 15.6 ms tick (docs/superpowers/notes/2026-10-02-m3a-surface.md).
        xplat_request_precise_timers();
        kernel->start_services();
        xd3d8::set_services(xd3d8::Services{&frames, d3d_globals.data()});
    }
    // The shadow dword at guest address `address`, as the game would read it.
    uint32_t shadow(uint32_t address) const {
        uint32_t v;
        std::memcpy(&v, &d3d_globals[address - xd3d8::kD3DGlobalsBase], 4);
        return v;
    }
    ~D3dFixture() {
        // Before the kernel goes: the device's vblank timer lives in the kernel's timer queue.
        xd3d8::detail::destroy_device();
        xd3d8::set_services(xd3d8::Services{});
    }
};

// The present parameters JSRF builds in FUN_00156AB0 (notes §B), the boot configuration.
inline xd3d8::D3DPRESENT_PARAMETERS jsrf_present_parameters() {
    xd3d8::D3DPRESENT_PARAMETERS p{};
    p.BackBufferWidth = 640;
    p.BackBufferHeight = 480;
    p.BackBufferFormat = 0x11;              // D3DFMT_LIN_R5G6B5
    p.BackBufferCount = 2;
    p.MultiSampleType = 0x11;               // D3DMULTISAMPLE_NONE
    p.SwapEffect = 3;
    p.EnableAutoDepthStencil = 1;
    p.AutoDepthStencilFormat = 0x2E;        // D3DFMT_LIN_D24S8
    p.FullScreen_PresentationInterval = 1;  // D3DPRESENT_INTERVAL_ONE
    return p;
}

// Calls Direct3D_CreateDevice the way 0x00156D14 does: (0, HAL, focus window 0, 0x40, &params, &device).
inline void create_jsrf_device() {
    xd3d8::D3DPRESENT_PARAMETERS p = jsrf_present_parameters();
    void* device = nullptr;
    REQUIRE(xd3d8::Direct3D_CreateDevice(0, 1, 0, 0x40, &p, &device) == xd3d8::kS_OK);
    REQUIRE(device != nullptr);
}
