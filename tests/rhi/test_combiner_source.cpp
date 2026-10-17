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


// ---- The native Cg dialect (spec M17-D6, D8, D9; plan Task 16) ----

namespace {
using rhi::gles2::NativeCgField;
using rhi::gles2::NativeCgInterface;

NativeCgField float4_field(const char* name, uint16_t offset) { return {name, offset, 16}; }
NativeCgField float_field(const char* name, uint16_t offset) { return {name, offset, 4}; }

// A textured stage whose output is the texture times the stage constant c0: it reads stage_c0_0 and the texture.
rhi::DrawCall tinted_texture(uint32_t mode = 1) {
    auto draw = textured_combiner(mode);
    draw.combiner.rgb_inputs[0] = 0x08010000;   // r0.rgb = tex0 * c0
    return draw;
}

std::string native_cg(const rhi::gles2::CombinerKey& key, const NativeCgInterface& block) {
    std::string source, reason;
    REQUIRE_MESSAGE(rhi::gles2::build_native_cg_combiner(key, block, source, reason), reason);
    return source;
}
}  // namespace

TEST_CASE("NativeCg emits direct tex2D for unit_q and control-word-bias stages") {
    const auto key = rhi::gles2::make_combiner_key(tinted_texture());
    NativeCgInterface block;
    block.fields = {float4_field("stage_c0_0", 0)};
    block.reads[0].unit_q = true;   // shader_bias stays false: the bias is dropped or in the control word
    const auto source = native_cg(key, block);
    CHECK(source.find("tex2D(stage_texture0, frag_uv0.xy)") != std::string::npos);
    CHECK(source.find("gxm_sample") == std::string::npos);
    CHECK(source.find("native_sampling") == std::string::npos);
    CHECK(source.find("tex2Dbias") == std::string::npos);
    CHECK(source.find("tex2Dproj") == std::string::npos);
    CHECK(source.find("lod_bias") == std::string::npos);
}

TEST_CASE("NativeCg divides by w itself unless the stage is unit_q, because tex2Dproj does not map w = 0 to 1") {
    const auto key = rhi::gles2::make_combiner_key(tinted_texture());
    NativeCgInterface block;
    block.fields = {float4_field("stage_c0_0", 0)};
    const auto source = native_cg(key, block);
    CHECK(source.find("tex2D(stage_texture0, frag_uv0.xy / (frag_uv0.w == 0.0 ? 1.0 : frag_uv0.w))") !=
          std::string::npos);
    CHECK(source.find("tex2Dproj") == std::string::npos);
}

TEST_CASE("NativeCg keeps tex2Dbias for a shader-bias stage") {
    const auto key = rhi::gles2::make_combiner_key(tinted_texture());
    NativeCgInterface block;
    block.fields = {float4_field("stage_c0_0", 0), float_field("lod_bias_0", 16)};
    block.reads[0].unit_q = true;
    block.reads[0].shader_bias = true;
    const auto source = native_cg(key, block);
    CHECK(source.find("tex2Dbias(stage_texture0, float4(frag_uv0.xy, 0.0, lod_bias_0))") != std::string::npos);
    CHECK(source.find("uniform float lod_bias_0 : BUFFER[0];") != std::string::npos);
}

TEST_CASE("NativeCg declares only the layout's fields in a register_buffer block, in order and at their offsets") {
    // A shader-bias read of stage 2 only: lanes 0 and 1 of the shared bias register are gaps the block must pad, so
    // lod_bias_2 lands at register + 8 where the CPU writes it (uniform_plan.cpp).
    auto draw = tinted_texture();
    draw.program.combiner_textures = 4;
    draw.combiner.texture_modes[0] = 0;
    draw.combiner.texture_modes[2] = 1;
    draw.combiner.rgb_inputs[0] = 0x0A010000;   // tex2 * c0
    draw.program.alpha_test = rhi::CompareFunc::Greater;
    const auto key = rhi::gles2::make_combiner_key(draw);
    NativeCgInterface block;
    block.fields = {float4_field("stage_c0_0", 0), float_field("alpha_threshold", 16), float_field("lod_bias_2", 28)};
    block.reads[2].shader_bias = true;
    const auto source = native_cg(key, block);
    const auto pragma = source.find("#pragma register_buffer BUFFER[0]");
    const auto c0 = source.find("uniform float4 stage_c0_0 : BUFFER[0];");
    const auto alpha = source.find("uniform float alpha_threshold : BUFFER[0];");
    const auto pad0 = source.find("uniform float lod_pad_0 : BUFFER[0];");
    const auto pad1 = source.find("uniform float lod_pad_1 : BUFFER[0];");
    const auto bias = source.find("uniform float lod_bias_2 : BUFFER[0];");
    REQUIRE(pragma != std::string::npos);
    CHECK(pragma < c0);
    CHECK(c0 < alpha);
    CHECK(alpha < pad0);
    CHECK(pad0 < pad1);
    CHECK(pad1 < bias);
    CHECK(source.find("lod_pad_2") == std::string::npos);
    // No other numeric uniform.
    CHECK(source.find("final_c0") == std::string::npos);
    CHECK(source.find("fog_color") == std::string::npos);
    // The four samplers keep their explicit units.
    for (int unit = 0; unit < 4; ++unit)
        CHECK(source.find("uniform sampler2D stage_texture" + std::to_string(unit) + " : TEXUNIT" +
                          std::to_string(unit) + ";") != std::string::npos);
}

