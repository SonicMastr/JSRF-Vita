#include "gles2/stage_source.h"
#include "gles2/combiner_source.h"

namespace rhi::gles2 {
namespace {
std::string argument(uint8_t value, const std::string& texel) {
    if (value == uint8_t(StageArg::Texture)) return texel;
    if (value == uint8_t(StageArg::Current)) return "current";
    return "frag_diffuse";
}
// `blend` is the dialect's linear interpolation: GLSL's mix, Cg's lerp (the same arithmetic, spec M17-D9 "Stages").
std::string operation(uint8_t op, uint8_t arg1, uint8_t arg2, const std::string& texel, const char* blend) {
    const auto first = argument(arg1, texel), second = argument(arg2, texel);
    if (op == uint8_t(StageOp::SelectArg1)) return first;
    if (op == uint8_t(StageOp::SelectArg2)) return second;
    if (op == uint8_t(StageOp::Modulate)) return "(" + first + " * " + second + ")";
    return std::string(blend) + "(" + second + ", " + first + ", " + texel + ".a)";
}
// The NativeCg form of one stage (spec M17-D9 "Stages"; cycle tuning). The GLSL computes the colour and the alpha
// halves as two lanes, `stage_rgb` and `stage_a`, from the old CURRENT. On the USSE the four lanes are one vector
// operation when the halves are the same operation, so the Cg writes:
//   - the same operation and arguments on both halves: `current = <op>;`, one float4 expression;
//   - MODULATE of the colour with CURRENT, the alpha passed through (alpha op Disable, or a SELECT of CURRENT):
//     `current = current * float4(<other>.rgb, 1.0);` (the alpha times 1.0 is the alpha; a product's operands
//     commute exactly);
//   - anything else: `current = float4(<colour op>.rgb, <alpha op>.a);`, both halves read from the old CURRENT.
// Every lane is the same IEEE operation on the same operands as the GLSL's.
std::string native_stage(const uint8_t* stage, const std::string& texel) {
    const std::string colour = operation(stage[0], stage[1], stage[2], texel, "lerp");
    const uint8_t current = uint8_t(StageArg::Current);
    const bool alpha_disabled = stage[3] == uint8_t(StageOp::Disable);
    if (!alpha_disabled && stage[0] == stage[3] && stage[1] == stage[4] && stage[2] == stage[5])
        return "  current = " + colour + ";\n";
    const bool alpha_passed = alpha_disabled || (stage[3] == uint8_t(StageOp::SelectArg1) && stage[4] == current) ||
                              (stage[3] == uint8_t(StageOp::SelectArg2) && stage[5] == current);
    if (alpha_passed && stage[0] == uint8_t(StageOp::Modulate) && (stage[1] == current || stage[2] == current)) {
        const std::string other = argument(stage[1] == current ? stage[2] : stage[1], texel);
        return "  current = current * float4(" + other + ".rgb, 1.0);\n";
    }
    const std::string alpha = alpha_disabled ? "current.a" : operation(stage[3], stage[4], stage[5], texel, "lerp") + ".a";
    return "  current = float4(" + colour + ".rgb, " + alpha + ");\n";
}

bool reads_texture(uint8_t op, uint8_t arg1, uint8_t arg2) {
    if (op == uint8_t(StageOp::Disable)) return false;
    if (op == uint8_t(StageOp::BlendTextureAlpha)) return true;
    if (op == uint8_t(StageOp::SelectArg1)) return arg1 == uint8_t(StageArg::Texture);
    if (op == uint8_t(StageOp::SelectArg2)) return arg2 == uint8_t(StageArg::Texture);
    return arg1 == uint8_t(StageArg::Texture) || arg2 == uint8_t(StageArg::Texture);
}

// ---- NativeCg (spec M17-D6, D8, D9) ----

// Mirror folding of a LINEAR colour target's coordinate (M17-D7): u' = 1 - |2 * frac(u / 2) - 1|, which for a
// one-level image gives the taps and weights of hardware MIRROR. The Cg `frac` is x - floor(x), so it also holds
// for negative coordinates.
constexpr const char* kFoldMirrorCg =
    "float fold_mirror(float coordinate) {\n"
    "  return 1.0 - abs(2.0 * frac(coordinate * 0.5) - 1.0);\n"
    "}\n";

// The register-buffer block the program reads, checked against the fields the caller's layout supplies: the CPU writes
// the block from the same layout (uniform_plan.h), so a field the source does not read, or one it reads that is
// missing, would make the shader and the writer disagree about the bytes.
bool declare_register_buffer(std::string& source, const StageCgInputs& cg, CompareFunc alpha_compare,
                             const bool sampled[2], std::string& reason) {
    const char* const lod_bias_names[2] = {"lod_bias_0", "lod_bias_1"};
    const uint16_t alpha_bytes = native_cg_alpha_threshold_bytes(alpha_compare);
    bool seen_alpha = false, seen_lod[2] = {false, false};
    size_t cursor = 0;
    for (const StageCgField& field : cg.fields) {
        const bool alpha_field = field.name == "alpha_threshold";
        const int stage = field.name == lod_bias_names[0] ? 0 : field.name == lod_bias_names[1] ? 1 : -1;
        if (alpha_field) {
            // A float (or the float2 of Equal and NotEqual, on a 64-bit boundary) that the compare reads.
            if (alpha_bytes == 0 || seen_alpha || field.size != alpha_bytes || field.offset % field.size != 0) {
                reason = "stage register buffer: unexpected alpha_threshold field"; return false;
            }
            seen_alpha = true;
        } else if (stage >= 0) {
            if (!sampled[stage] || !cg.reads[size_t(stage)].shader_bias || seen_lod[stage] || field.size != 4 ||
                field.offset % 4 != 0) {
                reason = "stage register buffer: unexpected " + field.name + " field"; return false;
            }
            seen_lod[stage] = true;
        } else {
            reason = "stage register buffer: unknown field " + field.name; return false;
        }
        if (field.offset < cursor) { reason = "stage register buffer: fields overlap or are out of order"; return false; }
        cursor = size_t(field.offset) + field.size;
    }
    if (alpha_bytes != 0 && !seen_alpha) { reason = "stage register buffer: alpha_threshold field missing"; return false; }
    for (size_t i = 0; i < 2; ++i)
        if (sampled[i] && cg.reads[i].shader_bias && !seen_lod[i]) {
            reason = std::string("stage register buffer: ") + lod_bias_names[i] + " field missing"; return false;
        }
    if (cg.fields.empty()) return true;

    // Uniforms of a user buffer are allocated in declaration order and never dead-stripped; float vectors start on a
    // 64-bit boundary (SDK Shader Compiler User's Guide, "User-declared uniform buffers"). A gap in the layout, the
    // lanes the stages' LOD biases do not use, is filled with a scalar so every field keeps its offset.
    source += "#pragma register_buffer BUFFER[0]\n";
    cursor = 0;
    for (const StageCgField& field : cg.fields) {
        for (; cursor < field.offset; cursor += 4)
            source += "uniform float stage_pad_" + std::to_string(cursor) + " : BUFFER[0];\n";
        const char* const type = field.size == 16 ? "uniform float4 " : field.size == 8 ? "uniform float2 " : "uniform float ";
        source += type + field.name + " : BUFFER[0];\n";
        cursor = size_t(field.offset) + field.size;
    }
    return true;
}
} // namespace

StageProgramKey make_stage_key(const ProgramKey& program) {
    StageProgramKey key;
    for (size_t i = 0; i < 2; ++i) {
        const auto& stage = program.stages[i];
        const size_t base = 6 * i;
        key.values[base] = uint8_t(stage.color_op);
        key.values[base + 1] = uint8_t(stage.color_arg1);
        key.values[base + 2] = uint8_t(stage.color_arg2);
        key.values[base + 3] = uint8_t(stage.alpha_op);
        key.values[base + 4] = uint8_t(stage.alpha_arg1);
        key.values[base + 5] = uint8_t(stage.alpha_arg2);
    }
    key.values[12] = uint8_t(program.alpha_test);
    return key;
}

void set_direct_reads(StageProgramKey& key, uint8_t lod_free) {
    // The stages build_stage_source samples: the active chain up to the first Disable, where an operation reads TEXTURE.
    uint8_t sampled = 0;
    for (size_t i = 0; i < 2 && key.values[6 * i] != uint8_t(StageOp::Disable); ++i) {
        const auto* stage = key.values.data() + 6 * i;
        if (reads_texture(stage[0], stage[1], stage[2]) || reads_texture(stage[3], stage[4], stage[5]))
            sampled = uint8_t(sampled | (1u << i));
    }
    key.lod_free = uint8_t(lod_free & sampled);
}

bool build_stage_source(const StageProgramKey& key, std::string& source, std::string& reason, StageDialect dialect,
                        const StageCgInputs* cg) {
    source.clear(); reason.clear();
    const bool native = dialect == StageDialect::NativeCg;
    // The GLSL words and their Cg spelling; everything else in the arithmetic is the same text.
    const char* const vec3 = native ? "float3" : "vec3", *const vec4 = native ? "float4" : "vec4";
    const char* const blend = native ? "lerp" : "mix";
    for (size_t i = 0; i < 12; ++i) {
        const uint8_t maximum = i % 3 == 0 ? uint8_t(StageOp::BlendTextureAlpha) : uint8_t(StageArg::Diffuse);
        if (key.values[i] > maximum) { reason = "unsupported stage operation or argument"; return false; }
    }
    const uint8_t alpha = key.values[12];
    if (alpha > uint8_t(CompareFunc::Always)) { reason = "unsupported stage alpha comparison"; return false; }
    if (native && !cg) { reason = "the Cg stage dialect needs its inputs"; return false; }
    bool textures[2]{};
    size_t active = 0;
    for (; active < 2 && key.values[6 * active] != uint8_t(StageOp::Disable); ++active) {
        const auto* stage = key.values.data() + 6 * active;
        textures[active] = reads_texture(stage[0], stage[1], stage[2]) || reads_texture(stage[3], stage[4], stage[5]);
    }
    if (native) {
        // Cg: the register buffer first (its pragma precedes the declarations it places), then the sampler units,
        // which are explicit so a stage keeps its unit after the compiler removes an earlier sampler.
        std::string declarations;
        if (!declare_register_buffer(declarations, *cg, CompareFunc(alpha), textures, reason)) {
            source.clear(); return false;
        }
        source = declarations;
        for (size_t i = 0; i < active; ++i)
            if (textures[i])
                source += "uniform sampler2D stage_texture" + std::to_string(i) + " : TEXUNIT" + std::to_string(i) + ";\n";
        for (size_t i = 0; i < active; ++i)
            if (textures[i] && (cg->reads[i].fold_u || cg->reads[i].fold_v)) { source += kFoldMirrorCg; break; }
        // The fragment inputs are the NativeCg combiner's (combiner_source.cpp); the compiler drops what is unread.
        source += "float4 main(float4 frag_diffuse : COLOR0, float4 frag_specular : COLOR1,\n"
                  "  float4 frag_uv0 : TEXCOORD0, float4 frag_uv1 : TEXCOORD1,\n"
                  "  float4 frag_uv2 : TEXCOORD2, float4 frag_uv3 : TEXCOORD3) : COLOR0 {\n";
    } else {
        // Keep every declaration and its order: vitaGL assigns translated Cg
        // semantics from these declarations (M16-D2a / GLES2 driver notes).
        source = R"GLSL(#version 100
#ifdef GL_ES
precision highp float;
#endif
varying vec4 frag_diffuse;
varying vec4 frag_specular;
varying vec4 frag_uv0;
varying vec4 frag_uv1;
varying vec4 frag_uv2;
varying vec4 frag_uv3;
)GLSL";
        for (size_t i = 0; i < active; ++i)
            if (textures[i]) source += "uniform sampler2D stage_texture" + std::to_string(i) + ";\n";
    }
    // An LOD-free stage (direct_reads.h) samples without the bias; declare it only for a stage that still reads it.
    const bool biased[2] = {textures[0] && (key.lod_free & 1u) == 0, textures[1] && (key.lod_free & 2u) == 0};
    if (!native) {
        if (biased[0] || biased[1]) source += "uniform vec4 lod_bias;\n";
        if (alpha != uint8_t(CompareFunc::Always)) source += "uniform vec4 alpha_test;\n";
        source += "void main() {\n";
    }
    source += std::string("  ") + vec4 + " current = frag_diffuse;\n";
    for (size_t i = 0; i < active; ++i) {
        const auto* stage = key.values.data() + 6 * i;
        const auto index = std::to_string(i);
        const auto texel = "texel" + index;
        if (textures[i]) {
            if (native) {
                // The read follows the key's bits (M17-D8): a direct tex2D unless the bias is not in the control word.
                // Stage coordinates are the fixed-function ones, read as .xy with no divide, as in the GLSL. A
                // Mirror target folds the coordinate in the shader and samples with CLAMP (M17-D7).
                const StageCgRead& stage_read = cg->reads[i];
                const auto uv = "frag_uv" + index;
                const auto u = stage_read.fold_u ? "fold_mirror(" + uv + ".x)" : uv + ".x";
                const auto v = stage_read.fold_v ? "fold_mirror(" + uv + ".y)" : uv + ".y";
                const bool folded = stage_read.fold_u || stage_read.fold_v;
                const auto coordinates = folded ? u + ", " + v : uv + ".xy";
                source += "  float4 " + texel + " = ";
                if (stage_read.shader_bias)
                    source += "tex2Dbias(stage_texture" + index + ", float4(" + coordinates + ", 0.0, lod_bias_" + index + "));\n";
                else
                    source += "tex2D<float4>(stage_texture" + index + ", " +
                              (folded ? "float2(" + coordinates + ")" : coordinates) + ");\n";
            } else {
                // Without the bias argument the read is the varying as it arrives, which the SGX can prefetch (M16-D2b).
                const std::string bias = biased[i] ? std::string(", lod_bias.") + (i == 0 ? "x" : "y") : "";
                source += "  vec4 " + texel + " = texture2D(stage_texture" + index + ", frag_uv" + index + ".xy" + bias + ");\n";
            }
        }
        if (native) { source += native_stage(stage, texel); continue; }
        // Both halves read the old CURRENT; assigning RGB first would corrupt
        // the alpha operation's CURRENT input (stages.frag.glsl run_stage).
        source += "  {\n    " + std::string(vec3) + " stage_rgb = " + operation(stage[0], stage[1], stage[2], texel, blend) + ".rgb;\n";
        const auto alpha_value = stage[3] == uint8_t(StageOp::Disable) ? "current.a" :
            operation(stage[3], stage[4], stage[5], texel, blend) + ".a";
        source += "    float stage_a = " + alpha_value + ";\n    current = " + vec4 + "(stage_rgb, stage_a);\n  }\n";
    }
    if (native) {
        // No clamp: it is the identity on every value a stage program computes. Its inputs lie in [0, 1]: unorm texels
        // (RGBA8, BC1, BC2 and colour targets, M17-D7) and a COLOR0 the parameter buffer stores as unsigned char4 (SDK
        // graphics guide section 5.5), and MODULATE (fl(x*y) <= fl(1*1)), SELECT and BLENDTEXTUREALPHA's lerp (at most
        // 1 + 2^-25 before rounding) keep a value in [0, 1]. An interpolated COLOR0 a few ulps outside [0, 1] changes no
        // colour byte, and no alpha-test decision: the thresholds are -1, values in (0, 1] and 2, so an alpha in
        // (-1, 0) or (1, 2) is decided as the clamped 0 or 1 would be. One compare against the CPU's exact threshold
        // (combiner_source.h, native_cg_alpha_test).
        source += native_cg_alpha_test(CompareFunc(alpha), "current.a");
        source += "  return current;\n}\n";
        return true;
    }
    source += std::string("  ") + vec4 + " color = clamp(current, 0.0, 1.0);\n";
    if (alpha == uint8_t(CompareFunc::Never)) {
        // A static unconditional discard is rejected by psp2cgc (D8210).
        // The current-draw upload writes the Never selector (zero), preserving
        // the kill while retaining a valid Cg return through vitaGL.
        source += "  if (alpha_test.x == 0.0) discard;\n";
    } else if (alpha != uint8_t(CompareFunc::Always)) {
        const char* const comparisons[] = {"", "<", "==", "<=", ">", "!=", ">=", ""};
        source += "  float alpha_value = floor(color.a * 255.0 + 0.5);\n";
        source += "  float alpha_reference = floor(alpha_test.y * 255.0 + 0.5);\n";
        source += "  if (!(alpha_value " + std::string(comparisons[alpha]) + " alpha_reference)) discard;\n";
    }
    source += "  gl_FragColor = color;\n}\n";
    return true;
}
} // namespace rhi::gles2
