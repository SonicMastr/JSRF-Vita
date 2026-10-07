#pragma once
// The GLES2 programs' uniform values for one draw (spec M13 §3, M15), from the same blocks the SDL GPU backend pushes
// (program_uniforms.h, rhi::CombinerUniforms). GLSL ES 1.00 has no unsigned integers and no bit operations, and on the
// Vita its integers are emulated, so everything arrives as floats holding small integers, which floats hold exactly:
// the combiner words are split into their bytes and fields here, and the programs take the rest apart with floor()
// (shaders/combiners.frag.glsl). Pure functions, so tests check them without a GPU.
#include "program_uniforms.h"
#include "rhi/rhi.h"

namespace rhi::gles2 {

// shaders/fixed.vert.glsl's vertex_key0 and vertex_key1: VertexKeyUniforms' eight values in order.
struct VertexKeyInputs {
    float key0[4];   // vertex mode, lighting, stage 0's TexSource, stage 1's TexSource
    float key1[4];   // stage 0 uses its texture matrix, stage 1 does, diffuse is a D3DCOLOR, specular is
};
VertexKeyInputs vertex_key_inputs(const detail::VertexKeyUniforms& key);

// shaders/stages.frag.glsl's stage keys, and the alpha test both pixel programs end with (shaders/alpha_test.glsl).
struct StageInputs {
    float color[2][4];     // per stage: op, arg1, arg2, 0 (an inactive stage is all 0, Disable)
    float alpha[2][4];
    float alpha_test[4];   // the CompareFunc, ALPHAREF / 255, 0, 0
};
StageInputs stage_inputs(const detail::PixelKeyUniforms& key, const PixelUniforms& pixel);

// Each stage's sampler LOD bias, which GLES2 has no texture parameter for: the programs pass it to texture2D.
void lod_bias_inputs(const DrawCall& draw, float bias[4]);

// shaders/combiners.frag.glsl's unpacked D3DPIXELSHADERDEF (spec M5 §2.1).
struct CombinerInputs {
    float rgb_inputs[8][4];      // per stage, the input bytes A (bits 24-31), B, C, D (bits 0-7)
    float alpha_inputs[8][4];
    float rgb_outputs[8][4];     // CD destination (bits 0-3), AB destination (4-7), sum destination (8-11), flags (12-19)
    float alpha_outputs[8][4];
    float final_abcd[4];         // the bytes A, B, C, D
    float final_efg[4];          // the bytes E, F, G, then the flags byte (bits 0-7)
    float settings[4];           // stage count, MSB mux, unique C0, unique C1 (each flag 0 or 1)
    float extras[4];             // SPECULARENABLE, PSInputTexture's stage 2 input (flags bits 16-19), stage 3's (20-23),
                                 // 1 when the final combiner is defined (either final word non-zero, spec M5-D4)
    float texture_modes[4];      // per stage, PS_TEXTUREMODES
};
CombinerInputs combiner_inputs(const CombinerUniforms& combiner);

}  // namespace rhi::gles2
