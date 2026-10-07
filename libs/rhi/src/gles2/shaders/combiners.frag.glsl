// rhi's register-combiner pixel program in GLSL ES 1.00, for the GLES2 backend (spec M13 section 3, M15). It interprets the
// NV2A register combiners of a draw's pixel shader from uniforms (spec M5-D1, the rules of spec M5 section 2.1), following
// the combiner path of libs/rhi/src/sdlgpu/shaders/fixed.ps.hlsl step by step; the CPU reference both are checked
// against is libs/xshader/src/combiner.cpp (tests/rhi/test_sdlgpu.cpp, within 2/255). Then the alpha test.
//
// GLSL ES 1.00 has no unsigned integers and no bit operations, so the backend unpacks each D3DPIXELSHADERDEF word into
// its bytes or fields on the CPU (gles2/program_inputs.cpp), and the program takes the remaining bit fields apart with
// floor() and literal powers of two (field() below), exact for the bytes involved. Uniform arrays are indexed only by the
// stage loop's counter, which GLSL ES 1.00 requires of a pixel program (its Appendix A, constant-index-expressions).
//
// One deviation from the HLSL: a BUMPENVMAP stage samples with the derivatives of its offset coordinates, not of its
// base coordinates (spec M5 section 2.2), because GLSL ES 1.00 has no sampling with explicit gradients. It changes only which
// mip level a bump-mapped stage reads.

uniform sampler2D stage_texture0;   // stage n samples texture n; a stage without one gets the 1x1 opaque white texture
uniform sampler2D stage_texture1;
uniform sampler2D stage_texture2;
uniform sampler2D stage_texture3;
uniform vec4 lod_bias;              // per stage, the sampler's mip LOD bias

// rhi::CombinerUniforms, unpacked (gles2/program_inputs.cpp). Every value is a small integer held exactly in a float.
uniform vec4 rgb_inputs[8];         // per general stage, the RGB input bytes A, B, C, D
uniform vec4 alpha_inputs[8];       // the alpha input bytes A, B, C, D
uniform vec4 rgb_outputs[8];        // x CD destination, y AB destination, z sum destination, w the flags (word >> 12)
uniform vec4 alpha_outputs[8];      // the same fields of the alpha output word
uniform vec4 stage_c0[8];           // per-stage constants, RGBA in [0, 1]
uniform vec4 stage_c1[8];
uniform vec4 final_c0;
uniform vec4 final_c1;
uniform vec4 fog_color;
uniform vec4 bump[4];               // stage n's BUMPENVMAT00, 01, 10, 11
uniform vec4 final_abcd;            // the final combiner's input bytes A, B, C, D
uniform vec4 final_efg;             // its input bytes E, F, G, then its flags byte
uniform vec4 combiner_settings;     // x stage count, y mux on R0.a's top bit (MSB), z unique C0 per stage, w unique C1
uniform vec4 combiner_extras;       // x SPECULARENABLE, y and z PSInputTexture's stage 2 and 3 inputs, w 1 when the
                                    // final combiner is defined (either word non-zero)
uniform vec4 texture_modes;         // per stage, the PS_TEXTUREMODES value

// PS_TEXTUREMODES values this program implements (spec M5 section 1 criterion 1); any other reads as NONE.
#define MODE_NONE 0.0
#define MODE_PROJECT2D 1.0
#define MODE_PROJECT3D 2.0
#define MODE_PASSTHRU 4.0
#define MODE_BUMPENVMAP 6.0

// The bit field of `value` that starts at bit `low` and is `size` values wide, both given as powers of two: bits 5-7
// are field(value, 32.0, 8.0). `value` is an integer from 0 to 255 held exactly in a float (a byte, or a flags field
// of one). The quotients are biased by half a step before the floor, so the field stays exact even where the GPU's
// division is not (the SGX may divide through a reciprocal): (v + 0.5) / p lies at least 0.5 / 256 away from the
// next integer for p <= 256, far more than such an error. Literal powers of two avoid exp2(), which need not be exact.
float field(float value, float low, float size) {
    float shifted = floor((value + 0.5) / low);
    return shifted - floor((shifted + 0.5) / size) * size;
}

