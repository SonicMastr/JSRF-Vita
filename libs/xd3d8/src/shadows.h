#pragma once
// The XDK's D3D shadow globals (spec M3a-D5). Game code reads and writes some of them directly (survey §2), so the
// replacements keep them exactly as the originals would. All access goes through here, which checks the region.
//
// The accessors are defined in this header so they inline (M16 plan, survey item 8): the draw snapshot reads dozens of
// slots per draw, and an out-of-line call per slot cost ~0.5 ms per frame on the Vita. Only the failure path is out of
// line.
#include <cstdint>
#include <cstring>

#include <xd3d8_back/render_state_ids.h>

#include "xd3d8/xd3d8.h"

namespace xd3d8::detail {

constexpr DWORD kDirtyFlags = 0x0019DED8;           // ORed by setters and by the game (survey §2)
constexpr DWORD kIndexDataShadow = 0x0019DED4;      // SetIndices: the index buffer's Data (0x0018E0A6)
constexpr DWORD kStreamShadow = 0x0019DCE8;         // D3D_g_Stream: 12 bytes per stream {Stride, ?, pVB} (0x001900D0)
constexpr DWORD kStreamStride = 12;
// kTextureStateBase, kTextureStageStride and kRenderStateBase: xd3d8_back/render_state_ids.h.

class Shadows {
public:
    // `base` is the host address of guest address kD3DGlobalsBase. Until attached, every access aborts.
    void attach(uint8_t* base) { base_ = base; }
    uint8_t* base() const { return base_; }
    // Spec M26-D4: called after every write while set (the game's view in --d3d-front deferred and thread mode, whose
    // writes become the front's store records); null otherwise.
    void set_on_write(void (*on_write)(DWORD address, DWORD size)) { on_write_ = on_write; }
    static bool in_region(DWORD address) { return in_region(address, 4); }
    // Whether `size` bytes from `address` lie inside kD3DGlobalsBase..kD3DGlobalsEnd. Written so that no sum can wrap
    // past 2^32 (an address near 0xFFFFFFFF must not look small).
    static bool in_region(DWORD address, DWORD size) {
        constexpr DWORD kRegionSize = kD3DGlobalsEnd - kD3DGlobalsBase;
        return address >= kD3DGlobalsBase && size <= kRegionSize && address - kD3DGlobalsBase <= kRegionSize - size;
    }
    DWORD read(DWORD address) const {
        DWORD v;
        std::memcpy(&v, checked(address, 4), 4);
        return v;
    }
    void write(DWORD address, DWORD value) {
        std::memcpy(checked(address, 4), &value, 4);
        if (on_write_) on_write_(address, 4);
    }
    void or_dirty(DWORD bits) {
        if (bits) write(kDirtyFlags, read(kDirtyFlags) | bits);
    }
    // `size` bytes from `address`, to read in place (the draw-state cache's key, draw_snapshot.h).
    const uint8_t* bytes(DWORD address, DWORD size) const { return checked(address, size); }

private:
    uint8_t* checked(DWORD address, DWORD size) const {
        if (!base_ || !in_region(address, size)) fail(address);
        return base_ + (address - kD3DGlobalsBase);
    }
    // Logs the bad access and aborts (shadows.cpp).
    [[noreturn]] static void fail(DWORD address);
    uint8_t* base_ = nullptr;
    void (*on_write_)(DWORD address, DWORD size) = nullptr;
};

// The views (shadows.cpp; reach them through shadows()). g_shadows is the game's: the region in the XBE image, which
// the game reads and writes itself. Spec M26-D4: with the front on its own core (--d3d-front deferred, thread) the front
// works on g_front_shadows, a host copy that the log's store records bring up to each call's point.
extern Shadows g_shadows;
extern Shadows g_front_shadows;
// The view of a thread other than thread mode's front thread: &g_shadows, except while the game thread runs the log in
// deferred mode, when it is &g_front_shadows.
extern Shadows* g_game_thread_view;
// Thread mode: the front thread's host stack, [low, high); 0, 0 in the other modes.
extern uintptr_t g_front_log_stack_low;
extern uintptr_t g_front_log_stack_high;

// Whether the calling thread is the front thread of --d3d-front thread: the address of a local inside its host stack,
// as check_front_entry tells the front (two compares, no thread-local storage).
inline bool on_front_log_thread() {
    const char probe = 0;
    const uintptr_t here = reinterpret_cast<uintptr_t>(&probe);
    return here >= g_front_log_stack_low && here < g_front_log_stack_high;
}

// The calling thread's view: the front's copy on thread mode's front thread, else the game thread's view.
inline Shadows& shadows() {
    if (g_front_log_stack_high != 0 && on_front_log_thread()) return g_front_shadows;
    return *g_game_thread_view;
}

}  // namespace xd3d8::detail
