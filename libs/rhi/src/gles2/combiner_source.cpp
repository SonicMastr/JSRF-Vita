#include "gles2/combiner_source.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>
#include <set>
#include "gxm_sampling_source.h"

namespace rhi::gles2 {
namespace {
// The complete structural words: four per general stage, then final words,
// count/flags, texture modes, presence mask and alpha function (M16-D2).
constexpr size_t kFinalAbcd = 32, kFinalEfg = 33, kStageCount = 34, kFlags = 35;
constexpr size_t kTextureModes = 36, kTextures = 40, kAlpha = 41;

std::string number(uint32_t value) { return std::to_string(value); }
std::string reg_name(uint32_t reg) {
    switch (reg) {
        case 4: return "value_v0";
        case 5: return "value_v1";
        case 8: return "value_tex0";
        case 9: return "value_tex1";
        case 10: return "value_tex2";
        case 11: return "value_tex3";
        case 12: return "value_r0";
        case 13: return "value_r1";
        default: return "";
    }
}

// PS_REGISTER_* and PS_INPUTMAPPING_* (M5 §2.1). The generic shader and CPU
// reference use the same register/mapping order; reserved registers read zero.
std::string read_register(uint32_t reg, uint32_t stage, uint32_t flags) {
    const std::string writable = reg_name(reg);
    if (!writable.empty()) return writable;
    if (reg == 1) return stage == 8 ? "final_c0" : "stage_c0_" + number((flags & kCombinerUniqueC0) ? stage : 0);
    if (reg == 2) return stage == 8 ? "final_c1" : "stage_c1_" + number((flags & kCombinerUniqueC1) ? stage : 0);
    if (reg == 3) return "vec4(fog_color.rgb, 1.0)";
    if (reg == 14) return "vec4(value_v1r0, 0.0)";
    if (reg == 15) return "vec4(value_ef, 0.0)";
    return "vec4(0.0)";
}

std::string mapped_input(const std::string& value, uint32_t mapping) {
    switch (mapping) {
        case 0: return "max(" + value + ", 0.0)";
        case 1: return "(1.0 - clamp(" + value + ", 0.0, 1.0))";
        case 2: return "(2.0 * max(" + value + ", 0.0) - 1.0)";
        case 3: return "(-2.0 * max(" + value + ", 0.0) + 1.0)";
        case 4: return "(max(" + value + ", 0.0) - 0.5)";
        case 5: return "(-max(" + value + ", 0.0) + 0.5)";
        case 6: return value;
        default: return "(-" + value + ")";
    }
}

std::string input(uint32_t byte, bool alpha, uint32_t stage, uint32_t flags) {
    const std::string reg = "(" + read_register(byte & 15, stage, flags) + ")";
    const std::string component = alpha ? ((byte & 16) ? ".a" : ".b") : ((byte & 16) ? ".aaa" : ".rgb");
    return mapped_input(reg + component, (byte >> 5) & 7);
}

// ---- NativeCg: the ranges that make a clamp the identity (spec M17-D9 "Combiners"; cycle tuning) ----
//
// The combiner text applies every NV2A clamp: max(x, 0) of an unsigned input mapping, clamp(x, 0, 1) of the inverted
// one, clamp(x, -1, 1) of every stage output and clamp(x, 0, 1) of the final colour. psp2cgc cannot know that most of
// them clamp nothing, because the bounds of the inputs are facts of the key and the draw: every register a combiner
// starts from is in [0, 1] (unorm texels, COLOR0 and COLOR1 stored as unsigned char4, SDK graphics guide section 5.5,
// and constants made by from_d3dcolor, xshader/src/combiner.cpp), except a texture coordinate passed through by mode
// 4, whose clamp may pass a NaN on. The NativeCg dialect follows each value's range through the stage and leaves out a
// clamp or a max whose input range already lies inside its bounds: the same bits for every input (a dropped max(x, 0)
// may leave a -0 where +0 was, which compares, scales and converts to a byte the same). The GLSL and the LegacyCg keep
// every clamp.
//
// A range is an interval of floats, its ends rounded outward to float after each operation, so every value the GPU
// computes lies inside it whatever the rounding (each IEEE operation is monotone). `number` is false for a value that
// may be a NaN; its range decides nothing.
struct Range {
    double lo = 0.0, hi = 0.0;
    bool number = true;
    bool within(double low, double high) const { return number && lo >= low && hi <= high; }
};

double float_below(double value) {
    if (!std::isfinite(value)) return value;
    float rounded = float(value);
    if (double(rounded) > value) rounded = std::nextafter(rounded, -std::numeric_limits<float>::infinity());
    return double(rounded);
}
double float_above(double value) {
    if (!std::isfinite(value)) return value;
    float rounded = float(value);
    if (double(rounded) < value) rounded = std::nextafter(rounded, std::numeric_limits<float>::infinity());
    return double(rounded);
}
Range span(double lo, double hi, bool number = true) { return Range{float_below(lo), float_above(hi), number}; }
Range unknown_range() {
    return Range{-std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity(), false};
}
Range union_of(const Range& a, const Range& b) { return span(std::min(a.lo, b.lo), std::max(a.hi, b.hi), a.number && b.number); }
Range sum_of(const Range& a, const Range& b) {
    if (!a.number || !b.number) return unknown_range();
    return span(a.lo + b.lo, a.hi + b.hi);
}
Range product_of(const Range& a, const Range& b) {
    if (!a.number || !b.number || !std::isfinite(a.lo) || !std::isfinite(a.hi) || !std::isfinite(b.lo) ||
        !std::isfinite(b.hi))
        return unknown_range();
    const double corners[] = {a.lo * b.lo, a.lo * b.hi, a.hi * b.lo, a.hi * b.hi};
    return span(*std::min_element(std::begin(corners), std::end(corners)),
                *std::max_element(std::begin(corners), std::end(corners)));
}
// k * x + c for a constant k and c, the shape of every mapping.
Range affine(const Range& x, double k, double c) {
    if (!x.number) return unknown_range();
    return k >= 0.0 ? span(k * x.lo + c, k * x.hi + c) : span(k * x.hi + c, k * x.lo + c);
}
Range clamped(const Range& x, double low, double high) {
    return Range{std::min(std::max(x.lo, low), high), std::min(std::max(x.hi, low), high), x.number};
}

// The ranges of the registers a stage reads, by PS_REGISTER number (read_register): 0 zero, 1 and 2 the stage
// constants, 3 the fog colour, 4 and 5 v0 and v1, 8-11 the textures, 12 and 13 r0 and r1, 14 and 15 the final
// combiner's v1r0 and ef (zero in a general stage); 6 and 7 read zero.
struct RegisterRange {
    Range rgb, alpha;
};
using ValueRanges = std::array<RegisterRange, 16>;

ValueRanges initial_ranges(const CombinerKey& key) {
    ValueRanges registers{};   // [0, 0]: zero, the reserved registers, r1, v1r0 and ef
    const Range unit = span(0.0, 1.0), one = span(1.0, 1.0), zero = span(0.0, 0.0);
    registers[1] = registers[2] = {unit, unit};   // c0, c1: from_d3dcolor
    registers[3] = {unit, one};                   // vec4(fog_color.rgb, 1.0)
    registers[4] = registers[5] = {unit, unit};   // COLOR0, COLOR1
    for (uint32_t i = 0; i < 4; ++i) {            // textures_source
        const uint32_t mode = key.words[kTextureModes + i];
        RegisterRange& texture = registers[8 + i];
        if (mode == 4) texture = {span(0.0, 1.0, false), span(0.0, 1.0, false)};   // clamp(uv), a NaN passes
        else if (mode == 0) texture = {zero, one};
        else if ((key.words[kTextures] & (1u << i)) == 0) texture = {one, one};
        else texture = {unit, unit};
    }
    registers[12] = {zero, key.words[kTextureModes] == 0 ? one : registers[8].alpha};   // r0 = (0, 0, 0, tex0.a)
    return registers;
}

// mapped_input with the range of its input, and the range of its output in `out`: the max or the clamp is left out
// where the range makes it the identity.
std::string mapped_input_in_range(const std::string& value, uint32_t mapping, const Range& x, Range& out) {
    const bool non_negative = x.within(0.0, std::numeric_limits<double>::infinity());
    const Range positive = Range{std::max(x.lo, 0.0), std::max(x.hi, 0.0), x.number};
    const std::string kept = non_negative ? value : "max(" + value + ", 0.0)";
    switch (mapping) {
        case 0: out = positive; return kept;
        case 1: {
            out = affine(clamped(x, 0.0, 1.0), -1.0, 1.0);
            out.number = x.number;
            return x.within(0.0, 1.0) ? "(1.0 - " + value + ")" : "(1.0 - clamp(" + value + ", 0.0, 1.0))";
        }
        case 2: out = affine(positive, 2.0, -1.0); return "(2.0 * " + kept + " - 1.0)";
        case 3: out = affine(positive, -2.0, 1.0); return "(-2.0 * " + kept + " + 1.0)";
        case 4: out = affine(positive, 1.0, -0.5); return "(" + kept + " - 0.5)";
        case 5: out = affine(positive, -1.0, 0.5); return "(-" + kept + " + 0.5)";
        case 6: out = x; return value;
        default: out = affine(x, -1.0, 0.0); return "(-" + value + ")";
    }
}

// One input of a stage: its text, and with `ranges` (NativeCg) its range in `range`.
std::string input_in_range(uint32_t byte, bool alpha, uint32_t stage, uint32_t flags, const ValueRanges& ranges,
                           Range& range) {
    const std::string reg = "(" + read_register(byte & 15, stage, flags) + ")";
    const bool alpha_component = (byte & 16) != 0;
    const std::string component = alpha ? (alpha_component ? ".a" : ".b") : (alpha_component ? ".aaa" : ".rgb");
    const RegisterRange& source = ranges[byte & 15];
    return mapped_input_in_range(reg + component, (byte >> 5) & 7, alpha_component ? source.alpha : source.rgb, range);
}

// mapped_output with the range of its input: the output mapping, then clamp(x, -1, 1), or only its bound the range can
// reach, or nothing.
std::string mapped_output_in_range(std::string value, uint32_t mapping, const Range& x, Range& out) {
    switch (mapping) {
        case 1: value = "(" + value + " - 0.5)"; out = affine(x, 1.0, -0.5); break;
        case 2: value = "(" + value + " * 2.0)"; out = affine(x, 2.0, 0.0); break;
        case 3: value = "((" + value + " - 0.5) * 2.0)"; out = affine(affine(x, 1.0, -0.5), 2.0, 0.0); break;
        case 4: value = "(" + value + " * 4.0)"; out = affine(x, 4.0, 0.0); break;
        case 6: value = "(" + value + " / 2.0)"; out = affine(x, 0.5, 0.0); break;
        default: out = x; break;
    }
    const bool above = out.within(-1.0, std::numeric_limits<double>::infinity());
    const bool below = out.within(-std::numeric_limits<double>::infinity(), 1.0);
    const Range result = Range{clamped(out, -1.0, 1.0).lo, clamped(out, -1.0, 1.0).hi, out.number};
    std::string text;
    if (above && below) text = value;
    else if (above) text = "min(" + value + ", 1.0)";
    else if (below) text = "max(" + value + ", -1.0)";
    else text = "clamp(" + value + ", -1.0, 1.0)";
    out = result;
    return text;
}

// A + B where A = X * Y and B = Z * (1 - X): the lerp of the combiner's LERP idiom, X, Y and Z in [0, 1], X itself in
// one product (identity mapping) and 1 - X in the other (the inverting mapping) of the same register and component. Its
// sum is in [0, 1]: with x = X, fl(x * y) <= x and fl(fl(1 - x) * z) <= fl(1 - x) <= 1 - x + 2^-25 (1 - x is exact for
// x >= 0.5 and rounds by half an ulp of [0.5, 1) below), so the exact sum is at most 1 + 2^-25, which rounds to 1, with
// separate roundings or a fused multiply-add. `bytes` are a, b, c, d; `mapped` their ranges after the mappings.
bool lerp_in_unit_range(const uint32_t bytes[4], const Range mapped[4], const ValueRanges& ranges) {
    const auto source_range = [&](uint32_t byte) {
        const RegisterRange& source = ranges[byte & 15];
        return (byte & 16) ? source.alpha : source.rgb;
    };
    const auto identity = [](uint32_t byte) { const uint32_t mapping = (byte >> 5) & 7; return mapping == 0 || mapping == 6; };
    const auto inverted = [](uint32_t byte) { return ((byte >> 5) & 7) == 1; };
    for (int first = 0; first < 2; ++first) {           // X in the AB product (index first), or in CD (first + 2)
        for (int swap = 0; swap < 2; ++swap) {
            const int x = swap ? 2 + first : first;      // X's index
            const int x_other = swap ? 2 + (1 - first) : 1 - first;
            for (int second = 0; second < 2; ++second) {
                const int y = swap ? second : 2 + second;  // 1 - X's index, in the other product
                const int y_other = swap ? 1 - second : 2 + (1 - second);
                if (!identity(bytes[x]) || !inverted(bytes[y]) || (bytes[x] & 31) != (bytes[y] & 31)) continue;
                if (!source_range(bytes[x]).within(0.0, 1.0)) continue;
                if (mapped[x_other].within(0.0, 1.0) && mapped[y_other].within(0.0, 1.0)) return true;
            }
        }
    }
    return false;
}

std::string mapped_output(std::string value, uint32_t mapping) {
    switch (mapping) {
        case 1: value = "(" + value + " - 0.5)"; break;
        case 2: value = "(" + value + " * 2.0)"; break;
        case 3: value = "((" + value + " - 0.5) * 2.0)"; break;
        case 4: value = "(" + value + " * 4.0)"; break;
        case 6: value = "(" + value + " / 2.0)"; break;
        default: break; // Undefined output mappings retain identity (M5 §2.1).
    }
    return "clamp(" + value + ", -1.0, 1.0)";
}

void write_rgb(std::string& out, uint32_t dest, const std::string& value, bool blue_to_alpha) {
    const std::string reg = reg_name(dest);
    if (reg.empty()) return; // Writes to read-only/reserved destinations are dropped (M5 §2.1).
    out += "    " + reg + ".rgb = " + value + ";\n";
    if (blue_to_alpha) out += "    " + reg + ".a = " + value + ".b;\n";
}
void write_alpha(std::string& out, uint32_t dest, const std::string& value) {
    const std::string reg = reg_name(dest);
    if (!reg.empty()) out += "    " + reg + ".a = " + value + ";\n";
}

// `ranges` is null for the GLSL and LegacyCg text, which keep every clamp; the NativeCg passes the registers' ranges,
// which the stage's writes update.
void stage_source(std::string& out, const CombinerKey& key, uint32_t stage, ValueRanges* ranges = nullptr) {
    const uint32_t flags = key.words[kFlags];
    const uint32_t rgb_in = key.words[stage * 4], rgb_out = key.words[stage * 4 + 1];
    const uint32_t alpha_in = key.words[stage * 4 + 2], alpha_out = key.words[stage * 4 + 3];
    const uint32_t rgb_flags = rgb_out >> 12, alpha_flags = alpha_out >> 12;
    out += "  {\n";
    if ((rgb_flags | alpha_flags) & 4) {
        out += "    bool selected_cd = ";
        out += flags & kCombinerMuxMsb ? "value_r0.a >= 0.5;\n"
            : "mod(floor(clamp(value_r0.a, 0.0, 1.0) * 255.0 + 0.5), 2.0) != 0.0;\n";
    }
    const char* const components[] = {"a", "b", "c", "d"};
    uint32_t rgb_bytes[4], alpha_bytes[4];
    Range rgb_ranges[4], alpha_ranges[4];
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t shift = 24 - i * 8;
        rgb_bytes[i] = (rgb_in >> shift) & 255;
        alpha_bytes[i] = (alpha_in >> shift) & 255;
        const std::string rgb = ranges ? input_in_range(rgb_bytes[i], false, stage, flags, *ranges, rgb_ranges[i])
                                       : input(rgb_bytes[i], false, stage, flags);
        const std::string alpha = ranges ? input_in_range(alpha_bytes[i], true, stage, flags, *ranges, alpha_ranges[i])
                                         : input(alpha_bytes[i], true, stage, flags);
        out += "    vec3 rgb_" + std::string(components[i]) + " = " + rgb + ";\n";
        out += "    float alpha_" + std::string(components[i]) + " = " + alpha + ";\n";
    }
    out += (rgb_flags & 2) ? "    vec3 rgb_ab = vec3(dot(rgb_a, rgb_b));\n" : "    vec3 rgb_ab = rgb_a * rgb_b;\n";
    out += (rgb_flags & 1) ? "    vec3 rgb_cd = vec3(dot(rgb_c, rgb_d));\n" : "    vec3 rgb_cd = rgb_c * rgb_d;\n";
    out += (rgb_flags & 4) ? "    vec3 rgb_sum = selected_cd ? rgb_cd : rgb_ab;\n" : "    vec3 rgb_sum = rgb_ab + rgb_cd;\n";
    out += "    float alpha_ab = alpha_a * alpha_b;\n    float alpha_cd = alpha_c * alpha_d;\n";
    out += (alpha_flags & 4) ? "    float alpha_sum = selected_cd ? alpha_cd : alpha_ab;\n" : "    float alpha_sum = alpha_ab + alpha_cd;\n";
    // The ranges of the products and sums (NativeCg): a DOT is three products added.
    Range rgb_results[3], alpha_results[3];   // ab, cd, sum
    if (ranges) {
        const Range rgb_ab = product_of(rgb_ranges[0], rgb_ranges[1]), rgb_cd = product_of(rgb_ranges[2], rgb_ranges[3]);
        rgb_results[0] = (rgb_flags & 2) ? sum_of(sum_of(rgb_ab, rgb_ab), rgb_ab) : rgb_ab;
        rgb_results[1] = (rgb_flags & 1) ? sum_of(sum_of(rgb_cd, rgb_cd), rgb_cd) : rgb_cd;
        if (rgb_flags & 4) rgb_results[2] = union_of(rgb_results[0], rgb_results[1]);
        else if ((rgb_flags & 3) == 0 && lerp_in_unit_range(rgb_bytes, rgb_ranges, *ranges)) rgb_results[2] = span(0.0, 1.0);
        else rgb_results[2] = sum_of(rgb_results[0], rgb_results[1]);
        alpha_results[0] = product_of(alpha_ranges[0], alpha_ranges[1]);
        alpha_results[1] = product_of(alpha_ranges[2], alpha_ranges[3]);
        if (alpha_flags & 4) alpha_results[2] = union_of(alpha_results[0], alpha_results[1]);
        else if (lerp_in_unit_range(alpha_bytes, alpha_ranges, *ranges)) alpha_results[2] = span(0.0, 1.0);
        else alpha_results[2] = sum_of(alpha_results[0], alpha_results[1]);
    }
    Range rgb_outputs[3], alpha_outputs[3];
    const char* const names[] = {"ab", "cd", "sum"};
    for (int i = 0; i < 3; ++i) {
        const std::string suffix(names[i]);
        const std::string rgb = ranges ? mapped_output_in_range("rgb_" + suffix, (rgb_flags >> 3) & 7, rgb_results[i], rgb_outputs[i])
                                       : mapped_output("rgb_" + suffix, (rgb_flags >> 3) & 7);
        const std::string alpha = ranges ? mapped_output_in_range("alpha_" + suffix, (alpha_flags >> 3) & 7, alpha_results[i], alpha_outputs[i])
                                         : mapped_output("alpha_" + suffix, (alpha_flags >> 3) & 7);
        out += "    vec3 rgb_" + suffix + "_out = " + rgb + ";\n";
        out += "    float alpha_" + suffix + "_out = " + alpha + ";\n";
    }
    // Both halves above read pre-stage state. Apply AB, CD, sum RGB writes,
    // then alpha writes; alpha wins over blue-to-alpha (M5 §2.1, CPU run_stage).
    write_rgb(out, (rgb_out >> 4) & 15, "rgb_ab_out", (rgb_flags & 128) != 0);
    write_rgb(out, rgb_out & 15, "rgb_cd_out", (rgb_flags & 64) != 0);
    write_rgb(out, (rgb_out >> 8) & 15, "rgb_sum_out", false);
    write_alpha(out, (alpha_out >> 4) & 15, "alpha_ab_out");
    write_alpha(out, alpha_out & 15, "alpha_cd_out");
    write_alpha(out, (alpha_out >> 8) & 15, "alpha_sum_out");
    out += "  }\n";
    if (ranges) {
        // The same writes, in the same order, on the ranges: a register write_rgb or write_alpha names (reg_name).
        const auto write = [&](uint32_t dest, bool alpha, const Range& range) {
            if (!reg_name(dest).empty()) (alpha ? (*ranges)[dest].alpha : (*ranges)[dest].rgb) = range;
        };
        write((rgb_out >> 4) & 15, false, rgb_outputs[0]);
        if (rgb_flags & 128) write((rgb_out >> 4) & 15, true, rgb_outputs[0]);
        write(rgb_out & 15, false, rgb_outputs[1]);
        if (rgb_flags & 64) write(rgb_out & 15, true, rgb_outputs[1]);
        write((rgb_out >> 8) & 15, false, rgb_outputs[2]);
        write((alpha_out >> 4) & 15, true, alpha_outputs[0]);
        write(alpha_out & 15, true, alpha_outputs[1]);
        write((alpha_out >> 8) & 15, true, alpha_outputs[2]);
    }
}

// Individual numeric uniforms avoid optimized array lengths on ES drivers
// and Vita's bare-name-only parameter lookup (driver note §2, M16-D2).
const char kHeader[] = R"GLSL(#version 100
#ifdef GL_ES
precision highp float;
#endif
varying vec4 frag_diffuse;
varying vec4 frag_specular;
varying vec4 frag_uv0;
varying vec4 frag_uv1;
varying vec4 frag_uv2;
varying vec4 frag_uv3;
uniform sampler2D stage_texture0;
uniform sampler2D stage_texture1;
uniform sampler2D stage_texture2;
uniform sampler2D stage_texture3;
uniform vec4 lod_bias;
uniform vec4 stage_c0_0, stage_c0_1, stage_c0_2, stage_c0_3;
uniform vec4 stage_c0_4, stage_c0_5, stage_c0_6, stage_c0_7;
uniform vec4 stage_c1_0, stage_c1_1, stage_c1_2, stage_c1_3;
uniform vec4 stage_c1_4, stage_c1_5, stage_c1_6, stage_c1_7;
uniform vec4 final_c0;
uniform vec4 final_c1;
uniform vec4 fog_color;
uniform vec4 bump_0, bump_1, bump_2, bump_3;
)GLSL";

