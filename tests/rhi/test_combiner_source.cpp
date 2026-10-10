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
