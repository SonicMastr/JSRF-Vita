#pragma once
// What the state setters record for M3b (spec M3a §4.3): the device's state block. Nothing reads it in M3a except tests.
#include <array>
#include <cstdint>
#include <cstring>
#include <map>

#include "xd3d8/d3d_types.h"
#include <rhi/vertex_constants.h>

namespace xd3d8::detail {

// Host-only shader diagnostic, owned until DeleteVertexShader/forget_shaders.
// GPU-only270 records a missing lowering as a Vsh skip, never a CPU route.
const char* gpu_vertex_program_failure(DWORD handle);

struct LightSlot {
    D3DLIGHT8 light{};
    bool enabled = false;
};

struct StreamSlot {
    D3DVertexBuffer* buffer = nullptr;
    UINT stride = 0;
};

struct StateBlock {
    std::map<DWORD, DWORD> simple;               // SetRenderState_Simple: NV2A method -> value (notes §2.1)
    std::map<DWORD, DWORD> complex;              // complex setters: shadow address -> value
    std::array<D3DMATRIX, 10> transforms{};      // D3DTS_VIEW 0, PROJECTION 1, TEXTURE0-3 2-5, WORLD0-3 6-9
    D3DMATERIAL8 material{};
    std::map<DWORD, LightSlot> lights;
    D3DVIEWPORT8 viewport{};                     // as SetViewport stores it: clipped to the render target
    D3DGAMMARAMP gamma{};
    std::array<D3DBaseTexture*, 4> textures{};
    // device+0xC[Stage] in the original: the bound texture's Format & 0xF4, or -1 for none. SetTexture ORs its 0x4000
    // dirty bit only when this changes (0x0018DF10).
    std::array<DWORD, 4> texture_format_bits{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    std::array<StreamSlot, 16> streams{};
    D3DIndexBuffer* indices = nullptr;
    UINT base_vertex = 0;
    DWORD shader_constant_mode = 0;
    DWORD vertex_shader = 0;                     // SetVertexShader's argument: a handle (bit 0 set) or an FVF code
    DWORD pixel_shader = 0;                      // SetPixelShader's argument: a handle or 0
    // device+0x374 in the original: def[0x24] | def[0x20] of the last non-NULL pixel shader set. SetPixelShader(0) ORs
    // its 0x2000 dirty bit only while this is non-zero (0x00199C0E-0x00199C1F); the NULL path does not clear it.
    DWORD pixel_shader_flags = 0;
    rhi::VertexConstantRegisters vs_constants;  // c[-96..95] at Register+96; values and validity mutate together
    // M17-D6: counts the writes to vs_constants that changed a byte. Every write goes through write_vs_constants, so
    // two draws with equal generations have byte-equal constants. rhi::VertexDrawData copies it at creation.
    uint64_t vs_constant_generation = 0;
    float ps_constants[16][4] = {};

    // Writes `count` constant rows (16 bytes each) from `source` into rows first.., and bumps the generation only when
    // the rows already held different bytes: SetVertexShaderConstant repeats the same values every frame and
    // write_viewport_constants rewrites the viewport registers at every draw. False, with nothing changed, for a range
    // outside c[-96..95].
    bool write_vs_constants(size_t first, const void* source, size_t count) {
        if (first > 192 || count > 192 - first || (!source && count)) return false;
        if (count && std::memcmp(vs_constants[first], source, count * 16) != 0) ++vs_constant_generation;
        return vs_constants.write(first, source, count);
    }
};

}  // namespace xd3d8::detail