bool is_cg(CombinerDialect dialect) { return dialect != CombinerDialect::GlslEs; }

// Mirror addressing of a LINEAR colour target, folded in the shader (spec M17-D7): u' = 1 - |2 * frac(u / 2) - 1|. The
// samples then use CLAMP and the hardware filter, which for a one-level image takes the taps and weights MIRROR would.
const char kMirrorFoldCg[] = R"CG(float mirror_fold(float coordinate) {
  return 1.0 - abs(frac(coordinate * 0.5) * 2.0 - 1.0);
}
)CG";

void textures_source(std::string& out, const CombinerKey& key, CombinerDialect dialect, const NativeCgInterface* cg) {
    bool has_bump = false;
    for (size_t i = 0; i < 4; ++i) has_bump |= key.words[kTextureModes + i] == 6;
    if (has_bump) {
        // Signed byte conversion and bump order follow M5 §2.1/§2.2.
        out += R"GLSL(float signed_byte(float value) {
  float byte_value = floor(clamp(value, 0.0, 1.0) * 255.0 + 0.5);
  return byte_value >= 128.0 ? (byte_value - 256.0) / 127.0 : byte_value / 127.0;
}
vec2 bump_offset(vec4 previous, vec4 coefficients) {
  float du = signed_byte(previous.b);
  float dv = signed_byte(previous.g);
  return vec2(coefficients.x * du + coefficients.z * dv,
              coefficients.y * du + coefficients.w * dv);
}
)GLSL";
    }
    if (dialect == CombinerDialect::NativeCg) {
        for (unsigned i = 0; i < 4; ++i) {
            const uint32_t mode = key.words[kTextureModes + i];
            const bool sampled = (mode == 1 || mode == 2 || mode == 6) && (key.words[kTextures] & (1u << i)) != 0;
            if (sampled && (cg->reads[i].fold_u || cg->reads[i].fold_v)) { out += kMirrorFoldCg; break; }
        }
        // Every read is unconditional: an unbound stage binds the 1x1 white texture (M17-D9).
        out += "float4 main(float4 frag_diffuse : COLOR0, float4 frag_specular : COLOR1,\n"
               "  float4 frag_uv0 : TEXCOORD0, float4 frag_uv1 : TEXCOORD1,\n"
               "  float4 frag_uv2 : TEXCOORD2, float4 frag_uv3 : TEXCOORD3) : COLOR0 {\n";
    } else if (dialect == CombinerDialect::LegacyCg) {
        out += gxm::kSamplingCg;
        for (unsigned i=0;i<4;++i) {
            const auto mode=key.words[kTextureModes+i];
            if ((mode!=1 && mode!=2 && mode!=6) || !(key.words[kTextures] & (1u<<i))) continue;
            const auto index=number(i), sample="native_sampling_"+index, texture="stage_texture"+index;
            out += "uniform vec4 "+sample+", native_filters_"+index+", native_addressing_"+index+";\n";
            out += "vec4 native_sample_"+index+"(vec2 uv) {\n";
            out += "  if ("+sample+".w == 0.0) return vec4(1.0);\n";
            out += "  if ("+sample+".z == 0.0) return tex2D<float4>("+texture+", uv);\n";
            out += "  return gxm_sample("+texture+", uv, "+sample+", native_filters_"+index+", native_addressing_"+index+");\n}\n";
        }
        out += "float4 main(float4 frag_diffuse : COLOR0, float4 frag_specular : COLOR1,\n"
               "  float4 frag_uv0 : TEXCOORD0, float4 frag_uv1 : TEXCOORD1,\n"
               "  float4 frag_uv2 : TEXCOORD2, float4 frag_uv3 : TEXCOORD3) : COLOR0 {\n";
    } else out += "void main() {\n";
    const char* const components[] = {"x", "y", "z", "w"};
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t mode = key.words[kTextureModes + i];
        const std::string index = number(i), tex = "value_tex" + index, uv = "frag_uv" + index;
        if (mode == 4) {
            out += "  vec4 " + tex + " = clamp(" + uv + ", 0.0, 1.0);\n";
        } else if (mode == 0) {
            out += "  vec4 " + tex + " = vec4(0.0, 0.0, 0.0, 1.0);\n";
        } else if ((key.words[kTextures] & (1u << i)) == 0) {
            out += "  vec4 " + tex + " = vec4(1.0);\n"; // Generic backend binds its opaque-white fallback texture.
        } else {
            // The Cg dialects ignore these two bits: NativeCg takes its own from the program key (below), LegacyCg has none.
            const uint32_t bit = 1u << i;
            const bool native = dialect == CombinerDialect::NativeCg;
            // NativeCg takes its bits from the program key's reads (M17-D10); the CombinerKey's own stay unused there.
            const bool unit_q = native ? cg->reads[i].unit_q : dialect == CombinerDialect::GlslEs && (key.unit_q & bit) != 0;
            const bool lod_free = dialect == CombinerDialect::GlslEs && (key.lod_free & bit) != 0;
            // PROJECT2D divides by w, w = 0 counting as 1 (M5 §2.1). With unit_q, w is 1 at every vertex
            // (direct_reads.h), and the varying is read as it arrives so the read can be non-dependent.
            std::string coords = unit_q ? uv + ".xy" : uv + ".xy / (" + uv + ".w == 0.0 ? 1.0 : " + uv + ".w)";
            if (mode == 6 && i != 0) {
                uint32_t previous = 0;
                if (i == 2) previous = ((key.words[kFlags] >> 16) & 15) == 1 ? 1 : 0;
                if (i == 3) {
                    const uint32_t selected = (key.words[kFlags] >> 20) & 15;
                    previous = selected == 2 ? 2 : (selected == 1 ? 1 : 0);
                }
                coords = uv + ".xy + bump_offset(value_tex" + number(previous) + ", bump_" + index + ")";
            }
            // Stage zero's generic BUMPENVMAP path retains projected coords;
            // only later stages receive offsets (combiners.frag.glsl main).
            // An LOD-free stage omits the bias argument: GLSL ES's texture2D without a bias is the same lookup as
            // with a bias of 0, and lod_free promises the bias cannot change the result (direct_reads.h).
            const std::string bias = lod_free ? "" : std::string(", lod_bias.") + components[i];
            if (dialect == CombinerDialect::NativeCg) {
                const NativeCgStageRead& read = cg->reads[i];
                // A folded coordinate is computed, so the read is a dependent one (M17-D8); name the coordinates.
                const bool fold = read.fold_u || read.fold_v;
                std::string uv_name = coords;
                if (fold) {
                    uv_name = "sample_uv" + index;
                    out += "  vec2 " + uv_name + " = " + coords + ";\n";
                    if (read.fold_u) out += "  " + uv_name + ".x = mirror_fold(" + uv_name + ".x);\n";
                    if (read.fold_v) out += "  " + uv_name + ".y = mirror_fold(" + uv_name + ".y);\n";
                }
                // tex2Dbias takes the bias in the fourth coordinate; the bias is the stage's uniform lane (M17-D6).
                // Every other bias form is a plain tex2D: the bias is 0, or it is in the control word.
                out += "  vec4 " + tex + " = " + (read.shader_bias
                    ? "tex2Dbias(stage_texture" + index + ", vec4(" + uv_name + ", 0.0, lod_bias_" + index + "));\n"
                    : "tex2D(stage_texture" + index + ", " + uv_name + ");\n");
            } else if (dialect == CombinerDialect::LegacyCg)
                out += "  vec4 "+tex+" = native_sample_"+index+"("+coords+");\n";
            else
            out += "  vec4 " + tex + " = texture2D(stage_texture" + index + ", " + coords + bias + ");\n";
        }
    }
}

} // namespace

