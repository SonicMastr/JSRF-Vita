#pragma once
// The device state draw production reads besides the D3D shadows (spec M18-D4.1 ownership table): the back's copy of the
// fields of the front's StateBlock that production reads, and the vertex constants, which only production reads. The
// setters keep it in call order: today directly (plan Task T2.2), through setter packets once the back runs from them
// (T2.4). The front's StateBlock still answers the Get* calls.
#include <rhi/vertex_constants.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory_resource>

#include "xd3d8_back/d3d_layouts.h"

namespace xd3d8::detail {

struct LightSlot {
    D3DLIGHT8 light{};
    bool enabled = false;
};

struct BackState {
    // The light map's nodes come from `memory`: the back's private block in BackRecorder (spec M18-D4.6), the heap in a
    // test's own BackState.
    explicit BackState(std::pmr::memory_resource* memory = std::pmr::get_default_resource()) : lights(memory) {}

    std::array<D3DMATRIX, 10> transforms{};      // D3DTS_VIEW 0, PROJECTION 1, TEXTURE0-3 2-5, WORLD0-3 6-9
    D3DMATERIAL8 material{};
    std::pmr::map<DWORD, LightSlot> lights;      // by index; fixed_function.cpp walks them in index order
    D3DVIEWPORT8 viewport{};                     // as SetViewport stores it: clipped to the render target
    DWORD multisample_type = kMultisampleNone;   // the device's D3DPRESENT_PARAMETERS::MultiSampleType
    rhi::VertexConstantRegisters vs_constants;   // c[-96..95] at Register+96; values and validity mutate together
    // M17-D6: counts the writes to vs_constants that changed a byte. Every write goes through write_vs_constants, so two
    // draws with equal generations have byte-equal constants. rhi::VertexDrawData copies it at creation.
    uint64_t vs_constant_generation = 0;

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
