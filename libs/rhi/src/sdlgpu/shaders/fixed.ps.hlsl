// rhi's fixed pixel program (spec M3b §4.4, M3b-D3; spec M5-D1). Two paths, chosen per draw by a uniform:
//   stages:    up to two texture stages, each op(arg1, arg2) on colour and on alpha (fixed-function draws, M3b);
//   combiners: the NV2A register combiners of the draw's pixel shader, interpreted from CombinerUniforms (spec M5
//              §2.1; the CPU reference is libs/xshader/src/combiner.cpp, which this follows step by step).
// Then the alpha test. Every branch depends only on uniforms, so every pixel of a draw takes the same path.
#include "fixed_common.hlsli"

// Mirrors rhi::PixelUniforms.
cbuffer PixelUniforms : register(b0, space3) {
    float alpha_ref;          // ALPHAREF / 255
    float3 pixel_padding;
};

// Mirrors rhi::detail::PixelKeyUniforms.
cbuffer PixelKey : register(b1, space3) {
    int4 stage_color[2];      // per stage: x op, y arg1, z arg2
    int4 stage_alpha[2];      // the same for alpha
    int4 alpha_test;          // x the alpha function (CMP_ALWAYS = alpha test off), y 1 = the combiner path
};

// Mirrors rhi::CombinerUniforms: each uint4 holds four consecutive words of the C++ arrays.
cbuffer CombinerUniforms : register(b2, space3) {
    uint4 rgb_inputs[2];
    uint4 rgb_outputs[2];
    uint4 alpha_inputs[2];
    uint4 alpha_outputs[2];
    float4 c0[8];
    float4 c1[8];
    float4 final_c0;
    float4 final_c1;
    float4 fog_color;
    float4 bump[4];           // stage n's BUMPENVMAT00, 01, 10, 11
    uint4 final_words;        // x final ABCD, y final EFG, z stage count, w flags
    uint4 texture_modes;      // per stage, PS_TEXTUREMODES
};

// rhi::CombinerFlag, and PSInputTexture's stage 2 and 3 fields in the same bits as the XDK word (bits 16-23).
#define COMBINER_MUX_MSB 1u
#define COMBINER_UNIQUE_C0 2u
#define COMBINER_UNIQUE_C1 4u
#define COMBINER_SPECULAR 8u

// PS_TEXTUREMODES values the path implements (spec M5 §1 criterion 1); any other reads as NONE.
#define MODE_NONE 0u
#define MODE_PROJECT2D 1u
#define MODE_PROJECT3D 2u
#define MODE_PASSTHRU 4u
#define MODE_BUMPENVMAP 6u

// Stage n samples texture n with sampler n. A stage without a texture gets the backend's 1x1 opaque white texture.
Texture2D stage_texture0 : register(t0, space2);
Texture2D stage_texture1 : register(t1, space2);
Texture2D stage_texture2 : register(t2, space2);
Texture2D stage_texture3 : register(t3, space2);
SamplerState stage_sampler0 : register(s0, space2);
SamplerState stage_sampler1 : register(s1, space2);
SamplerState stage_sampler2 : register(s2, space2);
SamplerState stage_sampler3 : register(s3, space2);

// ---- The fixed-function stage path (M3b) ----

// Each helper ends in a single return: fxc reports early returns from inside an `if` as "use of potentially
// uninitialized variable" (X4000), which /WX makes an error.
float4 stage_argument(int argument, float4 texel, float4 current, float4 diffuse) {
    float4 value = diffuse;   // ARG_DIFFUSE
    if (argument == ARG_TEXTURE) value = texel;
    if (argument == ARG_CURRENT) value = current;
    return value;
}

// D3DTOP semantics (spec M3b §4.3; Xbox numbering in facts §7): MODULATE arg1*arg2, SELECTARG1 arg1, SELECTARG2 arg2,
// BLENDTEXTUREALPHA arg1*At + arg2*(1 - At), where At is the alpha of this stage's texture.
float4 stage_operation(int operation, float4 arg1, float4 arg2, float texel_alpha) {
    float4 result = lerp(arg2, arg1, texel_alpha);   // OP_BLEND_TEXTURE_ALPHA
    if (operation == OP_MODULATE) result = arg1 * arg2;
    if (operation == OP_SELECT_ARG1) result = arg1;
    if (operation == OP_SELECT_ARG2) result = arg2;
    return result;
}

