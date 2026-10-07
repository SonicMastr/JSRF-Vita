#include "gles2/program_inputs.h"

namespace rhi::gles2 {
namespace {

// The 4-byte word's bytes, the most significant first: an input word holds A in bits 24-31 and D in bits 0-7.
void bytes_of(uint32_t word, float out[4]) {
    out[0] = float((word >> 24) & 0xFF);
    out[1] = float((word >> 16) & 0xFF);
    out[2] = float((word >> 8) & 0xFF);
    out[3] = float(word & 0xFF);
}

// An output word's fields (spec M5 §2.1): CD destination in bits 0-3, AB destination in 4-7, sum destination in 8-11,
// flags in 12-19.
void output_fields(uint32_t word, float out[4]) {
    out[0] = float(word & 0xF);
    out[1] = float((word >> 4) & 0xF);
    out[2] = float((word >> 8) & 0xF);
    out[3] = float((word >> 12) & 0xFF);
}

float flag(uint32_t flags, uint32_t bit) {
    return (flags & bit) != 0 ? 1.0f : 0.0f;
}

}  // namespace

VertexKeyInputs vertex_key_inputs(const detail::VertexKeyUniforms& key) {
    return VertexKeyInputs{
        {float(key.vertex_mode), float(key.lighting), float(key.tex_source[0]), float(key.tex_source[1])},
        {float(key.tex_matrix[0]), float(key.tex_matrix[1]), float(key.diffuse_bgra), float(key.specular_bgra)}};
}

StageInputs stage_inputs(const detail::PixelKeyUniforms& key, const PixelUniforms& pixel) {
    StageInputs in{};
    for (int stage = 0; stage < 2; ++stage) {
        for (int i = 0; i < 4; ++i) {
            in.color[stage][i] = float(key.stage_color[stage][i]);
            in.alpha[stage][i] = float(key.stage_alpha[stage][i]);
        }
    }
    in.alpha_test[0] = float(key.alpha_test[0]);
    in.alpha_test[1] = pixel.alpha_ref;
    return in;
}

void lod_bias_inputs(const DrawCall& draw, float bias[4]) {
    for (int stage = 0; stage < 4; ++stage) bias[stage] = draw.textures[stage].sampler.lod_bias;
}

CombinerInputs combiner_inputs(const CombinerUniforms& combiner) {
    CombinerInputs in{};
    for (int stage = 0; stage < 8; ++stage) {
        bytes_of(combiner.rgb_inputs[stage], in.rgb_inputs[stage]);
        bytes_of(combiner.alpha_inputs[stage], in.alpha_inputs[stage]);
        output_fields(combiner.rgb_outputs[stage], in.rgb_outputs[stage]);
        output_fields(combiner.alpha_outputs[stage], in.alpha_outputs[stage]);
    }
    bytes_of(combiner.final_abcd, in.final_abcd);
    bytes_of(combiner.final_efg, in.final_efg);
    const uint32_t flags = combiner.flags;
    in.settings[0] = float(combiner.stage_count);
    in.settings[1] = flag(flags, kCombinerMuxMsb);
    in.settings[2] = flag(flags, kCombinerUniqueC0);
    in.settings[3] = flag(flags, kCombinerUniqueC1);
    in.extras[0] = flag(flags, kCombinerSpecular);
    in.extras[1] = float((flags >> 16) & 0xF);   // PSInputTexture's stage 2 field, kept in the flags word (draw_types.h)
    in.extras[2] = float((flags >> 20) & 0xF);
    in.extras[3] = combiner.final_abcd != 0 || combiner.final_efg != 0 ? 1.0f : 0.0f;
    for (int stage = 0; stage < 4; ++stage) in.texture_modes[stage] = float(combiner.texture_modes[stage]);
    return in;
}

}  // namespace rhi::gles2
