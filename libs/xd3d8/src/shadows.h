#pragma once
// The XDK's D3D shadow globals (spec M3a-D5). Game code reads and writes some of them directly (survey §2), so the
// replacements keep them exactly as the originals would. All access goes through here, which checks the region.
#include <cstdint>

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
    static bool in_region(DWORD address) { return address >= kD3DGlobalsBase && address + 4 <= kD3DGlobalsEnd; }
    DWORD read(DWORD address) const;
    void write(DWORD address, DWORD value);
    void or_dirty(DWORD bits) {
        if (bits) write(kDirtyFlags, read(kDirtyFlags) | bits);
    }

private:
    uint8_t* checked(DWORD address) const;
    uint8_t* base_ = nullptr;
};

Shadows& shadows();

}  // namespace xd3d8::detail