// One stage. Colour and alpha have their own op and arguments; a disabled alpha op keeps CURRENT's alpha.
float4 run_stage(int4 color_key, int4 alpha_key, float4 texel, float4 current, float4 diffuse) {
    float4 color = stage_operation(color_key.x, stage_argument(color_key.y, texel, current, diffuse),
                                   stage_argument(color_key.z, texel, current, diffuse), texel.a);
    float alpha = current.a;
    if (alpha_key.x != OP_DISABLE) {
        alpha = stage_operation(alpha_key.x, stage_argument(alpha_key.y, texel, current, diffuse),
                                stage_argument(alpha_key.z, texel, current, diffuse), texel.a).a;
    }
    return float4(color.rgb, alpha);
}

// ---- The register-combiner path (spec M5 §2.1) ----

// The registers a combiner stage reads and writes. T0-T3, V0 and V1 start as the pixel's inputs and may be written
// as temporaries; R0 and R1 start at 0 (R0.a below).
struct Registers {
    float4 r0;
    float4 r1;
    float4 t0;
    float4 t1;
    float4 t2;
    float4 t3;
    float4 v0;
    float4 v1;
    float3 ef;                // final combiner only: E*F
    float3 v1r0;              // final combiner only: V1 + R0
};

uint word_of(uint4 group[2], uint index) {
    return group[index >> 2][index & 3u];
}

// A register by number (PS_REGISTER_*). `stage` 8 is the final combiner, which reads the final constants.
float4 read_register(Registers r, uint reg, uint stage) {
    uint flags = final_words.w;
    uint slot = min(stage, 7u);   // both sides of the ?: below are evaluated, so the index must stay in bounds for 8
    float4 value = float4(0.0, 0.0, 0.0, 0.0);   // ZERO, and the unused 6 and 7
    if (reg == 1u) value = stage == 8u ? final_c0 : ((flags & COMBINER_UNIQUE_C0) != 0u ? c0[slot] : c0[0]);
    if (reg == 2u) value = stage == 8u ? final_c1 : ((flags & COMBINER_UNIQUE_C1) != 0u ? c1[slot] : c1[0]);
    if (reg == 3u) value = float4(fog_color.rgb, 1.0);   // the fog factor: fog is never enabled (spec M5 §1)
    if (reg == 4u) value = r.v0;
    if (reg == 5u) value = r.v1;
    if (reg == 8u) value = r.t0;
    if (reg == 9u) value = r.t1;
    if (reg == 10u) value = r.t2;
    if (reg == 11u) value = r.t3;
    if (reg == 12u) value = r.r0;
    if (reg == 13u) value = r.r1;
    if (reg == 14u) value = float4(r.v1r0, 0.0);
    if (reg == 15u) value = float4(r.ef, 0.0);
    return value;
}

// The input mappings (PS_INPUTMAPPING_*, bits 5-7 of an input byte).
float3 map_input(float3 x, uint mapping) {
    float3 value = -x;                                                     // 0xE0 SIGNED_NEGATE
    if (mapping == 0x00u) value = max(x, 0.0);                             // UNSIGNED_IDENTITY
    if (mapping == 0x20u) value = 1.0 - saturate(x);                       // UNSIGNED_INVERT
    if (mapping == 0x40u) value = 2.0 * max(x, 0.0) - 1.0;                 // EXPAND_NORMAL
    if (mapping == 0x60u) value = -2.0 * max(x, 0.0) + 1.0;                // EXPAND_NEGATE
    if (mapping == 0x80u) value = max(x, 0.0) - 0.5;                       // HALFBIAS_NORMAL
    if (mapping == 0xA0u) value = -max(x, 0.0) + 0.5;                      // HALFBIAS_NEGATE
    if (mapping == 0xC0u) value = x;                                       // SIGNED_IDENTITY
    return value;
}