// Whether the bit worth `bit` (a power of two: bit 4 is 16.0) is set in `value`.
bool bit_set(float value, float bit) {
    return field(value, bit, 2.0) != 0.0;
}

// HLSL's round() for the values here, which are never negative: GLSL ES 1.00 has no round().
float round_nearest(float x) {
    return floor(x + 0.5);
}

// The registers a combiner stage reads and writes. T0-T3, V0 and V1 start as the pixel's inputs and may be written as
// temporaries; R0 and R1 start at 0 (R0.a in main()).
struct Registers {
    vec4 r0;
    vec4 r1;
    vec4 t0;
    vec4 t1;
    vec4 t2;
    vec4 t3;
    vec4 v0;
    vec4 v1;
    vec3 ef;     // final combiner only: E*F
    vec3 v1r0;   // final combiner only: V1 + R0
};

// A register by number (PS_REGISTER_*). The caller passes the constants the stage reads: its own, or the final
// combiner's.
vec4 read_register(Registers r, float number, vec4 constant0, vec4 constant1) {
    vec4 value = vec4(0.0);   // ZERO, and the reserved 6 and 7
    if (number == 1.0) value = constant0;
    if (number == 2.0) value = constant1;
    if (number == 3.0) value = vec4(fog_color.rgb, 1.0);   // the fog factor: fog is never enabled (spec M5-D4)
    if (number == 4.0) value = r.v0;
    if (number == 5.0) value = r.v1;
    if (number == 8.0) value = r.t0;
    if (number == 9.0) value = r.t1;
    if (number == 10.0) value = r.t2;
    if (number == 11.0) value = r.t3;
    if (number == 12.0) value = r.r0;
    if (number == 13.0) value = r.r1;
    if (number == 14.0) value = vec4(r.v1r0, 0.0);
    if (number == 15.0) value = vec4(r.ef, 0.0);
    return value;
}

// The input mappings (PS_INPUTMAPPING_*, bits 5-7 of an input byte, here 0-7).
vec3 map_input(vec3 x, float mapping) {
    vec3 value = -x;                                                       // 7 SIGNED_NEGATE
    if (mapping == 0.0) value = max(x, 0.0);                               // UNSIGNED_IDENTITY
    if (mapping == 1.0) value = 1.0 - clamp(x, 0.0, 1.0);                  // UNSIGNED_INVERT
    if (mapping == 2.0) value = 2.0 * max(x, 0.0) - 1.0;                   // EXPAND_NORMAL
    if (mapping == 3.0) value = -2.0 * max(x, 0.0) + 1.0;                  // EXPAND_NEGATE
    if (mapping == 4.0) value = max(x, 0.0) - 0.5;                         // HALFBIAS_NORMAL
    if (mapping == 5.0) value = -max(x, 0.0) + 0.5;                        // HALFBIAS_NEGATE
    if (mapping == 6.0) value = x;                                         // SIGNED_IDENTITY
    return value;
}

// The output mappings (PS_COMBINEROUTPUT_*, flags bits 3-5, here 0-7), then the [-1, 1] clamp every stage result gets.
vec3 map_output(vec3 x, float mapping) {
    vec3 value = x;                                                        // IDENTITY (and the undefined 5 and 7)
    if (mapping == 1.0) value = x - 0.5;                                   // BIAS
    if (mapping == 2.0) value = x * 2.0;                                   // SHIFTLEFT_1
    if (mapping == 3.0) value = (x - 0.5) * 2.0;                           // SHIFTLEFT_1_BIAS
    if (mapping == 4.0) value = x * 4.0;                                   // SHIFTLEFT_2
    if (mapping == 6.0) value = x / 2.0;                                   // SHIFTRIGHT_1
    return clamp(value, -1.0, 1.0);
}

