#include <doctest/doctest.h>
#include "gles2/combiner_source.h"

TEST_CASE("combiner source: numeric uniforms do not change structural identity") {
    rhi::DrawCall first;
    first.program.combiners = true;
    first.combiner.stage_count = 1;
    const auto key = rhi::gles2::make_combiner_key(first);
    auto second = first;
    second.combiner.c0[0][0] = 0.7f;
    second.combiner.c1[7][3] = 0.3f;
    second.combiner.final_c0[2] = 0.9f;
    second.combiner.fog_color[1] = 0.1f;
    second.combiner.bump[3][2] = 0.2f;
    second.textures[0].sampler.lod_bias = 1.5f;
    second.pixel_uniforms.alpha_ref = 0.6f;
    CHECK(rhi::gles2::make_combiner_key(second) == key);
}

TEST_CASE("combiner source: every structural field separates cache identity") {
    rhi::DrawCall original;
    original.program.combiners = true;
    const auto key = rhi::gles2::make_combiner_key(original);
    for (int stage = 0; stage < 8; ++stage) {
        auto changed = original;
        changed.combiner.rgb_inputs[stage] = 0x04010000;
        CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
        changed = original;
        changed.combiner.rgb_outputs[stage] = 0x00000C00;
        CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
        changed = original;
        changed.combiner.alpha_inputs[stage] = 0x14100000;
        CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
        changed = original;
        changed.combiner.alpha_outputs[stage] = 0x00000C00;
        CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
    }
    auto changed = original;
    changed.combiner.final_abcd = 0x04010000;
    CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
    changed = original; changed.combiner.final_efg = 0x00001400;
    CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
    changed = original; changed.combiner.stage_count = 1;
    CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
    changed = original; changed.combiner.flags = rhi::kCombinerMuxMsb | (1u << 16);
    CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
    for (int stage = 0; stage < 4; ++stage) {
        changed = original; changed.combiner.texture_modes[stage] = 1;
        CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
    }
    changed = original; changed.program.combiner_textures = 1;
    CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
    changed = original; changed.program.alpha_test = rhi::CompareFunc::Less;
    CHECK_FALSE(rhi::gles2::make_combiner_key(changed) == key);
}

TEST_CASE("combiner source: unsupported state has a reason and no partial shader") {
    rhi::DrawCall draw;
    draw.combiner.stage_count = 9;
    std::string source = "stale", reason;
    CHECK_FALSE(rhi::gles2::build_combiner_source(rhi::gles2::make_combiner_key(draw), source, reason));
    CHECK(source.empty());
    CHECK_FALSE(reason.empty());
    draw.combiner.stage_count = 1;
    draw.combiner.texture_modes[2] = 31;
    CHECK_FALSE(rhi::gles2::build_combiner_source(rhi::gles2::make_combiner_key(draw), source, reason));
    CHECK(source.empty());
    CHECK_FALSE(reason.empty());
}

TEST_CASE("combiner source: always alpha omits discard and direct stages need no configuration uniforms") {
    rhi::DrawCall draw;
    draw.combiner.stage_count = 2;
    draw.combiner.rgb_inputs[0] = 0x04200000; // diffuse times unsigned-inverted ZERO (=one)
    draw.combiner.rgb_outputs[0] = 0x00000C00;
    std::string source, reason;
    REQUIRE(rhi::gles2::build_combiner_source(rhi::gles2::make_combiner_key(draw), source, reason));
    CHECK(reason.empty());
    CHECK(source.find("discard") == std::string::npos);
    CHECK(source.find("uniform vec4 rgb_inputs") == std::string::npos);
    CHECK(source.find("for (") == std::string::npos);
    draw.program.alpha_test = rhi::CompareFunc::Greater;
    REQUIRE(rhi::gles2::build_combiner_source(rhi::gles2::make_combiner_key(draw), source, reason));
    CHECK(source.find("discard") != std::string::npos);
}

// ---- Non-dependent reads (spec M16-D2b, gles2/direct_reads.h) ----

namespace {
// One PROJECT2D stage 0 with a texture, its value into R0: the shape of the game's textured combiner stages.
rhi::DrawCall textured_combiner(uint32_t mode = 1) {
    rhi::DrawCall draw;
    draw.program.combiners = true;
    draw.program.combiner_textures = 1;
    draw.combiner.texture_modes[0] = mode;
    draw.combiner.stage_count = 1;
    draw.combiner.rgb_inputs[0] = 0x08200000;
    draw.combiner.rgb_outputs[0] = 0x00000C00;
    return draw;
}
std::string combiner_source(const rhi::gles2::CombinerKey& key,
                            rhi::gles2::CombinerDialect dialect = rhi::gles2::CombinerDialect::GlslEs) {
    std::string source, reason;
    REQUIRE_MESSAGE(rhi::gles2::build_combiner_source(key, source, reason, dialect), reason);
    return source;
}
}  // namespace