std::string native_cg_alpha_test(CompareFunc compare, const std::string& alpha) {
    std::string keep;
    switch (compare) {
        case CompareFunc::Always: return {};
        case CompareFunc::Never:
        case CompareFunc::Greater:
        case CompareFunc::GreaterEqual: keep = alpha + " >= alpha_threshold"; break;
        case CompareFunc::Less:
        case CompareFunc::LessEqual: keep = alpha + " < alpha_threshold"; break;
        case CompareFunc::Equal: keep = alpha + " >= alpha_threshold.x && " + alpha + " < alpha_threshold.y"; break;
        case CompareFunc::NotEqual: keep = alpha + " < alpha_threshold.x || " + alpha + " >= alpha_threshold.y"; break;
    }
    return "  if (" + keep + ") {} else discard;\n";
}

uint16_t native_cg_alpha_threshold_bytes(CompareFunc compare) {
    if (compare == CompareFunc::Always) return 0;
    return compare == CompareFunc::Equal || compare == CompareFunc::NotEqual ? 8 : 4;
}

namespace {
void final_source(std::string& out, const CombinerKey& key, CombinerDialect dialect, const ValueRanges* ranges = nullptr) {
    const uint32_t abcd = key.words[kFinalAbcd], efg = key.words[kFinalEfg], flags = key.words[kFlags];
    // NativeCg: the final colour's range when there is no final combiner (r0, or r0 plus v1's colour).
    Range final_range = unknown_range();
    if (ranges && abcd == 0 && efg == 0) {
        const RegisterRange& r0 = (*ranges)[12];
        final_range = union_of(flags & kCombinerSpecular ? sum_of(r0.rgb, (*ranges)[5].rgb) : r0.rgb, r0.alpha);
    }
    if (abcd == 0 && efg == 0) {
        out += flags & kCombinerSpecular ? "  vec4 final_value = vec4(value_r0.rgb + value_v1.rgb, value_r0.a);\n"
                                        : "  vec4 final_value = value_r0;\n";
    } else {
        out += "  vec3 final_e = " + input((efg >> 24) & 255, false, 8, flags) + ";\n";
        out += "  vec3 final_f = " + input((efg >> 16) & 255, false, 8, flags) + ";\n";
        out += "  value_ef = final_e * final_f;\n";
        const std::string v1 = efg & 64 ? "(1.0 - value_v1.rgb)" : "value_v1.rgb";
        const std::string r0 = efg & 32 ? "(1.0 - value_r0.rgb)" : "value_r0.rgb";
        const std::string sum = v1 + " + " + r0;
        out += "  value_v1r0 = " + ((efg & 128) ? "clamp(" + sum + ", 0.0, 1.0)" : sum) + ";\n";
        const char* const names[] = {"a", "b", "c", "d"};
        for (uint32_t i = 0; i < 4; ++i)
            out += "  vec3 final_" + std::string(names[i]) + " = " + input((abcd >> (24 - i * 8)) & 255, false, 8, flags) + ";\n";
        out += "  float final_g = " + input((efg >> 8) & 255, true, 8, flags) + ";\n";
        out += "  vec4 final_value = vec4(final_d + mix(final_c, final_b, final_a), final_g);\n";
    }
    // The final clamp to [0, 1], or the half of it the range can reach, or nothing (NativeCg).
    if (final_range.within(0.0, 1.0)) out += "  vec4 color = final_value;\n";
    else if (final_range.within(0.0, std::numeric_limits<double>::infinity())) out += "  vec4 color = min(final_value, 1.0);\n";
    else out += "  vec4 color = clamp(final_value, 0.0, 1.0);\n";
    const uint32_t alpha = key.words[kAlpha];
    if (dialect == CombinerDialect::NativeCg) {
        // One compare against the CPU's exact threshold (native_cg_alpha_test); validate_key bounded the compare.
        out += native_cg_alpha_test(CompareFunc(alpha), "color.a");
    } else if (alpha == uint32_t(CompareFunc::Never)) {
        // Strict psp2cgc rejects a statically unconditional discard (D8210)
        // and any required return after it (D6203). The native binding always
        // writes zero to alpha_test.x; retain that uniform-controlled kill.
        out += is_cg(dialect) ? "  if (alpha_test.x == 0.0) discard;\n"
                              : "  discard;\n";
    } else if (alpha != uint32_t(CompareFunc::Always)) {
        const char* const comparisons[] = {"", "<", "==", "<=", ">", "!=", ">=", ""};
        out += "  float alpha_value = floor(color.a * 255.0 + 0.5);\n";
        out += "  float alpha_reference = floor(alpha_test.y * 255.0 + 0.5);\n";
        out += "  if (!(alpha_value " + std::string(comparisons[alpha]) + " alpha_reference)) discard;\n";
    }
    out += is_cg(dialect) ? "  return color;\n}\n" : "  gl_FragColor = color;\n}\n";
}
std::string native_vocabulary(const std::string& source) {
    std::string out;
    for (size_t at=0;at<source.size();) {
        if (!std::isalpha(static_cast<unsigned char>(source[at])) && source[at]!='_') {
            out+=source[at++]; continue;
        }
        const auto start=at++;
        while (at<source.size() && (std::isalnum(static_cast<unsigned char>(source[at])) || source[at]=='_')) ++at;
        auto token=source.substr(start,at-start);
        if (token=="vec2") token="float2";
        else if (token=="vec3") token="float3";
        else if (token=="vec4") token="float4";
        else if (token=="mix") token="lerp";
        // M5 LSB mux first rounds clamped alpha to a nonnegative byte.
        // GLSL mod and Cg fmod agree for that domain and positive divisor 2.
        else if (token=="mod") token="fmod";
        out+=token;
    }
    return out;
}
bool validate_key(const CombinerKey& key, std::string& reason) {
    if (key.words[kStageCount] > 8) { reason = "more than eight combiner stages"; return false; }
    if (key.words[kAlpha] > uint32_t(CompareFunc::Always)) { reason = "unknown alpha comparison"; return false; }
    for (size_t i = 0; i < 4; ++i) {
        const uint32_t mode = key.words[kTextureModes + i];
        if (mode != 0 && mode != 1 && mode != 2 && mode != 4 && mode != 6) {
            reason = "unsupported texture mode " + number(mode); return false;
        }
    }
    return true;
}

// Everything after the texture reads: the input registers, the general stages and the final combiner.
void emit_registers_and_stages(std::string& out, const CombinerKey& key, CombinerDialect dialect) {
    // NativeCg follows the registers' ranges to leave out the clamps they make identities; the other dialects keep
    // every clamp, byte for byte.
    ValueRanges ranges = initial_ranges(key);
    ValueRanges* const tracked = dialect == CombinerDialect::NativeCg ? &ranges : nullptr;
    out += "  vec4 value_v0 = frag_diffuse;\n  vec4 value_v1 = frag_specular;\n";
    out += "  vec4 value_r0 = vec4(0.0, 0.0, 0.0, ";
    out += key.words[kTextureModes] == 0 ? "1.0);\n" : "value_tex0.a);\n";
    out += "  vec4 value_r1 = vec4(0.0);\n  vec3 value_ef = vec3(0.0);\n  vec3 value_v1r0 = vec3(0.0);\n";
    for (uint32_t i = 0; i < key.words[kStageCount]; ++i) stage_source(out, key, i, tracked);
    final_source(out, key, dialect, tracked);
}
} // namespace

