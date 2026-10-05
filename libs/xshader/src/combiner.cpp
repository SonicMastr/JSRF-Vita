// The NV2A register combiners (spec M5 §2.1, M5-D2): xemu's rules (hw/xbox/nv2a/pgraph/glsl/psh.c) over the XDK's
// PS_* encodings, evaluated for one pixel. rhi's GPU pixel program follows the same steps in the same order.
#include "xshader/combiner.h"

#include <algorithm>
#include <cmath>

namespace xshader::combiner {
namespace {

// D3DPIXELSHADERDEF's first 0x39 dwords, which SetPixelShader (0x00199BE0) copies to D3D_g_RenderState[0..56].
constexpr int kAlphaInputs = 0, kFinalAbcd = 8, kFinalEfg = 9, kConstant0 = 10, kConstant1 = 18, kAlphaOutputs = 26,
              kRgbInputs = 34, kFinalConstant0 = 43, kFinalConstant1 = 44, kRgbOutputs = 45, kCombinerCount = 53;

// PSCombinerCount's flags byte (bits 8 and up; XDK PS_COMBINERCOUNT_*).
constexpr uint32_t kMuxMsb = 0x001, kUniqueC0 = 0x010, kUniqueC1 = 0x100;

// PSFinalCombinerInputsEFG's flags byte (XDK PS_FINALCOMBINERSETTING_*).
constexpr uint32_t kClampSum = 0x80, kComplementV1 = 0x40, kComplementR0 = 0x20;

// An output word's flags (bits 12 and up; XDK PS_COMBINEROUTPUT_*).
constexpr uint32_t kCdDot = 0x01, kAbDot = 0x02, kMux = 0x04, kMappingMask = 0x38, kCdBlueToAlpha = 0x40,
                   kAbBlueToAlpha = 0x80;
constexpr uint32_t kOutIdentity = 0x00, kOutBias = 0x08, kOutShiftLeft1 = 0x10, kOutShiftLeft1Bias = 0x18,
                   kOutShiftLeft2 = 0x20, kOutShiftRight1 = 0x30;

struct Float3 {
    float x = 0, y = 0, z = 0;
};

float clamp1(float x) {
    return std::min(1.0f, std::max(-1.0f, x));
}
float saturate(float x) {
    return std::min(1.0f, std::max(0.0f, x));
}

// The input mappings (XDK PS_INPUTMAPPING_*, bits 5-7 of an input byte).
float map_input(float x, uint32_t mapping) {
    switch (mapping) {
        case 0x00: return std::max(x, 0.0f);                 // UNSIGNED_IDENTITY
        case 0x20: return 1.0f - saturate(x);                // UNSIGNED_INVERT
        case 0x40: return 2.0f * std::max(x, 0.0f) - 1.0f;   // EXPAND_NORMAL
        case 0x60: return -2.0f * std::max(x, 0.0f) + 1.0f;  // EXPAND_NEGATE
        case 0x80: return std::max(x, 0.0f) - 0.5f;          // HALFBIAS_NORMAL
        case 0xA0: return -std::max(x, 0.0f) + 0.5f;         // HALFBIAS_NEGATE
        case 0xC0: return x;                                 // SIGNED_IDENTITY
        default: return -x;                                  // 0xE0 SIGNED_NEGATE
    }
}

// The output mappings (PS_COMBINEROUTPUT_*, flags bits 3-5).
float map_output(float x, uint32_t mapping) {
    switch (mapping) {
        case kOutBias: return x - 0.5f;
        case kOutShiftLeft1: return x * 2.0f;
        case kOutShiftLeft1Bias: return (x - 0.5f) * 2.0f;
        case kOutShiftLeft2: return x * 4.0f;
        case kOutShiftRight1: return x / 2.0f;
        default: return x;   // kOutIdentity (and the undefined 0x28 and 0x38)
    }
}

// Everything a stage can read. A stage may write R0, R1, and also T0-T3, V0 and V1, which later stages then read
// (psh.c get_var with is_dest); they start as the pixel's inputs.
struct Registers {
    Vec4 r0, r1;
    Vec4 t[4];
    Vec4 v0, v1;
    const Config* config = nullptr;
    const Inputs* inputs = nullptr;
    int stage = 0;   // 0-7, or 8 for the final combiner (which reads final_c0/final_c1)
    // Final combiner only: E*F and V1+R0.
    Float3 ef;
    Float3 v1r0;
};

Vec4 read(const Registers& regs, uint32_t reg) {
    const Config& c = *regs.config;
    const Inputs& in = *regs.inputs;
    switch (reg) {
        case kC0:
            if (regs.stage == 8) return c.final_c0;
            return c.unique_c0 ? c.c0[regs.stage] : c.c0[0];
        case kC1:
            if (regs.stage == 8) return c.final_c1;
            return c.unique_c1 ? c.c1[regs.stage] : c.c1[0];
        case kFog: {
            Vec4 fog = c.fog_color;
            fog.a = saturate(in.fog);
            return fog;
        }
        case kV0: return regs.v0;
        case kV1: return regs.v1;
        case kT0: return regs.t[0];
        case kT1: return regs.t[1];
        case kT2: return regs.t[2];
        case kT3: return regs.t[3];
        case kR0: return regs.r0;
        case kR1: return regs.r1;
        case kV1R0Sum: return Vec4{regs.v1r0.x, regs.v1r0.y, regs.v1r0.z, 0.0f};
        case kEFProd: return Vec4{regs.ef.x, regs.ef.y, regs.ef.z, 0.0f};
        default: return Vec4{};   // kZero and the unused 6 and 7
    }
}

// An input byte for the RGB half: the register's .rgb, or its alpha in all three channels; then the mapping.
Float3 rgb_input(const Registers& regs, uint32_t byte) {
    const Vec4 r = read(regs, byte & 0x0F);
    const uint32_t mapping = byte & 0xE0;
    if (byte & 0x10) {
        const float a = map_input(r.a, mapping);
        return {a, a, a};
    }
    return {map_input(r.r, mapping), map_input(r.g, mapping), map_input(r.b, mapping)};
}

// An input byte for the alpha half: the register's alpha, or its blue (channel bit clear).
float alpha_input(const Registers& regs, uint32_t byte) {
    const Vec4 r = read(regs, byte & 0x0F);
    return map_input((byte & 0x10) ? r.a : r.b, byte & 0xE0);
}

Float3 mul(Float3 a, Float3 b) {
    return {a.x * b.x, a.y * b.y, a.z * b.z};
}
float dot(Float3 a, Float3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// R0.a's selector for the mux: its top bit, or its bit 0 as an 8-bit value (rounded to the nearest byte, which xemu
// truncates; truncation would turn an exact 2/255 into 1).
bool mux_selects_cd(const Registers& regs) {
    if (regs.config->mux_msb) return regs.r0.a >= 0.5f;
    const int byte = int(std::lround(saturate(regs.r0.a) * 255.0f));
    return (byte & 1) != 0;
}

// Where a stage writes, decided per half and applied after both halves have read (psh.c add_stage_code: every
// computation is emitted before every assignment).
struct PendingWrite {
    uint32_t dest = 0;          // a register number; 0 = discard
    bool rgb = false;           // RGB half (.rgb) or alpha half (.a)
    Float3 value;               // the RGB result, or value.x for the alpha result
    bool blue_to_alpha = false; // also copy value.z into the register's alpha (RGB half only)
};

Vec4* writable(Registers& regs, uint32_t reg) {
    switch (reg) {
        case kR0: return &regs.r0;
        case kR1: return &regs.r1;
        case kV0: return &regs.v0;
        case kV1: return &regs.v1;
        case kT0: return &regs.t[0];
        case kT1: return &regs.t[1];
        case kT2: return &regs.t[2];
        case kT3: return &regs.t[3];
        default: return nullptr;   // ZERO (discard) and the read-only C0, C1, FOG
    }
}

void apply(Registers& regs, const PendingWrite& w) {
    Vec4* target = writable(regs, w.dest);
    if (!target) return;
    Vec4& r = *target;
    if (w.rgb) {
        r.r = w.value.x;
        r.g = w.value.y;
        r.b = w.value.z;
        if (w.blue_to_alpha) r.a = w.value.z;
    } else {
        r.a = w.value.x;
    }
}

// One half of a general stage (psh.c add_stage_code). `n` collects the pending writes (at most three).
void run_rgb_half(const Registers& regs, uint32_t inputs, uint32_t outputs, PendingWrite* out, int& n) {
    const Float3 a = rgb_input(regs, (inputs >> 24) & 0xFF), b = rgb_input(regs, (inputs >> 16) & 0xFF);
    const Float3 c = rgb_input(regs, (inputs >> 8) & 0xFF), d = rgb_input(regs, inputs & 0xFF);
    const uint32_t flags = outputs >> 12;
    const uint32_t mapping = flags & kMappingMask;
    Float3 ab = mul(a, b), cd = mul(c, d);
    if (flags & kAbDot) {
        const float x = dot(a, b);
        ab = {x, x, x};
    }
    if (flags & kCdDot) {
        const float x = dot(c, d);
        cd = {x, x, x};
    }
    const auto mapped = [mapping](Float3 v) {
        return Float3{clamp1(map_output(v.x, mapping)), clamp1(map_output(v.y, mapping)), clamp1(map_output(v.z, mapping))};
    };
    Float3 muxsum = {ab.x + cd.x, ab.y + cd.y, ab.z + cd.z};
    if (flags & kMux) muxsum = mux_selects_cd(regs) ? cd : ab;   // the unmapped products
    out[n++] = {outputs & 0x0F, true, mapped(cd), (flags & kCdBlueToAlpha) != 0};
    out[n++] = {(outputs >> 4) & 0x0F, true, mapped(ab), (flags & kAbBlueToAlpha) != 0};
    out[n++] = {(outputs >> 8) & 0x0F, true, mapped(muxsum), false};
}

void run_alpha_half(const Registers& regs, uint32_t inputs, uint32_t outputs, PendingWrite* out, int& n) {
    const float a = alpha_input(regs, (inputs >> 24) & 0xFF), b = alpha_input(regs, (inputs >> 16) & 0xFF);
    const float c = alpha_input(regs, (inputs >> 8) & 0xFF), d = alpha_input(regs, inputs & 0xFF);
    const uint32_t flags = outputs >> 12;
    const uint32_t mapping = flags & kMappingMask;
    const float ab = a * b, cd = c * d;   // the alpha half has no dot product
    float muxsum = ab + cd;
    if (flags & kMux) muxsum = mux_selects_cd(regs) ? cd : ab;
    out[n++] = {outputs & 0x0F, false, {clamp1(map_output(cd, mapping)), 0, 0}, false};
    out[n++] = {(outputs >> 4) & 0x0F, false, {clamp1(map_output(ab, mapping)), 0, 0}, false};
    out[n++] = {(outputs >> 8) & 0x0F, false, {clamp1(map_output(muxsum, mapping)), 0, 0}, false};
}

// The RGB results are applied in the order CD, AB, sum (psh.c writes ab, cd then mux_sum; the destinations of one
// half are distinct in every valid program, so the order matters only for blue-to-alpha, which psh.c applies with
// its own register's write).
void run_stage(Registers& regs, int stage) {
    const Config& c = *regs.config;
    regs.stage = stage;
    PendingWrite writes[6];
    int n = 0;
    run_rgb_half(regs, c.rgb_inputs[stage], c.rgb_outputs[stage], writes, n);
    run_alpha_half(regs, c.alpha_inputs[stage], c.alpha_outputs[stage], writes, n);
    // psh.c: the RGB assignments (ab, cd, mux_sum) then the alpha ones, so an alpha write wins over blue-to-alpha.
    const int order[6] = {1, 0, 2, 4, 3, 5};
    for (int i : order) apply(regs, writes[i]);
}

Vec4 final_combiner(Registers& regs) {
    const Config& c = *regs.config;
    regs.stage = 8;
    const uint32_t flags = c.final_efg & 0xFF;
    // E and F first: EF_PROD is an input of A-D (psh.c add_final_stage_code).
    const Float3 e = rgb_input(regs, (c.final_efg >> 24) & 0xFF);
    const Float3 f = rgb_input(regs, (c.final_efg >> 16) & 0xFF);
    regs.ef = mul(e, f);
    const Float3 v1 = (flags & kComplementV1) ? Float3{1 - regs.v1.r, 1 - regs.v1.g, 1 - regs.v1.b}
                                              : Float3{regs.v1.r, regs.v1.g, regs.v1.b};
    const Float3 r0 = (flags & kComplementR0) ? Float3{1 - regs.r0.r, 1 - regs.r0.g, 1 - regs.r0.b}
                                              : Float3{regs.r0.r, regs.r0.g, regs.r0.b};
    regs.v1r0 = {v1.x + r0.x, v1.y + r0.y, v1.z + r0.z};
    if (flags & kClampSum) regs.v1r0 = {saturate(regs.v1r0.x), saturate(regs.v1r0.y), saturate(regs.v1r0.z)};
    const Float3 a = rgb_input(regs, (c.final_abcd >> 24) & 0xFF), b = rgb_input(regs, (c.final_abcd >> 16) & 0xFF);
    const Float3 cc = rgb_input(regs, (c.final_abcd >> 8) & 0xFF), d = rgb_input(regs, c.final_abcd & 0xFF);
    const float g = alpha_input(regs, (c.final_efg >> 8) & 0xFF);
    // rgb = D + mix(C, B, A)
    return Vec4{d.x + cc.x + (b.x - cc.x) * a.x, d.y + cc.y + (b.y - cc.y) * a.y, d.z + cc.z + (b.z - cc.z) * a.z, g};
}

// Spec M5-D4: the fixed-function final combiner the hardware keeps when a definition leaves its own at zero.
Vec4 fixed_function_final(const Registers& regs) {
    const Config& c = *regs.config;
    const Inputs& in = *regs.inputs;
    Vec4 out = regs.r0;
    if (c.specular_enable) {
        out.r += regs.v1.r;
        out.g += regs.v1.g;
        out.b += regs.v1.b;
    }
    if (c.fog_enable) {
        // D3D fog: the fog factor is how much of the colour remains.
        const float f = saturate(in.fog);
        out.r = saturate(out.r) * f + c.fog_color.r * (1 - f);
        out.g = saturate(out.g) * f + c.fog_color.g * (1 - f);
        out.b = saturate(out.b) * f + c.fog_color.b * (1 - f);
    }
    return out;
}

}  // namespace

Vec4 from_d3dcolor(uint32_t argb) {
    return Vec4{float((argb >> 16) & 0xFF) / 255.0f, float((argb >> 8) & 0xFF) / 255.0f, float(argb & 0xFF) / 255.0f,
                float((argb >> 24) & 0xFF) / 255.0f};
}

uint32_t texture_mode(uint32_t texture_modes, int stage) {
    return (texture_modes >> (5 * stage)) & 0x1F;
}

Config from_definition_words(const uint32_t words[57], uint32_t texture_modes) {
    Config c;
    const uint32_t count = words[kCombinerCount];
    c.stage_count = std::min<uint32_t>(count & 0xFF, 8);
    const uint32_t flags = count >> 8;
    c.mux_msb = (flags & kMuxMsb) != 0;
    c.unique_c0 = (flags & kUniqueC0) != 0;
    c.unique_c1 = (flags & kUniqueC1) != 0;
    for (int i = 0; i < 8; ++i) {
        c.alpha_inputs[i] = words[kAlphaInputs + i];
        c.alpha_outputs[i] = words[kAlphaOutputs + i];
        c.rgb_inputs[i] = words[kRgbInputs + i];
        c.rgb_outputs[i] = words[kRgbOutputs + i];
        c.c0[i] = from_d3dcolor(words[kConstant0 + i]);
        c.c1[i] = from_d3dcolor(words[kConstant1 + i]);
    }
    c.final_abcd = words[kFinalAbcd];
    c.final_efg = words[kFinalEfg];
    c.final_c0 = from_d3dcolor(words[kFinalConstant0]);
    c.final_c1 = from_d3dcolor(words[kFinalConstant1]);
    c.texture_modes = texture_modes;
    return c;
}

Vec4 run(const Config& config, const Inputs& inputs) {
    Registers regs;
    regs.config = &config;
    regs.inputs = &inputs;
    for (int i = 0; i < 4; ++i) regs.t[i] = inputs.t[i];
    regs.v0 = inputs.v0;
    regs.v1 = inputs.v1;
    // psh.c: R0 and R1 start at 0; R0.a starts at T0.a when stage 0 has a texture mode, otherwise at 1.
    regs.r0.a = texture_mode(config.texture_modes, 0) != kModeNone ? inputs.t[0].a : 1.0f;
    for (uint32_t s = 0; s < config.stage_count && s < 8; ++s) run_stage(regs, int(s));
    const bool has_final = config.final_abcd != 0 || config.final_efg != 0;
    const Vec4 out = has_final ? final_combiner(regs) : fixed_function_final(regs);
    return Vec4{saturate(out.r), saturate(out.g), saturate(out.b), saturate(out.a)};
}

void bump_offset(const Vec4& previous, const float matrix[4], float& du, float& dv) {
    // xemu sign3: the byte as two's complement over 127 (128 -> -128/127).
    const auto sign3 = [](float x) {
        const int byte = int(std::lround(saturate(x) * 255.0f));
        return byte >= 128 ? float(byte - 256) / 127.0f : float(byte) / 127.0f;
    };
    const float s = sign3(previous.b), t = sign3(previous.g);
    // xemu: dsdt = mat2(M00, M01, M10, M11) * (s, t), a column-major mat2: (M00*s + M10*t, M01*s + M11*t).
    du = matrix[0] * s + matrix[2] * t;
    dv = matrix[1] * s + matrix[3] * t;
}

}  // namespace xshader::combiner
