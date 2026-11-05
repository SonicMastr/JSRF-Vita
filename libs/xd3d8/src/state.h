#pragma once
// What the state setters record for M3b (spec M3a §4.3): the device's state block. Nothing reads it in M3a except tests.
#include <array>
#include <cstdint>
#include <cstring>
#include <map>

#include <xd3d8_back/back_state.h>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

// Host-only shader diagnostic, owned until DeleteVertexShader/forget_shaders.
// GPU-only270 records a missing lowering as a Vsh skip, never a CPU route.
const char* gpu_vertex_program_failure(DWORD handle);

// LightSlot: xd3d8_back/back_state.h.

struct StreamSlot {
    D3DVertexBuffer* buffer = nullptr;
    UINT stride = 0;
};

// The bindings: the part of the state block that decides what the setters write to guest memory the game can read (the
// shadow region and the resources' reference counts). With the front on its own core (spec M26-D4) the game thread
// keeps a copy of its own, the mirror, from which it makes those writes at the call; the state block's copy moves when
// the front runs the call.
struct Bindings {
    std::array<D3DBaseTexture*, 4> textures{};
    // device+0xC[Stage] in the original: the bound texture's Format & 0xF4, or -1 for none. SetTexture ORs its 0x4000
    // dirty bit only when this changes (0x0018DF10).
    std::array<DWORD, 4> texture_format_bits{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    std::array<StreamSlot, 16> streams{};
    D3DIndexBuffer* indices = nullptr;
    DWORD pixel_shader = 0;                      // SetPixelShader's argument: a handle or 0
    // device+0x374 in the original: def[0x24] | def[0x20] of the last non-NULL pixel shader set. SetPixelShader(0) ORs
    // its 0x2000 dirty bit only while this is non-zero (0x00199C0E-0x00199C1F); the NULL path does not clear it.
    DWORD pixel_shader_flags = 0;
};

struct StateBlock : Bindings {
    std::array<D3DMATRIX, 10> transforms{};      // D3DTS_VIEW 0, PROJECTION 1, TEXTURE0-3 2-5, WORLD0-3 6-9
    D3DMATERIAL8 material{};
    std::map<DWORD, LightSlot> lights;
    D3DVIEWPORT8 viewport{};                     // as SetViewport stores it: clipped to the render target
    D3DGAMMARAMP gamma{};
    UINT base_vertex = 0;
    DWORD shader_constant_mode = 0;
    DWORD vertex_shader = 0;                     // SetVertexShader's argument: a handle (bit 0 set) or an FVF code
    // The vertex constants are the back's (BackState::vs_constants, spec M18-D4.1): only production reads them.
    float ps_constants[16][4] = {};
};

}  // namespace xd3d8::detail