// An input byte in the RGB half: register in bits 0-3, its alpha in all three channels when bit 4 is set, the mapping
// in bits 5-7.
vec3 rgb_input(Registers r, float input_byte, vec4 constant0, vec4 constant1) {
    vec4 value = read_register(r, field(input_byte, 1.0, 16.0), constant0, constant1);
    vec3 picked = bit_set(input_byte, 16.0) ? value.aaa : value.rgb;
    return map_input(picked, field(input_byte, 32.0, 8.0));
}

// An input byte in the alpha half: the register's alpha, or its blue when bit 4 is clear.
float alpha_input(Registers r, float input_byte, vec4 constant0, vec4 constant1) {
    vec4 value = read_register(r, field(input_byte, 1.0, 16.0), constant0, constant1);
    float picked = bit_set(input_byte, 16.0) ? value.a : value.b;
    return map_input(vec3(picked), field(input_byte, 32.0, 8.0)).x;
}

// R0.a's mux selector: its top bit, or its bit 0 as an 8-bit value, rounded to the nearest byte (xemu truncates; spec
// M5 section 2.2).
bool mux_selects_cd(Registers r) {
    float byte_value = round_nearest(clamp(r.r0.a, 0.0, 1.0) * 255.0);
    return combiner_settings.y != 0.0 ? r.r0.a >= 0.5 : bit_set(byte_value, 1.0);
}

// A stage output's RGB. With blue-to-alpha, the blue also goes to the register's alpha. Destinations other than V0, V1,
// T0-T3, R0 and R1 are dropped (spec M5 section 2.1, invalid registers).
void write_rgb(inout Registers r, float destination, vec3 value, bool blue_to_alpha) {
    float alpha = value.b;
    if (destination == 4.0) { r.v0.rgb = value; if (blue_to_alpha) r.v0.a = alpha; }
    if (destination == 5.0) { r.v1.rgb = value; if (blue_to_alpha) r.v1.a = alpha; }
    if (destination == 8.0) { r.t0.rgb = value; if (blue_to_alpha) r.t0.a = alpha; }
    if (destination == 9.0) { r.t1.rgb = value; if (blue_to_alpha) r.t1.a = alpha; }
    if (destination == 10.0) { r.t2.rgb = value; if (blue_to_alpha) r.t2.a = alpha; }
    if (destination == 11.0) { r.t3.rgb = value; if (blue_to_alpha) r.t3.a = alpha; }
    if (destination == 12.0) { r.r0.rgb = value; if (blue_to_alpha) r.r0.a = alpha; }
    if (destination == 13.0) { r.r1.rgb = value; if (blue_to_alpha) r.r1.a = alpha; }
}

void write_alpha(inout Registers r, float destination, float value) {
    if (destination == 4.0) r.v0.a = value;
    if (destination == 5.0) r.v1.a = value;
    if (destination == 8.0) r.t0.a = value;
    if (destination == 9.0) r.t1.a = value;
    if (destination == 10.0) r.t2.a = value;
    if (destination == 11.0) r.t3.a = value;
    if (destination == 12.0) r.r0.a = value;
    if (destination == 13.0) r.r1.a = value;
}

