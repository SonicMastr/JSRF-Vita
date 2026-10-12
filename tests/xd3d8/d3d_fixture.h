#pragma once
// A kernel with its service threads running (timers and DPCs drive the vblank source), xd3d8 wired to a frame queue
// the test owns, and the device destroyed at the end so every test case starts without one.
#include <rhi/rhi.h>
#include <xplat/xplat.h>
#include <xd3d8/xd3d8.h>

#include <cstddef>
#include <cstring>
#include <type_traits>
#include <vector>

#include "../xkrnl/kernel_fixture.h"
#include "device.h"

// Fake XDK default-state tables for 0x0019A170-0x0019A724 (spec M3b-D7; facts §5), written from named values: the
// identity matrix (0x0019A170), the texture-stage byte table (0x0019A5A0) and, in the render-state dword table
// (0x0019A5C0, state s at + (s - 57) * 4), D3D's defaults for the states xd3d8 reads. Every other state is 0; the two
// entries the loop skips hold the 0xDEADBEEF placeholders, as in the XBE.
inline std::vector<uint8_t> default_tables() {
    using xd3d8::kD3DTablesBase;
    std::vector<uint8_t> t(xd3d8::kD3DTablesEnd - kD3DTablesBase, 0);
    auto put = [&t](uint32_t address, uint32_t value) { std::memcpy(&t[address - kD3DTablesBase], &value, 4); };
    const float one = 1.0f;
    uint32_t one_bits;
    std::memcpy(&one_bits, &one, 4);
    for (uint32_t i = 0; i < 4; ++i) put(0x0019A170 + i * 5 * 4, one_bits);   // m[i][i] = 1
    // ADDRESSU/V/W WRAP, MAG/MIN POINT, MIP NONE, LODBIAS 0, MAXMIP 0, MAXANISO 1, ..., COLOROP DISABLE, COLORARG0
    // CURRENT, COLORARG1 TEXTURE, COLORARG2 CURRENT, ALPHAOP DISABLE, ALPHAARG0 CURRENT, ALPHAARG1 TEXTURE,
    // ALPHAARG2 CURRENT, RESULTARG CURRENT, then zeros (facts §5 byte table).
    const uint8_t stage_bytes[32] = {1, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 2, 1, 1, 1, 2, 1, 1};
    std::memcpy(&t[0x0019A5A0 - kD3DTablesBase], stage_bytes, sizeof stage_bytes);
    auto state = [&put](uint32_t s, uint32_t value) { put(0x0019A5C0 + (s - 57) * 4, value); };
    state(57, 0x203);          // ZFUNC LEQUAL
    state(58, 0x207);          // ALPHAFUNC ALWAYS
    state(62, 1);              // SRCBLEND ONE (DESTBLEND 63 stays ZERO)
    state(64, 1);              // ZWRITEENABLE
    state(66, 0x1D01);         // SHADEMODE SMOOTH (facts §5)
    state(67, 0x01010101);     // COLORWRITEENABLE: A, R, G, B
    state(68, 0x1E00);         // STENCILZFAIL KEEP
    state(69, 0x1E00);         // STENCILPASS KEEP
    state(70, 0x207);          // STENCILFUNC ALWAYS
    state(72, 0xFFFFFFFF);     // STENCILMASK
    state(73, 0xFFFFFFFF);     // STENCILWRITEMASK
    state(74, 0x8006);         // BLENDOP ADD
    state(92, 1);              // LIGHTING
    state(116, 0xDEADBEEF);    // SWAPFILTER placeholder (skipped)
    state(120, 0x1B02);        // FILLMODE SOLID
    state(121, 0x1B02);        // BACKFILLMODE SOLID
    state(124, 2);             // ZENABLE USEW, overwritten by the auto-depth rule
    state(126, 0x1E00);        // STENCILFAIL KEEP
    state(127, 0x900);         // FRONTFACE CW
    state(128, 0x901);         // CULLMODE CCW
    state(129, 0xFFFFFFFF);    // TEXTUREFACTOR
    state(133, 1);             // MULTISAMPLEANTIALIAS
    state(134, 0xFFFFFFFF);    // MULTISAMPLEMASK
    state(135, 0xDEADBEEF);    // MULTISAMPLEMODE placeholder (skipped)
    return t;
}

struct D3dFixture : KernelFixture {
    rhi::FrameQueue frames{2};
    // Stands in for the XBE's D3D data at 0x0019DCE0-0x0019E340 (spec M3a-D5).
    std::vector<uint8_t> d3d_globals = std::vector<uint8_t>(xd3d8::kD3DGlobalsEnd - xd3d8::kD3DGlobalsBase, 0);
    // Stands in for the default-state tables (spec M3b-D7). A test may change entries before creating the device.
    std::vector<uint8_t> d3d_tables = default_tables();

