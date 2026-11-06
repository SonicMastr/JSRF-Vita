#include "device.h"

#include <xkrnl/functions.h>
#include <xkrnl/log.h>

#include <xplat/xplat.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>

#include "default_state.h"
#include "front_log.h"
#include "guest_ptr.h"
#include "shaders.h"
#include "surfaces.h"
#include "vertex_program.h"
#include "xd3d8/xd3d8.h"

namespace xd3d8 {
namespace detail {

Device g_device;
bool g_device_created = false;
uintptr_t g_front_stack_low = 0;
uintptr_t g_front_stack_high = 0;
// The front's xplat thread id, set at CreateDevice (on_front_thread). Atomic: stop_recorder reads it on the render
// thread while the front may be creating the device.
std::atomic<uint64_t> g_front_thread_id{0};
std::atomic<bool> g_front_known{false};
RecorderMode g_recorder_mode = RecorderMode::Inline;
size_t g_recorder_ring_bytes = 0;
RecorderThreadConfig g_recorder_thread;
CaptureCopy g_capture_copy = CaptureCopy::Plain;   // spec M18-D4.10: plain beat the NEON copy on the devkit
std::atomic<uint64_t> g_foreign_entries{0};
std::atomic<uint64_t> g_joined_entries{0};
ForeignEntryHook g_foreign_entry_hook = nullptr;

namespace {

// Drops the references D3D holds on bound textures, streams and indices (SetTexture, SetStreamSource, SetIndices), so
// a resource the game already released is freed with the device. Touches no shadow: this is teardown, not a setter.
void release_bound_resources(Device& d) {
    for (D3DBaseTexture*& texture : d.state.textures) {
        if (texture) drop_internal_ref(reinterpret_cast<D3DResource*>(texture));
        texture = nullptr;
    }
    for (StreamSlot& stream : d.state.streams) {
        if (stream.buffer) drop_internal_ref(stream.buffer);
        stream.buffer = nullptr;
    }
    if (d.state.indices) drop_internal_ref(d.state.indices);
    d.state.indices = nullptr;
}

}  // namespace

bool on_front_thread() {
    return g_front_known.load(std::memory_order_acquire) &&
           g_front_thread_id.load(std::memory_order_relaxed) == xplat_thread_current_id();
}

}  // namespace detail

FrontOwner take_front() {
    FrontOwner previous;
    previous.stack_low = detail::g_front_stack_low;
    previous.stack_high = detail::g_front_stack_high;
    previous.thread_id = detail::g_front_thread_id.load(std::memory_order_relaxed);
    previous.known = detail::g_front_known.load(std::memory_order_acquire);
    uintptr_t low = 0, high = 0;
    if (xplat_thread_host_stack_range(&low, &high)) {
        detail::g_front_stack_low = low;
        detail::g_front_stack_high = high;
    }
    detail::front_owner_changes(previous.thread_id, xplat_thread_current_id());   // spec M27-D4
    detail::g_front_thread_id.store(xplat_thread_current_id(), std::memory_order_relaxed);
    return previous;
}

FrontOwner this_thread_as_front() {
    FrontOwner self;
    self.known = xplat_thread_host_stack_range(&self.stack_low, &self.stack_high) != 0;
    self.thread_id = xplat_thread_current_id();
    return self;
}

void set_foreign_entry_hook(ForeignEntryHook hook) {
    detail::g_foreign_entry_hook = hook;
}

uint64_t joined_entries() {
    return detail::g_joined_entries.load(std::memory_order_relaxed);
}

void restore_front(const FrontOwner& owner) {
    detail::front_owner_changes(detail::g_front_thread_id.load(std::memory_order_relaxed), owner.thread_id);   // M27-D4
    detail::g_front_stack_low = owner.stack_low;
    detail::g_front_stack_high = owner.stack_high;
    detail::g_front_thread_id.store(owner.thread_id, std::memory_order_relaxed);
    detail::g_front_known.store(owner.known, std::memory_order_release);
}

namespace detail {

void note_foreign_entry() {
    // Spec M26: the front thread of --d3d-front thread runs the log's calls, the front's own work, while the game thread
    // stays the owner the fast check compares with.
    if (g_front_log_stack_high != 0 && on_front_log_thread()) return;
    if (g_foreign_entry_hook && g_foreign_entry_hook()) {
        g_joined_entries.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    if (g_foreign_entries.fetch_add(1, std::memory_order_relaxed) == 0)
        xkrnl::warn_once("xd3d8 entry check", 0,
                         "a D3D call from a thread other than the one that created the device (spec M18-D4.1); counted");
}

void device_missing() {
    std::fprintf(stderr, "xd3d8: a D3D device function was called before Direct3D_CreateDevice\n");
    std::abort();
}

void destroy_device() {
    stop_front_log();   // spec M26: the front thread runs what is logged, then stops
    if (g_device_created) {
        g_device.vblank.stop();
        release_bound_resources(g_device);
        for (D3DSurface* s : {g_device.front, g_device.back[0], g_device.back[1], g_device.depth}) {
            if (s) destroy_resource(reinterpret_cast<D3DResource*>(s));
        }
        if (g_device.token) xkrnl::ExFreePool(g_device.token);
        // Spec M18-D4.4: every packet still pending (deferred mode), the destroys just sent included, runs before the
        // shader states it may name are freed and before the ring goes with the device.
        g_device.recorder.drain();
    }
    forget_shaders();   // shader records live in the kernel pool, which the next test's kernel replaces
    g_front_stack_low = g_front_stack_high = 0;
    g_front_known.store(false, std::memory_order_release);
    if (!g_device_created) return;
    // Reconstructed in place: VblankSource holds atomics (and pointers to its pool records), so Device cannot be
    // assigned.
    g_device.~Device();
    new (&g_device) Device();
    g_device_created = false;
}

// CreateDevice needs the global before it is "created"; this is the one place that touches it directly.
Device& device_storage() {
    return g_device;
}
void mark_device_created() {
    g_device_created = true;
}

}  // namespace detail

using detail::Device;

void set_recorder_mode(RecorderMode mode, size_t ring_bytes) {
    detail::g_recorder_mode = mode;
    detail::g_recorder_ring_bytes = ring_bytes;
}

void set_recorder_thread(const RecorderThreadConfig& config) {
    detail::g_recorder_thread = config;
}

void set_capture_copy(CaptureCopy copy) {
    detail::g_capture_copy = copy;
}

uint64_t foreign_entries() {
    return detail::g_foreign_entries.load(std::memory_order_relaxed);
}

HRESULT XBOXAPI Direct3D_CreateDevice(UINT, DWORD, DWORD, DWORD, GuestPtr<D3DPRESENT_PARAMETERS> pParameters,
                                      GuestSlot ppDevice) {
    detail::check_front_entry();
    const D3DPRESENT_PARAMETERS* p = pParameters.get();
    if (!p || !ppDevice || p->BackBufferCount < 1 || p->BackBufferCount > 2) return kInvalidCall;
    if (detail::current_device()) {
        xkrnl::warn_once("Direct3D_CreateDevice", 0, "called twice; the existing device is returned");
        *ppDevice = detail::device().token;
        return kS_OK;
    }
    Device& d = detail::device_storage();   // not device(): it does not exist yet
    // Spec M18-D4.5: the recorder's mode, before the first packet; spec M18-D4.1: this is the front's thread.
    d.recorder.set_mode(detail::g_recorder_mode, detail::g_recorder_ring_bytes, detail::g_recorder_thread);
    d.recorder.set_capture_copy(detail::g_capture_copy);
    d.resident_buffers.set_enabled(detail::resident_vertices_enabled());   // spec M18-D4.11
    uintptr_t low = 0, high = 0;
    if (xplat_thread_host_stack_range(&low, &high)) {
        detail::g_front_stack_low = low;
        detail::g_front_stack_high = high;
    }
    detail::g_front_thread_id.store(xplat_thread_current_id(), std::memory_order_relaxed);
    detail::g_front_known.store(true, std::memory_order_release);
    d.params = *p;
    // What write_viewport_constants warns about, which production reads from the back's copy (spec M18-D4.1).
    detail::DeviceParamsPacket params;
    params.multisample_type = p->MultiSampleType;
    d.recorder.send(params);
    const UINT w = p->BackBufferWidth, h = p->BackBufferHeight;
    // Three colour surfaces: the front buffer and two back buffers (GetBackBuffer -1, 0 and 1, notes §1 row
    // 0x0018D620). Each carries one internal reference, so the game's GetBackBuffer + Release never frees it.
    d.front = detail::create_linear_surface(w, h, p->BackBufferFormat, kCommonInternalRefOne);
    d.back[0] = detail::create_linear_surface(w, h, p->BackBufferFormat, kCommonInternalRefOne);
    d.back[1] = detail::create_linear_surface(w, h, p->BackBufferFormat, kCommonInternalRefOne);
    if (p->EnableAutoDepthStencil)
        d.depth = detail::create_linear_surface(w, h, p->AutoDepthStencilFormat, kCommonInternalRefOne);
    d.render_target = d.back[0];
    d.depth_target = d.depth;
    // The bound targets hold one more internal reference than the device's own, which SetRenderTarget drops when it
    // binds something else (targets.cpp).
    detail::add_internal_ref(reinterpret_cast<D3DResource*>(d.render_target));
    if (d.depth_target) detail::add_internal_ref(reinterpret_cast<D3DResource*>(d.depth_target));
    d.token = xkrnl::ExAllocatePool(16);
    d.refcount = 1;
    // Spec M18-D4a item 1: the VertexDrawData pool's slots, reserved now, before the game loads its data.
    detail::vertex_draw_pool();
    detail::mark_device_created();
    detail::load_default_state(d);   // spec M3b-D7: what 0x001919C0 does inside the original CreateDevice
    d.vblank.start();
    xkrnl::log(xkrnl::LogLevel::Info, "d3d: CreateDevice %ux%u, %u back buffers, interval %s", w, h,
               p->BackBufferCount, p->FullScreen_PresentationInterval == kPresentIntervalOne ? "ONE" : "IMMEDIATE");
    *ppDevice = d.token;   // the token's guest address (spec M14-D3)
    detail::start_front_log();   // spec M26: deferred and thread mode log the calls from here on
    return kS_OK;
}

DWORD XBOXAPI D3DDevice_AddRef() {
    detail::check_front_entry();
    return ++detail::device().refcount;
}

DWORD XBOXAPI D3DDevice_Release() {
    detail::check_front_entry();
    // The Xbox device is never really destroyed while the game runs; the game's teardown loop (0x00155020) only needs
    // the count to reach 0 and stay there.
    Device& d = detail::device();
    if (d.refcount > 0) --d.refcount;
    return d.refcount;
}

HRESULT XBOXAPI D3DDevice_Reset(GuestPtr<D3DPRESENT_PARAMETERS> pParameters) {
    detail::check_front_entry();
    const D3DPRESENT_PARAMETERS* p = pParameters.get();
    // Plan ruling P6: only a reset that changes nothing is supported; the boot path never calls Reset.
    const D3DPRESENT_PARAMETERS& cur = detail::device().params;
    if (p && p->BackBufferWidth == cur.BackBufferWidth && p->BackBufferHeight == cur.BackBufferHeight &&
        p->BackBufferFormat == cur.BackBufferFormat && p->BackBufferCount == cur.BackBufferCount) {
        // What the original D3DDevice_Reset (0x0018D040) does besides re-creating the frame buffers: SetRenderTarget(
        // device+0x207C, device+0x2088), the back buffer and the auto depth surface (which also resets the viewport to
        // the whole target), then Clear(0, NULL, 3, 0, 1.0, 0), a Z + stencil clear. It does not run 0x001919C0 (its
        // only caller is Direct3D_CreateDevice's init, FUN_00192090), so render and stage state survive a Reset.
        Device& d = detail::device();
        D3DDevice_SetRenderTarget(detail::as_guest(d.back[0]), detail::as_guest(d.depth));
        D3DDevice_Clear(0, nullptr, kClearZBuffer | kClearStencil, 0, 1.0f, 0);
        return kS_OK;
    }
    xkrnl::warn_once("D3DDevice_Reset", p ? p->BackBufferWidth : 0, "a reset that changes the buffers is not supported");
    return kInvalidCall;
}

HRESULT XBOXAPI D3DDevice_GetBackBuffer(INT BackBuffer, DWORD, GuestSlot pp) {
    detail::check_front_entry();
    Device& d = detail::device();
    D3DSurface* s = BackBuffer == -1 ? d.front : BackBuffer == 0 ? d.back[0] : d.back[1];
    s->Common += 1;   // AddRef: the low 16 bits are the game's references (notes §C)
    *pp = detail::guest_address(s);
    return kS_OK;
}

HRESULT XBOXAPI D3DDevice_GetDepthStencilSurface(GuestSlot pp) {
    detail::check_front_entry();
    Device& d = detail::device();
    if (!d.depth_target) {
        *pp = 0;
        return kNotFound;
    }
    d.depth_target->Common += 1;
    *pp = detail::guest_address(d.depth_target);
    return kS_OK;
}

DWORD XBOXAPI D3DResource_Release(GuestPtr<D3DResource> resource) {
    detail::check_front_entry();
    D3DResource* r = resource.get();
    // D3DResource_Release (0x00192990): the last game reference releases a surface level's parent texture, and destroys
    // the resource unless D3D still holds internal references. One deviation: releasing at a count of 0 would borrow
    // into the type bits in the original; here it warns and changes nothing.
    const DWORD common = r->Common;
    if (common_refcount(common) == 0) {
        xkrnl::warn_once("D3DResource_Release", common, "released a resource with no references; ignored");
        return 0;
    }
    if (common_refcount(common) == 1) {
        if (common_type(common) == kCommonTypeSurface) {
            auto* surface = reinterpret_cast<D3DSurface*>(r);
            if (surface->Parent) D3DResource_Release(GuestPtr<D3DResource>::at(surface->Parent));
        }
        if ((r->Common & kCommonInternalRefMask) == 0) {
            if ((common & kCommonD3DCreated) != 0) {
                detail::destroy_resource(r);
                return 0;
            }
            // A header the game built itself (XGSet*Header + Register): the header and its memory stay the game's, so
            // nothing is freed, but the reference is still dropped. Without this the count would stay at 1 and a later
            // AddRef would resurrect a "released" resource.
            r->Common -= 1;
            return 0;
        }
    }
    r->Common -= 1;
    return common_refcount(r->Common);
}

}  // namespace xd3d8