// One general stage: both halves read the registers as they were, then the writes land (RGB ab, cd, sum, then alpha
// ab, cd, sum: psh.c add_stage_code). The sum and the mux use the products before the output mapping. Flags (output
// word bits 12+): CD dot (bit 0), AB dot (bit 1), mux (bit 2), mapping (bits 3-5), CD blue-to-alpha (bit 6), AB
// blue-to-alpha (bit 7).
void combiner_stage(inout Registers r, vec4 rgb_in, vec4 rgb_out, vec4 alpha_in, vec4 alpha_out, vec4 constant0,
                    vec4 constant1) {
    bool cd_selected = mux_selects_cd(r);

    vec3 a = rgb_input(r, rgb_in.x, constant0, constant1);
    vec3 b = rgb_input(r, rgb_in.y, constant0, constant1);
    vec3 c = rgb_input(r, rgb_in.z, constant0, constant1);
    vec3 d = rgb_input(r, rgb_in.w, constant0, constant1);
    float flags = rgb_out.w;
    vec3 ab = bit_set(flags, 2.0) ? vec3(dot(a, b)) : a * b;
    vec3 cd = bit_set(flags, 1.0) ? vec3(dot(c, d)) : c * d;
    vec3 sum = bit_set(flags, 4.0) ? (cd_selected ? cd : ab) : ab + cd;
    float mapping = field(flags, 8.0, 8.0);
    vec3 ab_out = map_output(ab, mapping);
    vec3 cd_out = map_output(cd, mapping);
    vec3 sum_out = map_output(sum, mapping);

    float alpha_a = alpha_input(r, alpha_in.x, constant0, constant1);
    float alpha_b = alpha_input(r, alpha_in.y, constant0, constant1);
    float alpha_c = alpha_input(r, alpha_in.z, constant0, constant1);
    float alpha_d = alpha_input(r, alpha_in.w, constant0, constant1);
    float alpha_flags = alpha_out.w;
    float alpha_ab = alpha_a * alpha_b;
    float alpha_cd = alpha_c * alpha_d;
    float alpha_sum = bit_set(alpha_flags, 4.0) ? (cd_selected ? alpha_cd : alpha_ab) : alpha_ab + alpha_cd;
    float alpha_mapping = field(alpha_flags, 8.0, 8.0);
    float alpha_ab_out = map_output(vec3(alpha_ab), alpha_mapping).x;
    float alpha_cd_out = map_output(vec3(alpha_cd), alpha_mapping).x;
    float alpha_sum_out = map_output(vec3(alpha_sum), alpha_mapping).x;

    write_rgb(r, rgb_out.y, ab_out, bit_set(flags, 128.0));
    write_rgb(r, rgb_out.x, cd_out, bit_set(flags, 64.0));
    write_rgb(r, rgb_out.z, sum_out, false);
    write_alpha(r, alpha_out.y, alpha_ab_out);
    write_alpha(r, alpha_out.x, alpha_cd_out);
    write_alpha(r, alpha_out.z, alpha_sum_out);
}

// The final combiner: rgb = D + lerp(C, B, A), alpha = G, with E*F and V1+R0 as extra inputs. Flags: CLAMP_SUM 0x80,
// COMPLEMENT_V1 0x40, COMPLEMENT_R0 0x20.
vec4 final_combiner(Registers r) {
    float flags = final_efg.w;
    vec3 e = rgb_input(r, final_efg.x, final_c0, final_c1);
    vec3 f = rgb_input(r, final_efg.y, final_c0, final_c1);
    r.ef = e * f;
    vec3 v1 = bit_set(flags, 64.0) ? 1.0 - r.v1.rgb : r.v1.rgb;
    vec3 r0 = bit_set(flags, 32.0) ? 1.0 - r.r0.rgb : r.r0.rgb;
    r.v1r0 = v1 + r0;
    if (bit_set(flags, 128.0)) r.v1r0 = clamp(r.v1r0, 0.0, 1.0);
    vec3 a = rgb_input(r, final_abcd.x, final_c0, final_c1);
    vec3 b = rgb_input(r, final_abcd.y, final_c0, final_c1);
    vec3 c = rgb_input(r, final_abcd.z, final_c0, final_c1);
    vec3 d = rgb_input(r, final_abcd.w, final_c0, final_c1);
    float g = alpha_input(r, final_efg.z, final_c0, final_c1);
    return vec4(d + mix(c, b, a), g);
}

// Spec M5-D4: what the hardware's final combiner does when a definition leaves its own at zero.
vec4 fixed_function_final(Registers r) {
    vec4 value = r.r0;
    if (combiner_extras.x != 0.0) value.rgb += r.v1.rgb;
    return value;   // fog is not drawn (spec M5-D4)
}

// xemu's sign3: a byte as a two's-complement value over 127.
float signed_byte(float x) {
    float byte_value = round_nearest(clamp(x, 0.0, 1.0) * 255.0);
    return byte_value >= 128.0 ? (byte_value - 256.0) / 127.0 : byte_value / 127.0;
}