// The output mappings (PS_COMBINEROUTPUT_*, flags bits 3-5), then the [-1, 1] clamp every stage result gets.
float3 map_output(float3 x, uint mapping) {
    float3 value = x;                                                      // IDENTITY (and the undefined 0x28, 0x38)
    if (mapping == 0x08u) value = x - 0.5;                                 // BIAS
    if (mapping == 0x10u) value = x * 2.0;                                 // SHIFTLEFT_1
    if (mapping == 0x18u) value = (x - 0.5) * 2.0;                         // SHIFTLEFT_1_BIAS
    if (mapping == 0x20u) value = x * 4.0;                                 // SHIFTLEFT_2
    if (mapping == 0x30u) value = x / 2.0;                                 // SHIFTRIGHT_1
    return clamp(value, -1.0, 1.0);
}

// An input byte in the RGB half: the register's .rgb, or its alpha in all three channels.
float3 rgb_input(Registers r, uint byte, uint stage) {
    float4 value = read_register(r, byte & 0x0Fu, stage);
    float3 picked = (byte & 0x10u) != 0u ? value.aaa : value.rgb;
    return map_input(picked, byte & 0xE0u);
}

// An input byte in the alpha half: the register's alpha, or its blue (channel bit clear).
float alpha_input(Registers r, uint byte, uint stage) {
    float4 value = read_register(r, byte & 0x0Fu, stage);
    float picked = (byte & 0x10u) != 0u ? value.a : value.b;
    return map_input(float3(picked, picked, picked), byte & 0xE0u).x;
}

// R0.a's mux selector: its top bit, or its bit 0 as an 8-bit value, rounded to the nearest byte (xemu truncates; spec
// M5 §2.2).
bool mux_selects_cd(Registers r) {
    bool msb = (final_words.w & COMBINER_MUX_MSB) != 0u;
    uint byte = (uint)round(saturate(r.r0.a) * 255.0);
    return msb ? r.r0.a >= 0.5 : (byte & 1u) != 0u;
}

void write_rgb(inout Registers r, uint dest, float3 value, bool blue_to_alpha) {
    float alpha = value.b;
    if (dest == 4u) { r.v0.rgb = value; if (blue_to_alpha) r.v0.a = alpha; }
    if (dest == 5u) { r.v1.rgb = value; if (blue_to_alpha) r.v1.a = alpha; }
    if (dest == 8u) { r.t0.rgb = value; if (blue_to_alpha) r.t0.a = alpha; }
    if (dest == 9u) { r.t1.rgb = value; if (blue_to_alpha) r.t1.a = alpha; }
    if (dest == 10u) { r.t2.rgb = value; if (blue_to_alpha) r.t2.a = alpha; }
    if (dest == 11u) { r.t3.rgb = value; if (blue_to_alpha) r.t3.a = alpha; }
    if (dest == 12u) { r.r0.rgb = value; if (blue_to_alpha) r.r0.a = alpha; }
    if (dest == 13u) { r.r1.rgb = value; if (blue_to_alpha) r.r1.a = alpha; }
}

void write_alpha(inout Registers r, uint dest, float value) {
    if (dest == 4u) r.v0.a = value;
    if (dest == 5u) r.v1.a = value;
    if (dest == 8u) r.t0.a = value;
    if (dest == 9u) r.t1.a = value;
    if (dest == 10u) r.t2.a = value;
    if (dest == 11u) r.t3.a = value;
    if (dest == 12u) r.r0.a = value;
    if (dest == 13u) r.r1.a = value;
}

