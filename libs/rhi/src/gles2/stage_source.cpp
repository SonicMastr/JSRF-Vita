#include "gles2/stage_source.h"

namespace rhi::gles2 {
namespace {
std::string argument(uint8_t value, const std::string& texel) {
    if (value == uint8_t(StageArg::Texture)) return texel;
    if (value == uint8_t(StageArg::Current)) return "current";
    return "frag_diffuse";
}
std::string operation(uint8_t op, uint8_t arg1, uint8_t arg2, const std::string& texel) {
    const auto first = argument(arg1, texel), second = argument(arg2, texel);
    if (op == uint8_t(StageOp::SelectArg1)) return first;
    if (op == uint8_t(StageOp::SelectArg2)) return second;
    if (op == uint8_t(StageOp::Modulate)) return "(" + first + " * " + second + ")";
    return "mix(" + second + ", " + first + ", " + texel + ".a)";
}
bool reads_texture(uint8_t op, uint8_t arg1, uint8_t arg2) {
    if (op == uint8_t(StageOp::Disable)) return false;
    if (op == uint8_t(StageOp::BlendTextureAlpha)) return true;
    if (op == uint8_t(StageOp::SelectArg1)) return arg1 == uint8_t(StageArg::Texture);
    if (op == uint8_t(StageOp::SelectArg2)) return arg2 == uint8_t(StageArg::Texture);
    return arg1 == uint8_t(StageArg::Texture) || arg2 == uint8_t(StageArg::Texture);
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

bool build_stage_source(const StageProgramKey& key, std::string& source, std::string& reason) {
    source.clear(); reason.clear();
    for (size_t i = 0; i < 12; ++i) {
        const uint8_t maximum = i % 3 == 0 ? uint8_t(StageOp::BlendTextureAlpha) : uint8_t(StageArg::Diffuse);
        if (key.values[i] > maximum) { reason = "unsupported stage operation or argument"; return false; }
    }
    const uint8_t alpha = key.values[12];
    if (alpha > uint8_t(CompareFunc::Always)) { reason = "unsupported stage alpha comparison"; return false; }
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
    bool textures[2]{};
    size_t active = 0;
    for (; active < 2 && key.values[6 * active] != uint8_t(StageOp::Disable); ++active) {
        const auto* stage = key.values.data() + 6 * active;
        textures[active] = reads_texture(stage[0], stage[1], stage[2]) || reads_texture(stage[3], stage[4], stage[5]);
        if (textures[active]) source += "uniform sampler2D stage_texture" + std::to_string(active) + ";\n";
    }
    // An LOD-free stage (direct_reads.h) samples without the bias; declare it only for a stage that still reads it.
    const bool biased[2] = {textures[0] && (key.lod_free & 1u) == 0, textures[1] && (key.lod_free & 2u) == 0};
    if (biased[0] || biased[1]) source += "uniform vec4 lod_bias;\n";
    if (alpha != uint8_t(CompareFunc::Always)) source += "uniform vec4 alpha_test;\n";
    source += "void main() {\n  vec4 current = frag_diffuse;\n";
    for (size_t i = 0; i < active; ++i) {
        const auto* stage = key.values.data() + 6 * i;
        const auto texel = "texel" + std::to_string(i);
        // Without the bias argument the read is the varying as it arrives, which the SGX can prefetch (M16-D2b).
        const std::string bias = biased[i] ? std::string(", lod_bias.") + (i == 0 ? "x" : "y") : "";
        if (textures[i]) source += "  vec4 " + texel + " = texture2D(stage_texture" + std::to_string(i) +
            ", frag_uv" + std::to_string(i) + ".xy" + bias + ");\n";
        // Both halves read the old CURRENT; assigning RGB first would corrupt
        // the alpha operation's CURRENT input (stages.frag.glsl run_stage).
        source += "  {\n    vec3 stage_rgb = " + operation(stage[0], stage[1], stage[2], texel) + ".rgb;\n";
        const auto alpha_value = stage[3] == uint8_t(StageOp::Disable) ? "current.a" :
            operation(stage[3], stage[4], stage[5], texel) + ".a";
        source += "    float stage_a = " + alpha_value + ";\n    current = vec4(stage_rgb, stage_a);\n  }\n";
    }
    source += "  vec4 color = clamp(current, 0.0, 1.0);\n";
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
