#pragma once
// The NV2A register combiners: the CPU reference of spec M5 (M5-D2, M5-D7; umbrella §10, row "Shader translator").
// rhi's GPU pixel program implements the same rules (libs/rhi/src/sdlgpu/shaders/fixed.ps.hlsl) and is tested against
// this one. The exact rules, with their sources, are in spec M5 §2.1; the comments below cite them by name.
#include <cstdint>
#include <functional>

namespace xshader::combiner {

struct Vec4 {
    float r = 0, g = 0, b = 0, a = 0;
};

// A D3DCOLOR (bytes B, G, R, A in memory: 0xAARRGGBB) as a colour in [0, 1].
Vec4 from_d3dcolor(uint32_t argb);

// Register numbers of an input byte's low nibble (XDK PS_REGISTER_*).
enum Register : uint32_t {
    kZero = 0x0, kC0 = 0x1, kC1 = 0x2, kFog = 0x3, kV0 = 0x4, kV1 = 0x5,
    kT0 = 0x8, kT1 = 0x9, kT2 = 0xA, kT3 = 0xB, kR0 = 0xC, kR1 = 0xD, kV1R0Sum = 0xE, kEFProd = 0xF,
};

// Texture modes, 5 bits per stage in PSTEXTUREMODES (XDK PS_TEXTUREMODES_*).
enum TextureMode : uint32_t {
    kModeNone = 0x00, kModeProject2D = 0x01, kModeProject3D = 0x02, kModeCubeMap = 0x03, kModePassThru = 0x04,
    kModeClipPlane = 0x05, kModeBumpEnvMap = 0x06, kModeBumpEnvMapLum = 0x07,
};
uint32_t texture_mode(uint32_t texture_modes, int stage);

// The configuration of one draw's combiners. The words are D3DPIXELSHADERDEF's, as D3D_g_RenderState[0..56] holds
// them (spec M5-D3); the constants are already colours.
struct Config {
    uint32_t stage_count = 0;          // PSCombinerCount & 0xFF (0..8)
    bool mux_msb = false;              // PS_COMBINERCOUNT_MUX_MSB: mux on R0.a >= 0.5 instead of R0.a's bit 0
    bool unique_c0 = false;            // PS_COMBINERCOUNT_UNIQUE_C0: stage n reads c0[n] (otherwise c0[0])
    bool unique_c1 = false;
    uint32_t rgb_inputs[8] = {};       // A, B, C, D bytes, A in bits 24-31
    uint32_t rgb_outputs[8] = {};
    uint32_t alpha_inputs[8] = {};
    uint32_t alpha_outputs[8] = {};
    Vec4 c0[8], c1[8];
    uint32_t final_abcd = 0;           // PSFinalCombinerInputsABCD
    uint32_t final_efg = 0;            // PSFinalCombinerInputsEFG; its low byte holds the final-combiner flags
    Vec4 final_c0, final_c1;
    uint32_t texture_modes = 0;        // PSTEXTUREMODES (render state 117)
    uint32_t input_texture = 0;        // PSInputTexture (word 56): stage 2's input in bits 16-19, stage 3's in 20-23
    // Stage n's BUMPENVMAT00, 01, 10, 11 in that order; xd3d8 reads them from stage-state slots 22, 23, 25, 24.
    float bump[4][4] = {};
    // Spec M5-D4: what the final combiner does when final_abcd and final_efg are both zero.
    bool specular_enable = false;      // SPECULARENABLE (render state 93): add V1
    Vec4 fog_color;                    // FOGCOLOR (render state 119): the FOG register's colour; its alpha reads 1
};

// The 57 render-state dwords (D3DPIXELSHADERDEF's first 0x39 dwords: spec M5-D3) and PSTEXTUREMODES into a Config.
// bump, specular_enable and fog_color stay at their defaults; the caller sets them.
Config from_definition_words(const uint32_t words[57], uint32_t texture_modes);

// One pixel's inputs: the four texture stages' values (as stage_values gives them) and the two vertex colours.
struct Inputs {
    Vec4 t[4];
    Vec4 v0, v1;
};

// The first register a config uses that this emulation (and the hardware) cannot honour: an input naming the reserved
// registers 6 or 7, which read as 0, or a stage output writing C0, C1, FOG, V1R0_SUM or EF_PROD, which are read-only
// (the write is dropped). Only the stages that run and, when present, the final combiner are checked. 0 when there is
// none; the game's 11 programs have none (spec M5 §1 census).
uint32_t invalid_register(const Config& config);

// Runs the general combiners and the final combiner (or the fixed-function default, M5-D4). The result is clamped to
// [0, 1], as the colour buffer stores it.
Vec4 run(const Config& config, const Inputs& inputs);

// ---- Texture stages (spec M5 §2.1 "Texture modes"; rhi's run_combiners does the same) ----

// Samples stage n's texture at (u, v), with the stage's own filter and address modes.
using Sampler = std::function<Vec4(int stage, float u, float v)>;

// The four stage values a pixel's combiners read (Inputs::t), from each stage's interpolated coordinates `uv`
// (oT0-oT3, w included) and the config's texture modes, PSInputTexture and bump matrices:
// - NONE, and every mode this emulation does not implement (CUBEMAP, CLIPPLANE, the dot-product modes): (0,0,0,1);
// - PROJECT2D and PROJECT3D: the texel at (u/w, v/w), w = 0 counting as 1 (PROJECT3D is sampled in 2D: spec §2.2);
// - PASSTHRU: the coordinates themselves, saturated;
// - BUMPENVMAP on stage 1, 2 or 3: the texel at (u, v) plus bump_offset(the input stage's value, the stage's matrix),
//   not divided by w. The input stage is stage 0 for stage 1, and PSInputTexture's field for stages 2 and 3. Stage 0
//   has no input stage, so BUMPENVMAP there samples as PROJECT2D.
void stage_values(const Config& config, const float uv[4][4], const Sampler& sample, Vec4 t[4]);

// BUMPENVMAP (spec M5 §2.1): the offset added to stage n's coordinates. `previous` is the input stage's texel; its
// blue and green bytes are read as signed (-1..1, xemu's sign3), and `matrix` is BUMPENVMAT00, 01, 10, 11.
void bump_offset(const Vec4& previous, const float matrix[4], float& du, float& dv);

}  // namespace xshader::combiner
