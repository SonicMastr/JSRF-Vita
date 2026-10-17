// Which stages of a direct GLES2 program may read their texture varying directly (spec M16-D2b, gles2/direct_reads.h).
#include <doctest/doctest.h>
#include <xshader/xshader.h>

#include "gles2/direct_reads.h"

namespace {
using rhi::Filter;

rhi::Sampler sampler(Filter min, Filter mag, bool mipmaps, float lod_bias) {
    rhi::Sampler s;
    s.min = min;
    s.mag = mag;
    s.mip = Filter::Linear;
    s.mipmaps = mipmaps;
    s.lod_bias = lod_bias;
    return s;
}

// Texture 1 holds a whole mip chain, texture 2 a partial one (the game's 512x512 with 8 levels), 3 is unknown.
int whole_chain(rhi::TextureId id) {
    if (id == 1) return 1;
    if (id == 2) return 0;
    return -1;
}

xshader::Instruction output_write(xshader::Output output, uint8_t mask) {
    xshader::Instruction ins;
    ins.mac = xshader::MacOp::Mov;
    ins.output = output;
    ins.output_mask = mask;
    return ins;
}
}  // namespace

TEST_CASE("direct reads: a LOD bias matters only to mipmapped or mixed-filter sampling") {
    // Partial chains sample base-only in GLES2 (gl_min_filter), so the game's -0.8 bias changes nothing there.
    CHECK(rhi::gles2::lod_bias_irrelevant(sampler(Filter::Linear, Filter::Linear, true, -0.8f), false));
    // MIPFILTER NONE samples level 0 only, whatever the chain.
    CHECK(rhi::gles2::lod_bias_irrelevant(sampler(Filter::Linear, Filter::Linear, false, -0.8f), true));
    CHECK(rhi::gles2::lod_bias_irrelevant(sampler(Filter::Point, Filter::Point, false, 2.0f), true));
    // A whole chain with mipmapping on: the bias picks the level.
    CHECK_FALSE(rhi::gles2::lod_bias_irrelevant(sampler(Filter::Linear, Filter::Linear, true, -0.8f), true));
    // Different min and mag filters: the bias moves the switch between them (GL ES 2.0 §3.7.8).
    CHECK_FALSE(rhi::gles2::lod_bias_irrelevant(sampler(Filter::Point, Filter::Linear, false, -0.8f), false));
    CHECK_FALSE(rhi::gles2::lod_bias_irrelevant(sampler(Filter::Linear, Filter::Point, false, 0.5f), false));
}

TEST_CASE("direct reads: lod_free_stages keeps the bias wherever it can change a texel") {
    rhi::DrawCall draw;
    for (int stage = 0; stage < 4; ++stage) {
        draw.textures[stage].texture = 1;
        draw.textures[stage].sampler = sampler(Filter::Linear, Filter::Linear, true, -0.8f);
    }
    CHECK(rhi::gles2::lod_free_stages(draw, whole_chain) == 0);
    // A zero bias (either sign) is no bias, whatever the filters.
    draw.textures[0].sampler.lod_bias = 0.0f;
    draw.textures[1].sampler.lod_bias = -0.0f;
    CHECK(rhi::gles2::lod_free_stages(draw, whole_chain) == 3);
    // A partial chain samples base-only; an unknown texture keeps its bias; the white fallback (id 0) never needs it.
    draw.textures[2].texture = 2;
    draw.textures[3].texture = 3;
    CHECK(rhi::gles2::lod_free_stages(draw, whole_chain) == 7);
    draw.textures[3].texture = 0;
    CHECK(rhi::gles2::lod_free_stages(draw, whole_chain) == 15);
}

TEST_CASE("direct reads: a texture two stages share carries the later stage's filters") {
    // GLES2 keeps filters in the texture, and the backend binds stages in order (texture_store.h).
    rhi::DrawCall draw;
    draw.textures[0].texture = draw.textures[1].texture = 1;
    draw.textures[0].sampler = sampler(Filter::Linear, Filter::Linear, false, -0.8f);   // alone: bias irrelevant
    draw.textures[1].sampler = sampler(Filter::Linear, Filter::Linear, true, 0.0f);     // but this one mipmaps
    CHECK((rhi::gles2::lod_free_stages(draw, whole_chain) & 1) == 0);
    CHECK((rhi::gles2::lod_free_stages(draw, whole_chain) & 2) == 2);   // its own bias is zero
    draw.textures[1].sampler.mipmaps = false;
    CHECK((rhi::gles2::lod_free_stages(draw, whole_chain) & 1) == 1);
}

TEST_CASE("direct reads: oTn.w is known to be 1 only when no instruction writes it") {
    xshader::Program program;
    program.code = {output_write(xshader::Output::Pos, 15)};
    CHECK(rhi::gles2::unwritten_texture_w(program) == 15);
    // xy, xyz and other outputs leave w alone; a mask with w (NV2A order, w = 1) writes it.
    program.code.push_back(output_write(xshader::Output::T0, 8 | 4));
    program.code.push_back(output_write(xshader::Output::T1, 8 | 4 | 2));
    program.code.push_back(output_write(xshader::Output::D0, 15));
    CHECK(rhi::gles2::unwritten_texture_w(program) == 15);
    program.code.push_back(output_write(xshader::Output::T2, 1));
    CHECK(rhi::gles2::unwritten_texture_w(program) == (15 & ~4));
    program.code.push_back(output_write(xshader::Output::T3, 15));
    program.code.push_back(output_write(xshader::Output::T0, 15));
    CHECK(rhi::gles2::unwritten_texture_w(program) == 2);
}
