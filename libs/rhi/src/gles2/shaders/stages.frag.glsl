// rhi's fixed-function stage pixel program in GLSL ES 1.00, for the GLES2 backend (spec M13 section 3, M15): the stage path of
// libs/rhi/src/sdlgpu/shaders/fixed.ps.hlsl (spec M3b section 4.4). Up to two texture stages, each op(arg1, arg2) on colour
// and on alpha, then the alpha test. The combiner path is its own program here (combiners.frag.glsl), so a draw without
// a pixel shader does not pay for the combiner interpreter on the Vita's GPU.

uniform sampler2D stage_texture0;   // stage n's texture; a stage without one gets the backend's 1x1 opaque white
uniform sampler2D stage_texture1;
uniform vec4 lod_bias;              // per stage, the sampler's mip LOD bias (GLES2 has no sampler parameter for it)
uniform vec4 stage_color0;          // stage 0's colour: x op, y arg1, z arg2 (all 0 = Disable for an inactive stage)
uniform vec4 stage_alpha0;          // the same for alpha
uniform vec4 stage_color1;
uniform vec4 stage_alpha1;

vec4 stage_argument(float argument, vec4 texel, vec4 current, vec4 diffuse) {
    vec4 value = diffuse;   // ARG_DIFFUSE
    if (argument == ARG_TEXTURE) value = texel;
    if (argument == ARG_CURRENT) value = current;
    return value;
}

// D3DTOP semantics (spec M3b section 4.3; Xbox numbering in facts section 7): MODULATE arg1*arg2, SELECTARG1 arg1, SELECTARG2 arg2,
// BLENDTEXTUREALPHA arg1*At + arg2*(1 - At), where At is the alpha of this stage's texture.
vec4 stage_operation(float operation, vec4 arg1, vec4 arg2, float texel_alpha) {
    vec4 result = mix(arg2, arg1, texel_alpha);   // OP_BLEND_TEXTURE_ALPHA
    if (operation == OP_MODULATE) result = arg1 * arg2;
    if (operation == OP_SELECT_ARG1) result = arg1;
    if (operation == OP_SELECT_ARG2) result = arg2;
    return result;
}

// One stage. Colour and alpha have their own op and arguments; a disabled alpha op keeps CURRENT's alpha.
vec4 run_stage(vec4 color_key, vec4 alpha_key, vec4 texel, vec4 current, vec4 diffuse) {
    vec4 color = stage_operation(color_key.x, stage_argument(color_key.y, texel, current, diffuse),
                                 stage_argument(color_key.z, texel, current, diffuse), texel.a);
    float alpha = current.a;
    if (alpha_key.x != OP_DISABLE) {
        alpha = stage_operation(alpha_key.x, stage_argument(alpha_key.y, texel, current, diffuse),
                                stage_argument(alpha_key.z, texel, current, diffuse), texel.a).a;
    }
    return vec4(color.rgb, alpha);
}

void main() {
    // Both stages sample before any branch (the branches depend only on uniforms, so the implicit derivatives would be
    // defined inside them too; sampling first keeps that obvious).
    vec4 texel0 = texture2D(stage_texture0, frag_uv0.xy, lod_bias.x);
    vec4 texel1 = texture2D(stage_texture1, frag_uv1.xy, lod_bias.y);
    // CURRENT on stage 0 is DIFFUSE (0x00197EF0; facts section 7). A Disable colour op ends the chain.
    vec4 current = frag_diffuse;
    if (stage_color0.x != OP_DISABLE) {
        current = run_stage(stage_color0, stage_alpha0, texel0, current, frag_diffuse);
        if (stage_color1.x != OP_DISABLE) {
            current = run_stage(stage_color1, stage_alpha1, texel1, current, frag_diffuse);
        }
    }
    vec4 color = clamp(current, 0.0, 1.0);
    if (!passes_alpha_test(color.a)) discard;
    gl_FragColor = color;
}