    explicit D3dFixture(xkrnl::HostHooks hooks = {}) : KernelFixture(hooks) {
        // The same precise-timer request the host makes at startup: the unit-test binary has created hidden windows by
        // now, and without it timed waits wake on the 15.6 ms tick (docs/superpowers/notes/2026-10-02-m3a-surface.md).
        xplat_request_precise_timers();
        kernel->start_services();
        xd3d8::set_services(xd3d8::Services{&frames, d3d_globals.data(), d3d_tables.data()});
    }
    // The shadow dword at guest address `address`, as the game would read it.
    uint32_t shadow(uint32_t address) const {
        uint32_t v;
        std::memcpy(&v, &d3d_globals[address - xd3d8::kD3DGlobalsBase], 4);
        return v;
    }
    // Writes D3D_g_RenderState[state] the way the game mirrors a simple render state itself (notes §2.1).
    void set_render_state(uint32_t state, uint32_t value) {
        std::memcpy(&d3d_globals[0x0019E0E0 + state * 4 - xd3d8::kD3DGlobalsBase], &value, 4);
    }
    // Writes D3D_g_DeferredTextureState[stage * 32 + t], as the game's inlined SetTextureStageState does.
    void set_stage_state(uint32_t stage, uint32_t t, uint32_t value) {
        std::memcpy(&d3d_globals[0x0019DEE0 + stage * 0x80 + t * 4 - xd3d8::kD3DGlobalsBase], &value, 4);
    }
    // Zeroes the dirty word 0x0019DED8, for tests that check which bits one call ORs in.
    void clear_dirty() { std::memset(&d3d_globals[0x0019DED8 - xd3d8::kD3DGlobalsBase], 0, 4); }
    ~D3dFixture() {
        // Before the kernel goes: the device's vblank timer lives in the kernel's timer queue.
        xd3d8::detail::destroy_device();
        xd3d8::set_services(xd3d8::Services{});
    }
};

// ---- Guest memory for the entry points (spec M14-D3): they take guest addresses, and the tests run at a non-zero base.

// An object xd3d8 keeps in guest memory (a header from the pool, the bytes of a lock) as the GuestPtr an entry point
// takes. A test's own local goes through g() instead, which copies it into guest memory for the call.
template <typename T>
xmem::GuestPtr<T> gp(T* p) {
    return xmem::GuestPtr<T>::from(p);
}

// Any resource header (texture, surface, buffer) as the D3DResource that D3DResource_Release and Register take.
template <typename T>
xmem::GuestPtr<xd3d8::D3DResource> resource(T* header) {
    return xmem::GuestPtr<xd3d8::D3DResource>::at(header ? xmem::guest(header) : 0);
}

// A T** out-parameter: out(p) passes a guest slot, and when the call's full expression ends p is the host pointer of
// the guest address the function wrote there (nullptr for 0).
template <typename T>
class OutPtr {
  public:
    explicit OutPtr(T*& target)
        : target_(target), slot_(&test_support::GuestBlock::current()->object<xmem::GuestAddr>()) {}
    ~OutPtr() { target_ = *slot_ ? xmem::host<T>(*slot_) : nullptr; }
    OutPtr(const OutPtr&) = delete;
    OutPtr& operator=(const OutPtr&) = delete;
    operator xmem::GuestPtr<xmem::GuestAddr>() const { return xmem::GuestPtr<xmem::GuestAddr>::from(slot_); }

  private:
    T*& target_;
    xmem::GuestAddr* slot_;
};
template <typename T>
OutPtr<T> out(T*& target) {
    return OutPtr<T>(target);
}

// The bytes of a test's object (an array of vertices, indices, constants, a shader definition) copied into guest
// memory for one call, as a pointer to E: g_as<BYTE>(vertices), g_as<float>(constants).
template <typename E, typename T>
test_support::GuestCopy<const E> g_as(const T& object) {
    static_assert(!std::is_pointer_v<T>, "pass the array or object itself, not a pointer to it");
    static_assert(sizeof(T) % sizeof(E) == 0, "the object is a whole number of E");
    constexpr size_t kBytes = sizeof(T);   // named first: GCC reads sizeof(array) / sizeof(E) as a miscount
    return test_support::GuestCopy<const E>(reinterpret_cast<const E*>(&object), kBytes / sizeof(E));
}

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
    xmem::GuestAddr device = 0;   // the device token's guest address
    REQUIRE(xd3d8::Direct3D_CreateDevice(0, 1, 0, 0x40, g(&p), g(&device)) == xd3d8::kS_OK);
    REQUIRE(device != 0);
}
