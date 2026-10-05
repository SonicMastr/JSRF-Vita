// rhi's fixed pixel program (spec M3b §4.4, M3b-D3): up to two texture stages, each op(arg1, arg2) on colour and on
// alpha, then the alpha test. The ProgramKey arrives as the integer block PixelKey; the branches depend only on
// uniforms, so every pixel of a draw takes the same path.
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
    int4 alpha_test;          // x the alpha function (CMP_ALWAYS = alpha test off)
};

// Stage n samples texture n with sampler n. A stage without a texture gets the backend's 1x1 opaque white texture.
Texture2D stage_texture0 : register(t0, space2);
Texture2D stage_texture1 : register(t1, space2);
SamplerState stage_sampler0 : register(s0, space2);
SamplerState stage_sampler1 : register(s1, space2);

// Each helper below ends in a single return: fxc reports early returns from inside an `if` as "use of potentially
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

float4 main(Interpolants input) : SV_Target0 {
    // Both stages sample before any branch, so the derivative-based mip selection is never inside flow control.
    float4 texel0 = stage_texture0.Sample(stage_sampler0, input.uv0);
    float4 texel1 = stage_texture1.Sample(stage_sampler1, input.uv1);
    // CURRENT on stage 0 is DIFFUSE (0x00197EF0; facts §7). A Disable colour op ends the chain.
    float4 current = input.diffuse;
    if (stage_color[0].x != OP_DISABLE) {
        current = run_stage(stage_color[0], stage_alpha[0], texel0, current, input.diffuse);
        if (stage_color[1].x != OP_DISABLE) {
            current = run_stage(stage_color[1], stage_alpha[1], texel1, current, input.diffuse);
        }
    }
    if (!passes_alpha_test(current.a)) discard;
    return saturate(current);
}
