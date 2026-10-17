#include "gles2/direct_reads.h"

#include <xshader/xshader.h>

#include "gles2/gl_formats.h"

namespace rhi::gles2 {

bool lod_bias_irrelevant(const Sampler& sampler, bool whole_chain) {
    // Exactly the filters TextureStore::apply_sampler gives the texture.
    const gl::GLenum min = gl_min_filter(sampler, whole_chain);
    const bool samples_mipmaps = min != gl::LINEAR && min != gl::NEAREST;
    return !samples_mipmaps && min == gl_mag_filter(sampler);
}

uint8_t lod_free_stages(const DrawCall& draw, const std::function<int(TextureId)>& whole_chain) {
    uint8_t mask = 0;
    for (int stage = 0; stage < 4; ++stage) {
        const TextureBinding& binding = draw.textures[stage];
        bool lod_free = binding.sampler.lod_bias == 0.0f;   // -0.0 too: a zero bias is no bias
        if (!lod_free && binding.texture == 0) lod_free = true;  // the white fallback: one level, NEAREST both ways
        if (!lod_free) {
            // The filters the texture carries when the draw runs: those of the last stage that binds it.
            const Sampler* last = &binding.sampler;
            for (int later = stage + 1; later < 4; ++later)
                if (draw.textures[later].texture == binding.texture) last = &draw.textures[later].sampler;
            const int whole = whole_chain(binding.texture);
            lod_free = whole >= 0 && lod_bias_irrelevant(*last, whole != 0);
        }
        if (lod_free) mask = uint8_t(mask | (1u << stage));
    }
    return mask;
}

uint8_t unwritten_texture_w(const xshader::Program& program) {
    uint8_t written = 0;
    for (const xshader::Instruction& ins : program.code) {
        // Output masks use the NV2A bit order, x = 8 ... w = 1 (xshader.h).
        if (ins.output < xshader::Output::T0 || ins.output > xshader::Output::T3 || (ins.output_mask & 1) == 0)
            continue;
        written = uint8_t(written | (1u << (unsigned(ins.output) - unsigned(xshader::Output::T0))));
    }
    return uint8_t(~written & 15u);
}

}  // namespace rhi::gles2
