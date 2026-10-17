#pragma once
// The XDK's D3D shadow globals (spec M3a-D5). Game code reads and writes some of them directly (survey §2), so the
// replacements keep them exactly as the originals would. All access goes through here, which checks the region.
//
// The accessors are defined in this header so they inline (M16 plan, survey item 8): the draw snapshot reads dozens of
// slots per draw, and an out-of-line call per slot cost ~0.5 ms per frame on the Vita. Only the failure path is out of
// line.
#include <cstdint>
#include <cstring>

#include "xd3d8/xd3d8.h"

namespace xd3d8::detail {

constexpr DWORD kDirtyFlags = 0x0019DED8;           // ORed by setters and by the game (survey §2)
constexpr DWORD kIndexDataShadow = 0x0019DED4;      // SetIndices: the index buffer's Data (0x0018E0A6)
constexpr DWORD kStreamShadow = 0x0019DCE8;         // D3D_g_Stream: 12 bytes per stream {Stride, ?, pVB} (0x001900D0)
constexpr DWORD kStreamStride = 12;
constexpr DWORD kTextureStateBase = 0x0019DEE0;     // D3D_g_DeferredTextureState: 0x80 bytes per stage
constexpr DWORD kTextureStageStride = 0x80;
constexpr DWORD kRenderStateBase = 0x0019E0E0;      // D3D_g_RenderState: index = (address - base) / 4

class Shadows {
public:
    // `base` is the host address of guest address kD3DGlobalsBase. Until attached, every access aborts.
    void attach(uint8_t* base) { base_ = base; }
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
    void write(DWORD address, DWORD value) { std::memcpy(checked(address, 4), &value, 4); }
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
};

extern Shadows g_shadows;   // shadows.cpp; reach it through shadows()
inline Shadows& shadows() { return g_shadows; }

}  // namespace xd3d8::detail