// BUMPENVMAP: stage n's coordinates plus BUMPENVMAT(n) times the input texel's (blue, green) as signed bytes:
// du = M00 * bu + M10 * bv, dv = M01 * bu + M11 * bv.
vec2 bump_offset(vec4 previous, vec4 bump_matrix) {
    float bump_u = signed_byte(previous.b);
    float bump_v = signed_byte(previous.g);
    return vec2(bump_matrix.x * bump_u + bump_matrix.z * bump_v, bump_matrix.y * bump_u + bump_matrix.w * bump_v);
}

// PROJECT2D (and PROJECT3D on our 2D textures): the coordinates divided by w, w = 0 counting as 1.
vec2 projected(vec4 uv) {
    float w = uv.w == 0.0 ? 1.0 : uv.w;
    return uv.xy / w;
}

// A stage's value per its texture mode: the sampled texel, the coordinates themselves (PASSTHRU), or (0,0,0,1).
vec4 stage_value(float mode, vec4 sampled, vec4 uv) {
    vec4 value = vec4(0.0, 0.0, 0.0, 1.0);   // NONE, and modes this program does not implement
    if (mode == MODE_PROJECT2D || mode == MODE_PROJECT3D || mode == MODE_BUMPENVMAP) value = sampled;
    if (mode == MODE_PASSTHRU) value = clamp(uv, 0.0, 1.0);
    return value;
}

void main() {
    // A BUMPENVMAP stage's coordinates depend on the stage its PSInputTexture names (stage 1: stage 0; stages 2 and 3:
    // combiner_extras.y and .z). BUMPENVMAP's coordinates are not divided by w (spec M5 section 2.2).
    vec4 t0 = stage_value(texture_modes.x, texture2D(stage_texture0, projected(frag_uv0), lod_bias.x), frag_uv0);
    vec2 uv1 = texture_modes.y == MODE_BUMPENVMAP ? frag_uv1.xy + bump_offset(t0, bump[1]) : projected(frag_uv1);
    vec4 t1 = stage_value(texture_modes.y, texture2D(stage_texture1, uv1, lod_bias.y), frag_uv1);
    vec4 from2 = combiner_extras.y == 1.0 ? t1 : t0;
    vec2 uv2 = texture_modes.z == MODE_BUMPENVMAP ? frag_uv2.xy + bump_offset(from2, bump[2]) : projected(frag_uv2);
    vec4 t2 = stage_value(texture_modes.z, texture2D(stage_texture2, uv2, lod_bias.z), frag_uv2);
    vec4 from3 = combiner_extras.z == 2.0 ? t2 : (combiner_extras.z == 1.0 ? t1 : t0);
    vec2 uv3 = texture_modes.w == MODE_BUMPENVMAP ? frag_uv3.xy + bump_offset(from3, bump[3]) : projected(frag_uv3);
    vec4 t3 = stage_value(texture_modes.w, texture2D(stage_texture3, uv3, lod_bias.w), frag_uv3);

    Registers r;
    r.r0 = vec4(0.0, 0.0, 0.0, texture_modes.x != MODE_NONE ? t0.a : 1.0);
    r.r1 = vec4(0.0);
    r.t0 = t0;
    r.t1 = t1;
    r.t2 = t2;
    r.t3 = t3;
    r.v0 = frag_diffuse;
    r.v1 = frag_specular;
    r.ef = vec3(0.0);
    r.v1r0 = vec3(0.0);
    for (int stage = 0; stage < 8; ++stage) {
        if (float(stage) < combiner_settings.x) {
            vec4 constant0 = combiner_settings.z != 0.0 ? stage_c0[stage] : stage_c0[0];
            vec4 constant1 = combiner_settings.w != 0.0 ? stage_c1[stage] : stage_c1[0];
            combiner_stage(r, rgb_inputs[stage], rgb_outputs[stage], alpha_inputs[stage], alpha_outputs[stage],
                           constant0, constant1);
        }
    }
    vec4 value = combiner_extras.w != 0.0 ? final_combiner(r) : fixed_function_final(r);
    vec4 color = clamp(value, 0.0, 1.0);
    if (!passes_alpha_test(color.a)) discard;
    gl_FragColor = color;
}