CombinerKey make_combiner_key(const DrawCall& draw) {
    CombinerKey key;
    for (size_t i = 0; i < 8; ++i) {
        key.words[4 * i] = draw.combiner.rgb_inputs[i];
        key.words[4 * i + 1] = draw.combiner.rgb_outputs[i];
        key.words[4 * i + 2] = draw.combiner.alpha_inputs[i];
        key.words[4 * i + 3] = draw.combiner.alpha_outputs[i];
    }
    key.words[kFinalAbcd] = draw.combiner.final_abcd;
    key.words[kFinalEfg] = draw.combiner.final_efg;
    key.words[kStageCount] = draw.combiner.stage_count;
    key.words[kFlags] = draw.combiner.flags;
    for (size_t i = 0; i < 4; ++i) key.words[kTextureModes + i] = draw.combiner.texture_modes[i];
    key.words[kTextures] = draw.program.combiner_textures;
    key.words[kAlpha] = uint32_t(draw.program.alpha_test);
    return key;
}

void set_direct_reads(CombinerKey& key, uint8_t lod_free, uint8_t unit_q) {
    uint8_t sampled = 0, projected = 0;
    for (uint32_t i = 0; i < 4; ++i) {
        // textures_source samples modes PROJECT2D (1), PROJECT3D (2) and BUMPENVMAP (6) when the stage has a texture.
        const uint32_t mode = key.words[kTextureModes + i];
        if ((mode != 1 && mode != 2 && mode != 6) || (key.words[kTextures] & (1u << i)) == 0) continue;
        sampled = uint8_t(sampled | (1u << i));
        // BUMPENVMAP after stage 0 offsets its coordinates without the divide; stage 0's samples as PROJECT2D.
        if (mode != 6 || i == 0) projected = uint8_t(projected | (1u << i));
    }
    key.lod_free = uint8_t(lod_free & sampled);
    key.unit_q = uint8_t(unit_q & projected);
}