TEST_CASE("NativeCg refuses a block that differs from what the program reads") {
    const auto key = rhi::gles2::make_combiner_key(tinted_texture());
    std::string source, reason;
    NativeCgInterface missing;   // the program reads stage_c0_0
    CHECK_FALSE(rhi::gles2::build_native_cg_combiner(key, missing, source, reason));
    CHECK(source.empty());
    CHECK(reason.find("stage_c0_0") != std::string::npos);
    NativeCgInterface extra;
    extra.fields = {float4_field("stage_c0_0", 0), float4_field("fog_color", 16)};
    CHECK_FALSE(rhi::gles2::build_native_cg_combiner(key, extra, source, reason));
    CHECK(reason.find("fog_color") != std::string::npos);
    NativeCgInterface unplaceable;   // a float4 must start on a 64-bit boundary
    unplaceable.fields = {float_field("lod_bias_0", 0), float4_field("stage_c0_0", 4)};
    CHECK_FALSE(rhi::gles2::build_native_cg_combiner(key, unplaceable, source, reason));
    CHECK(reason.find("stage_c0_0") != std::string::npos);
}

TEST_CASE("NativeCg folds Mirror for target stages") {
    const auto key = rhi::gles2::make_combiner_key(tinted_texture());
    NativeCgInterface block;
    block.fields = {float4_field("stage_c0_0", 0)};
    block.reads[0].fold_u = true;
    auto source = native_cg(key, block);
    CHECK(source.find("float mirror_fold(float coordinate)") != std::string::npos);
    CHECK(source.find("1.0 - abs(frac(coordinate * 0.5) * 2.0 - 1.0)") != std::string::npos);
    CHECK(source.find("sample_uv0.x = mirror_fold(sample_uv0.x);") != std::string::npos);
    CHECK(source.find("sample_uv0.y = mirror_fold") == std::string::npos);
    CHECK(source.find("tex2D(stage_texture0, sample_uv0)") != std::string::npos);
    block.reads[0].fold_v = true;
    source = native_cg(key, block);
    CHECK(source.find("sample_uv0.y = mirror_fold(sample_uv0.y);") != std::string::npos);
    // A stage that does not fold carries neither the helper nor the statements.
    block.reads[0] = {};
    source = native_cg(key, block);
    CHECK(source.find("mirror_fold") == std::string::npos);
}

TEST_CASE("NativeCg folds the coordinates a bump stage computed") {
    auto draw = textured_combiner(1);
    draw.program.combiner_textures = 3;
    draw.combiner.texture_modes[1] = 6;
    draw.combiner.rgb_inputs[0] = 0x09010000;   // tex1 * c0
    const auto key = rhi::gles2::make_combiner_key(draw);
    NativeCgInterface block;
    block.fields = {float4_field("stage_c0_0", 0), float4_field("bump_1", 16)};
    block.reads[1].fold_v = true;
    const auto source = native_cg(key, block);
    CHECK(source.find("sample_uv1 = frag_uv1.xy + bump_offset(value_tex0, bump_1);") != std::string::npos);
    CHECK(source.find("sample_uv1.y = mirror_fold(sample_uv1.y);") != std::string::npos);
}

TEST_CASE("NativeCg: a stage without a bound texture costs no read and no block") {
    auto draw = textured_combiner();
    draw.program.combiner_textures = 0;   // the stage has a mode but no texture: the generic backend's white
    NativeCgInterface block;
    const auto source = native_cg(rhi::gles2::make_combiner_key(draw), block);
    CHECK(source.find("tex2D") == std::string::npos);
    CHECK(source.find("#pragma") == std::string::npos);
}

TEST_CASE("the legacy diagnostic Cg keeps its software sampler and the plain entry refuses NativeCg") {
    const auto key = rhi::gles2::make_combiner_key(textured_combiner());
    const auto legacy = combiner_source(key, rhi::gles2::CombinerDialect::LegacyCg);
    CHECK(legacy.find("gxm_sample(") != std::string::npos);
    std::string source, reason;
    CHECK_FALSE(rhi::gles2::build_combiner_source(key, source, reason, rhi::gles2::CombinerDialect::NativeCg));
    CHECK(source.empty());
    CHECK(reason.find("build_native_cg_combiner") != std::string::npos);
}

TEST_CASE("NativeCg: read bits of a stage the program does not sample change nothing") {
    // Stage 0 is a mode-0 stage with no read: its fold and bias bits cannot reach the source, so the helper is absent.
    const auto key = rhi::gles2::make_combiner_key(tinted_texture(0));
    NativeCgInterface block;
    block.fields = {float4_field("stage_c0_0", 0)};
    const auto plain = native_cg(key, block);
    block.reads[0].fold_u = true;
    block.reads[0].unit_q = true;
    CHECK(native_cg(key, block) == plain);
    CHECK(plain.find("mirror_fold") == std::string::npos);
}