// One general stage: both halves read the registers as they were, then the writes land (RGB ab, cd, sum, then alpha
// ab, cd, sum: psh.c add_stage_code). The sum and the mux use the products before the output mapping.
void run_combiner_stage(inout Registers r, uint stage) {
    uint in_rgb = word_of(rgb_inputs, stage);
    uint out_rgb = word_of(rgb_outputs, stage);
    uint in_alpha = word_of(alpha_inputs, stage);
    uint out_alpha = word_of(alpha_outputs, stage);
    bool cd_selected = mux_selects_cd(r);

    float3 a = rgb_input(r, (in_rgb >> 24) & 0xFFu, stage);
    float3 b = rgb_input(r, (in_rgb >> 16) & 0xFFu, stage);
    float3 c = rgb_input(r, (in_rgb >> 8) & 0xFFu, stage);
    float3 d = rgb_input(r, in_rgb & 0xFFu, stage);
    uint flags = out_rgb >> 12;
    float3 ab = (flags & 0x02u) != 0u ? dot(a, b).xxx : a * b;
    float3 cd = (flags & 0x01u) != 0u ? dot(c, d).xxx : c * d;
    float3 sum = (flags & 0x04u) != 0u ? (cd_selected ? cd : ab) : ab + cd;
    float3 ab_out = map_output(ab, flags & 0x38u);
    float3 cd_out = map_output(cd, flags & 0x38u);
    float3 sum_out = map_output(sum, flags & 0x38u);

    float aa = alpha_input(r, (in_alpha >> 24) & 0xFFu, stage);
    float ab_alpha_b = alpha_input(r, (in_alpha >> 16) & 0xFFu, stage);
    float ac = alpha_input(r, (in_alpha >> 8) & 0xFFu, stage);
    float ad = alpha_input(r, in_alpha & 0xFFu, stage);
    uint alpha_flags = out_alpha >> 12;
    float alpha_ab = aa * ab_alpha_b;
    float alpha_cd = ac * ad;
    float alpha_sum = (alpha_flags & 0x04u) != 0u ? (cd_selected ? alpha_cd : alpha_ab) : alpha_ab + alpha_cd;
    float alpha_ab_out = map_output(alpha_ab.xxx, alpha_flags & 0x38u).x;
    float alpha_cd_out = map_output(alpha_cd.xxx, alpha_flags & 0x38u).x;
    float alpha_sum_out = map_output(alpha_sum.xxx, alpha_flags & 0x38u).x;

    write_rgb(r, (out_rgb >> 4) & 0x0Fu, ab_out, (flags & 0x80u) != 0u);
    write_rgb(r, out_rgb & 0x0Fu, cd_out, (flags & 0x40u) != 0u);
    write_rgb(r, (out_rgb >> 8) & 0x0Fu, sum_out, false);
    write_alpha(r, (out_alpha >> 4) & 0x0Fu, alpha_ab_out);
    write_alpha(r, out_alpha & 0x0Fu, alpha_cd_out);
    write_alpha(r, (out_alpha >> 8) & 0x0Fu, alpha_sum_out);
}

// The final combiner: rgb = D + lerp(C, B, A), alpha = G, with E*F and V1+R0 as extra inputs.
float4 final_combiner(Registers r) {
    uint abcd = final_words.x;
    uint efg = final_words.y;
    uint flags = efg & 0xFFu;
    float3 e = rgb_input(r, (efg >> 24) & 0xFFu, 8u);
    float3 f = rgb_input(r, (efg >> 16) & 0xFFu, 8u);
    r.ef = e * f;
    float3 v1 = (flags & 0x40u) != 0u ? 1.0 - r.v1.rgb : r.v1.rgb;   // COMPLEMENT_V1
    float3 r0 = (flags & 0x20u) != 0u ? 1.0 - r.r0.rgb : r.r0.rgb;   // COMPLEMENT_R0
    r.v1r0 = v1 + r0;
    if ((flags & 0x80u) != 0u) r.v1r0 = saturate(r.v1r0);            // CLAMP_SUM
    float3 a = rgb_input(r, (abcd >> 24) & 0xFFu, 8u);
    float3 b = rgb_input(r, (abcd >> 16) & 0xFFu, 8u);
    float3 c = rgb_input(r, (abcd >> 8) & 0xFFu, 8u);
    float3 d = rgb_input(r, abcd & 0xFFu, 8u);
    float g = alpha_input(r, (efg >> 8) & 0xFFu, 8u);
    return float4(d + lerp(c, b, a), g);
}