TEST_CASE("combiner source: without direct-read bits a stage keeps its bias and its projective divide") {
    // The source every build emitted before M16-D2b, and still emits with JSRF_GLES2_NONDEPENDENT_READS OFF.
    const auto source = combiner_source(rhi::gles2::make_combiner_key(textured_combiner()));
    CHECK(source.find("texture2D(stage_texture0, frag_uv0.xy / (frag_uv0.w == 0.0 ? 1.0 : frag_uv0.w), lod_bias.x);") !=
          std::string::npos);
}

TEST_CASE("combiner source: an LOD-free unit-q stage reads its varying as it arrives") {
    auto key = rhi::gles2::make_combiner_key(textured_combiner());
    rhi::gles2::set_direct_reads(key, 1, 1);
    CHECK(combiner_source(key).find("vec4 value_tex0 = texture2D(stage_texture0, frag_uv0.xy);") != std::string::npos);
    // Each bit removes only its own operation.
    rhi::gles2::set_direct_reads(key, 1, 0);
    CHECK(combiner_source(key).find(
        "texture2D(stage_texture0, frag_uv0.xy / (frag_uv0.w == 0.0 ? 1.0 : frag_uv0.w));") != std::string::npos);
    rhi::gles2::set_direct_reads(key, 0, 1);
    CHECK(combiner_source(key).find("texture2D(stage_texture0, frag_uv0.xy, lod_bias.x);") != std::string::npos);
}

TEST_CASE("combiner source: direct-read bits are structural and kept only for stages that sample or divide") {
    const auto plain = rhi::gles2::make_combiner_key(textured_combiner());
    auto lod_free = plain, unit_q = plain;
    rhi::gles2::set_direct_reads(lod_free, 1, 0);
    rhi::gles2::set_direct_reads(unit_q, 0, 1);
    // A draw whose bias or w matters can never find a program built without them.
    CHECK_FALSE(lod_free == plain);
    CHECK_FALSE(unit_q == plain);
    CHECK_FALSE(lod_free == unit_q);
    // Bits of stages with no texture, or no sampling mode, are dropped so equal programs keep equal keys.
    auto unsampled = plain;
    rhi::gles2::set_direct_reads(unsampled, 14, 14);
    CHECK(unsampled == plain);
    auto passthru = rhi::gles2::make_combiner_key(textured_combiner(4));
    const auto passthru_plain = passthru;
    rhi::gles2::set_direct_reads(passthru, 15, 15);
    CHECK(passthru == passthru_plain);
    // BUMPENVMAP after stage 0 samples without the divide: only its bias bit is kept.
    auto bump_draw = textured_combiner();
    bump_draw.program.combiner_textures = 3;
    bump_draw.combiner.texture_modes[1] = 6;
    auto bump = rhi::gles2::make_combiner_key(bump_draw);
    rhi::gles2::set_direct_reads(bump, 3, 3);
    CHECK(bump.lod_free == 3);
    CHECK(bump.unit_q == 1);
    const auto source = combiner_source(bump);
    CHECK(source.find("texture2D(stage_texture1, frag_uv1.xy + bump_offset(value_tex0, bump_1));") != std::string::npos);
    // Stage 0's BUMPENVMAP samples as PROJECT2D (M5 §2.1), so it divides and keeps its unit_q bit.
    auto bump0 = rhi::gles2::make_combiner_key(textured_combiner(6));
    rhi::gles2::set_direct_reads(bump0, 1, 1);
    CHECK(bump0.unit_q == 1);
}

TEST_CASE("combiner source: the native Cg dialect ignores direct-read bits and the GXM words are unchanged") {
    const auto plain = rhi::gles2::make_combiner_key(textured_combiner());
    auto direct = plain;
    rhi::gles2::set_direct_reads(direct, 15, 15);
    CHECK(direct.words == plain.words);
    CHECK(combiner_source(direct, rhi::gles2::CombinerDialect::NativeCg) ==
          combiner_source(plain, rhi::gles2::CombinerDialect::NativeCg));
}
