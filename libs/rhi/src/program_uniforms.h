#pragma once
// How a ProgramKey reaches the fixed GPU programs (spec M3b §4.4). The programs have no compile-time variants: they
// branch on these small integer blocks. The SDL GPU backend pushes them as uniform slot 1 of each program (slot 0 holds
// VertexUniforms or PixelUniforms); HLSL mirrors: cbuffer VertexKey in sdlgpu/shaders/fixed.vs.hlsl and cbuffer
// PixelKey in sdlgpu/shaders/fixed.ps.hlsl. The GLES2 backend sets the same values as float uniforms
// (gles2/program_inputs.h). Every value is the rhi enum's numeric value; program_uniforms.cpp pins them to the
// #defines in sdlgpu/shaders/fixed_common.hlsli and gles2/shaders/common.glsl.
#include <cstdint>

#include "rhi/rhi.h"

namespace rhi::detail {

struct VertexKeyUniforms {
    int32_t vertex_mode = 0;           // VertexMode
    int32_t lighting = 0;              // 1: light the vertex (FixedFunction only)
    int32_t tex_source[2] = {0, 0};    // TexSource of stage 0 and stage 1
    int32_t tex_matrix[2] = {0, 0};    // 1: multiply stage n's coordinates by VertexUniforms::tex_matrix[n]
    int32_t diffuse_bgra = 0;          // 1: the diffuse attribute is a D3DCOLOR (UByte4Norm: bytes B, G, R, A)
    int32_t specular_bgra = 0;         // 1: the specular attribute is
};
static_assert(sizeof(VertexKeyUniforms) == 32, "two int4 registers");

struct PixelKeyUniforms {
    int32_t stage_color[2][4] = {};    // per stage: op, arg1, arg2, unused. An inactive stage is all 0 (Disable)
    int32_t stage_alpha[2][4] = {};
    int32_t alpha_test[4] = {};        // CompareFunc, then 1 = the combiner path (spec M5-D1), then unused
};
static_assert(sizeof(PixelKeyUniforms) == 80, "five int4 registers");

VertexKeyUniforms vertex_key_uniforms(const ProgramKey& key, const VertexLayout& layout);
PixelKeyUniforms pixel_key_uniforms(const ProgramKey& key);

}  // namespace rhi::detail