// Spec M5-D4: what the hardware's final combiner does when a definition leaves its own at zero.
float4 fixed_function_final(Registers r) {
    float4 value = r.r0;
    if ((final_words.w & COMBINER_SPECULAR) != 0u) value.rgb += r.v1.rgb;
    return value;   // fog is not drawn (spec M5-D4); xd3d8 warns once when FOGENABLE is set under a pixel shader
}

// xemu's sign3: a byte as a two's-complement value over 127.
float signed_byte(float x) {
    float byte = round(saturate(x) * 255.0);
    return byte >= 128.0 ? (byte - 256.0) / 127.0 : byte / 127.0;
}

// BUMPENVMAP: stage n's coordinates plus BUMPENVMAT(n) times the input texel's (blue, green) as signed bytes.
float2 bump_offset(float4 previous, float4 bump_matrix) {
    float s = signed_byte(previous.b);
    float t = signed_byte(previous.g);
    return float2(bump_matrix.x * s + bump_matrix.z * t, bump_matrix.y * s + bump_matrix.w * t);
}

// PROJECT2D (and PROJECT3D on our 2D textures): the coordinates divided by w.
float2 projected(float4 uv) {
    float w = uv.w == 0.0 ? 1.0 : uv.w;
    return uv.xy / w;
}

// A stage's value per its texture mode: the sampled texel, the coordinates themselves (PASSTHRU), or (0,0,0,1).
float4 stage_value(uint mode, float4 sampled, float4 uv) {
    float4 value = float4(0.0, 0.0, 0.0, 1.0);   // NONE, and modes this path does not implement
    if (mode == MODE_PROJECT2D || mode == MODE_PROJECT3D || mode == MODE_BUMPENVMAP) value = sampled;
    if (mode == MODE_PASSTHRU) value = saturate(uv);
    return value;
}

// Screen-space derivatives of each stage's sampling coordinates, taken in main() outside any branch: the paths sample
// with SampleGrad, which needs no implicit derivatives and so may sit inside the branch that picks the path.
struct Gradients {
    float2 dx[4];             // the combiner path's (projected) coordinates
    float2 dy[4];
    float2 plain_dx[2];       // the fixed-function path's (uv.xy, not projected)
    float2 plain_dy[2];
};

float4 run_combiners(Interpolants input, Gradients g) {
    // A BUMPENVMAP stage's coordinates depend on the stage its PSInputTexture names (stage 1: stage 0; stages 2, 3:
    // bits 16-19, 20-23 of the flags word). Its derivatives are its base coordinates' (the offset varies slowly).
    float4 t0 = stage_value(texture_modes.x,
                            stage_texture0.SampleGrad(stage_sampler0, projected(input.uv0), g.dx[0], g.dy[0]), input.uv0);
    float2 uv1 = texture_modes.y == MODE_BUMPENVMAP ? input.uv1.xy + bump_offset(t0, bump[1]) : projected(input.uv1);
    float4 t1 = stage_value(texture_modes.y, stage_texture1.SampleGrad(stage_sampler1, uv1, g.dx[1], g.dy[1]), input.uv1);
    uint input2 = (final_words.w >> 16) & 0xFu;
    float4 from2 = input2 == 1u ? t1 : t0;
    float2 uv2 = texture_modes.z == MODE_BUMPENVMAP ? input.uv2.xy + bump_offset(from2, bump[2]) : projected(input.uv2);
    float4 t2 = stage_value(texture_modes.z, stage_texture2.SampleGrad(stage_sampler2, uv2, g.dx[2], g.dy[2]), input.uv2);
    uint input3 = (final_words.w >> 20) & 0xFu;
    float4 from3 = input3 == 2u ? t2 : (input3 == 1u ? t1 : t0);
    float2 uv3 = texture_modes.w == MODE_BUMPENVMAP ? input.uv3.xy + bump_offset(from3, bump[3]) : projected(input.uv3);
    float4 t3 = stage_value(texture_modes.w, stage_texture3.SampleGrad(stage_sampler3, uv3, g.dx[3], g.dy[3]), input.uv3);

    Registers r;
    r.r0 = float4(0.0, 0.0, 0.0, texture_modes.x != MODE_NONE ? t0.a : 1.0);
    r.r1 = float4(0.0, 0.0, 0.0, 0.0);
    r.t0 = t0;
    r.t1 = t1;
    r.t2 = t2;
    r.t3 = t3;
    r.v0 = input.diffuse;
    r.v1 = input.specular;
    r.ef = float3(0.0, 0.0, 0.0);
    r.v1r0 = float3(0.0, 0.0, 0.0);
    uint count = min(final_words.z, 8u);
    for (uint stage = 0u; stage < 8u; ++stage) {
        if (stage < count) run_combiner_stage(r, stage);
    }
    bool has_final = final_words.x != 0u || final_words.y != 0u;
    float4 value = has_final ? final_combiner(r) : fixed_function_final(r);
    return saturate(value);
}