namespace {
// ---- the native Cg program's uniform block (spec M17-D6) ----

// The name of a numeric uniform some combiner source can read, or false for any other token. The set is closed: these
// are the names read_register, textures_source and final_source write.
bool is_combiner_uniform_name(const std::string& token) {
    if (token == "final_c0" || token == "final_c1" || token == "fog_color" || token == "alpha_test" ||
        token == "alpha_threshold")
        return true;
    for (const char* prefix : {"stage_c0_", "stage_c1_", "bump_", "lod_bias_"}) {
        const std::string head(prefix);
        if (token.size() <= head.size() || token.compare(0, head.size(), head) != 0) continue;
        bool digits = true;
        for (size_t at = head.size(); at < token.size(); ++at) digits = digits && std::isdigit(static_cast<unsigned char>(token[at]));
        if (digits) return true;
    }
    return false;
}

std::set<std::string> uniforms_read(const std::string& body) {
    std::set<std::string> names;
    for (size_t at = 0; at < body.size();) {
        if (!std::isalpha(static_cast<unsigned char>(body[at])) && body[at] != '_') { ++at; continue; }
        const size_t start = at++;
        while (at < body.size() && (std::isalnum(static_cast<unsigned char>(body[at])) || body[at] == '_')) ++at;
        const std::string token = body.substr(start, at - start);
        if (is_combiner_uniform_name(token)) names.insert(token);
    }
    return names;
}

// One register_buffer block, BUFFER[0], declared in layout order. psp2cgc allocates a user buffer's uniforms in
// declaration order, never strips them, and starts a float vector on a 64-bit boundary and a float on a 32-bit one (SDK
// libgxm programming guide, "Uniforms"); psp2shaderperf shows the offsets of a compiled block in words. The LOD-bias
// lanes sit at register + 4 * stage, so a stage that does not bias leaves a one-word gap, which a placeholder float
// fills: the next lane then lands where the CPU writes it.
bool uniform_block(const NativeCgInterface& interface_, std::string& out, std::string& reason) {
    if (interface_.fields.empty()) return true;
    out += "#pragma register_buffer BUFFER[0]\n";
    size_t cursor = 0, pads = 0;
    for (const NativeCgField& field : interface_.fields) {
        if (field.size != 16 && field.size != 8 && field.size != 4) {
            reason = "field " + field.name + " has size " + number(field.size);
            return false;
        }
        if (field.offset < cursor || field.offset % 4 != 0 || (field.size != 4 && field.offset % 8 != 0)) {
            reason = "field " + field.name + " at offset " + number(field.offset) + " is not placeable after offset " + number(uint32_t(cursor));
            return false;
        }
        for (; cursor < field.offset; cursor += 4) out += "uniform float lod_pad_" + number(uint32_t(pads++)) + " : BUFFER[0];\n";
        const char* const type = field.size == 16 ? "float4 " : field.size == 8 ? "float2 " : "float ";
        out += std::string("uniform ") + type + field.name + " : BUFFER[0];\n";
        cursor += field.size;
    }
    return true;
}
} // namespace

