#pragma once
// Shader records behind the handles the game holds (spec M3a §4.3; notes §D). M3a only stores the programs; M3b
// translates them (umbrella spec §9.3).
#include <cstdint>
#include <vector>

#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct VertexShaderRecord {
    std::vector<DWORD> declaration;   // D3DVSD tokens up to and including D3DVSD_END (0xFFFFFFFF)
    std::vector<DWORD> microcode;     // the XVS program, header included
    DWORD usage = 0;
};

struct PixelShaderRecord {
    uint8_t definition[0xF0];         // D3DPIXELSHADERDEF, as CreatePixelShader copies it (0x00199B70)
};

// The record behind a handle; nullptr for an FVF code (bit 0 clear) or 0. A handle xd3d8 never issued is a guest bug.
VertexShaderRecord* vertex_shader(DWORD handle);
PixelShaderRecord* pixel_shader(DWORD handle);

// Frees every record still alive (tests: destroy_device). The game never tears its shaders down.
void forget_shaders();

}  // namespace xd3d8::detail
