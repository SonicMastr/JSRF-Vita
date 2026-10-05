#pragma once
// Shader records behind the handles the game holds (spec M3a §4.3; notes §D). A vertex shader's program is decoded and
// its declaration parsed at creation (spec M3b §4.5); pixel shaders are stored as the combiner definition.
#include <xshader/batch.h>
#include <xshader/xshader.h>

#include <cstdint>
#include <vector>

#include "declaration.h"
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct VertexShaderRecord {
    std::vector<DWORD> declaration;   // D3DVSD tokens up to and including D3DVSD_END (0xFFFFFFFF)
    std::vector<DWORD> microcode;     // the XVS program, header included
    DWORD usage = 0;
    // Decoded once, at CreateVertexShader (spec M3b §4.5 "Decoder"). decoded = false: draws skip with "vsh".
    xshader::Program program;
    bool decoded = false;
    // The same program prepared for the batch interpreter (xshader/batch.h; spec M3b §4.5 "Cost"), which draws run.
    // `program` stays for reference (tests compare against xshader::run).
    xshader::PreparedProgram prepared;
    // The declaration's stream-0 registers. inputs_ok = false: draws skip with "decl".
    ShaderInputs inputs;
    bool inputs_ok = false;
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