bool build_native_cg_combiner(const CombinerKey& key, const NativeCgInterface& interface_, std::string& source,
                              std::string& reason) {
    source.clear(); reason.clear();
    if (!validate_key(key, reason)) return false;
    std::string declarations;
    if (!uniform_block(interface_, declarations, reason)) return false;
    // Sampler slots are explicit even after dead-code removal.
    for (unsigned i = 0; i < 4; ++i)
        declarations += "uniform sampler2D stage_texture" + number(i) + " : TEXUNIT" + number(i) + ";\n";

    std::string body;
    textures_source(body, key, CombinerDialect::NativeCg, &interface_);
    emit_registers_and_stages(body, key, CombinerDialect::NativeCg);
    body = native_vocabulary(body);

    // The block and the program must agree exactly (see the header).
    const std::set<std::string> read = uniforms_read(body);
    std::set<std::string> declared;
    for (const NativeCgField& field : interface_.fields) declared.insert(field.name);
    for (const std::string& name : read)
        if (declared.count(name) == 0) { reason = "the program reads " + name + ", which the uniform block lacks"; return false; }
    for (const std::string& name : declared)
        if (read.count(name) == 0) { reason = "the uniform block declares " + name + ", which the program never reads"; return false; }

    source = declarations + body;
    return true;
}

bool build_combiner_source(const CombinerKey& key, std::string& source, std::string& reason, CombinerDialect dialect) {
    source.clear(); reason.clear();
    if (dialect == CombinerDialect::NativeCg) {
        reason = "the native Cg dialect needs the program key's read bits and uniform layout: use build_native_cg_combiner";
        return false;
    }
    if (!validate_key(key, reason)) return false;
    source = kHeader;
    if (dialect == CombinerDialect::LegacyCg) {
        // Omit GL precision/varying declarations; native entry semantics carry
        // the inputs. Sampler slots are explicit even after dead-code removal.
        source=source.substr(source.find("uniform sampler2D"));
        for (unsigned i=0;i<4;++i) {
            const auto declaration="uniform sampler2D stage_texture"+number(i);
            source.insert(source.find(declaration)+declaration.size()," : TEXUNIT"+number(i));
        }
    }
    if (key.words[kAlpha] != uint32_t(CompareFunc::Always)) source += "uniform vec4 alpha_test;\n";
    textures_source(source, key, dialect, nullptr);
    emit_registers_and_stages(source, key, dialect);
    if (dialect == CombinerDialect::LegacyCg) source=native_vocabulary(source);
    return true;
}
} // namespace rhi::gles2