// ---- Both paths ----

// The alpha test, in place of the fixed-function one SDL GPU lacks (spec M3b §4.2). It compares 0-255 values, the
// precision of ALPHAREF, which D3D defines as a byte.
bool passes_alpha_test(float alpha) {
    float value = round(saturate(alpha) * 255.0);
    float reference = round(alpha_ref * 255.0);
    int function = alpha_test.x;
    bool passes = true;   // CMP_ALWAYS
    if (function == CMP_NEVER) passes = false;
    if (function == CMP_LESS) passes = value < reference;
    if (function == CMP_EQUAL) passes = value == reference;
    if (function == CMP_LESS_EQUAL) passes = value <= reference;
    if (function == CMP_GREATER) passes = value > reference;
    if (function == CMP_NOT_EQUAL) passes = value != reference;
    if (function == CMP_GREATER_EQUAL) passes = value >= reference;
    return passes;
}

float4 run_stages(Interpolants input, Gradients g) {
    // Both stages sample before any branch of their own, with derivatives taken in main().
    float4 texel0 = stage_texture0.SampleGrad(stage_sampler0, input.uv0.xy, g.plain_dx[0], g.plain_dy[0]);
    float4 texel1 = stage_texture1.SampleGrad(stage_sampler1, input.uv1.xy, g.plain_dx[1], g.plain_dy[1]);
    // CURRENT on stage 0 is DIFFUSE (0x00197EF0; facts §7). A Disable colour op ends the chain.
    float4 current = input.diffuse;
    if (stage_color[0].x != OP_DISABLE) {
        current = run_stage(stage_color[0], stage_alpha[0], texel0, current, input.diffuse);
        if (stage_color[1].x != OP_DISABLE) {
            current = run_stage(stage_color[1], stage_alpha[1], texel1, current, input.diffuse);
        }
    }
    return saturate(current);
}

float4 main(Interpolants input) : SV_Target0 {
    // Every derivative is taken here, before the branch that picks the path.
    Gradients g;
    g.plain_dx[0] = ddx(input.uv0.xy);
    g.plain_dy[0] = ddy(input.uv0.xy);
    g.plain_dx[1] = ddx(input.uv1.xy);
    g.plain_dy[1] = ddy(input.uv1.xy);
    float2 p0 = projected(input.uv0);
    float2 p1 = projected(input.uv1);
    float2 p2 = projected(input.uv2);
    float2 p3 = projected(input.uv3);
    g.dx[0] = ddx(p0);
    g.dy[0] = ddy(p0);
    g.dx[1] = ddx(p1);
    g.dy[1] = ddy(p1);
    g.dx[2] = ddx(p2);
    g.dy[2] = ddy(p2);
    g.dx[3] = ddx(p3);
    g.dy[3] = ddy(p3);
    float4 color;
    [branch] if (alpha_test.y != 0) {
        color = run_combiners(input, g);
    } else {
        color = run_stages(input, g);
    }
    if (!passes_alpha_test(color.a)) discard;
    return color;
}
