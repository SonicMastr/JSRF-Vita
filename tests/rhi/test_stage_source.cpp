#include <doctest/doctest.h>
#include <cctype>
#include <sstream>
#include "gles2/stage_source.h"
#include "gxm/m17/stage_cg.h"
#include "gxm/m17/uniform_plan.h"
#include "../support/psp2cgc.h"

TEST_CASE("Stage source: complete fragment identity ignores only vertex and numeric state") {
    rhi::DrawCall draw;
    const auto key = rhi::gles2::make_stage_key(draw.program);
    draw.program.vertex = rhi::VertexMode::Nv2a;
    draw.program.lighting = true; draw.program.tex_matrix[0] = true;
    draw.pixel_uniforms.alpha_ref = 0.5f; draw.textures[0].sampler.lod_bias = 2;
    CHECK(rhi::gles2::make_stage_key(draw.program) == key);
    for (size_t field = 0; field < key.values.size(); ++field) {
        auto changed = key; changed.values[field] ^= 1;
        CHECK_FALSE(changed == key);
    }
}
TEST_CASE("Stage source: malformed structural values reject without partial source") {
    auto key = rhi::gles2::make_stage_key(rhi::ProgramKey{});
    for (size_t field = 0; field < key.values.size(); ++field) {
        auto bad = key; bad.values[field] = 255;
        std::string source = "stale", reason;
        CHECK_FALSE(rhi::gles2::build_stage_source(bad, source, reason));
        CHECK(source.empty()); CHECK_FALSE(reason.empty());
    }
}

// ---- Non-dependent reads (spec M16-D2b, gles2/direct_reads.h) ----

namespace {
// Stage 0 MODULATE(TEXTURE, DIFFUSE) and stage 1 MODULATE(TEXTURE, CURRENT): the logos' two textured stages.
rhi::ProgramKey two_textured_stages() {
    rhi::ProgramKey program;
    program.stages[0] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse,
                         rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Diffuse};
    program.stages[1] = {rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Current,
                         rhi::StageOp::Modulate, rhi::StageArg::Texture, rhi::StageArg::Current};
    return program;
}
std::string stage_source(const rhi::gles2::StageProgramKey& key) {
    std::string source, reason;
    REQUIRE_MESSAGE(rhi::gles2::build_stage_source(key, source, reason), reason);
    return source;
}
}  // namespace

TEST_CASE("Stage source: without direct-read bits both stages keep their LOD bias") {
    const auto source = stage_source(rhi::gles2::make_stage_key(two_textured_stages()));
    CHECK(source.find("uniform vec4 lod_bias;") != std::string::npos);
    CHECK(source.find("texture2D(stage_texture0, frag_uv0.xy, lod_bias.x);") != std::string::npos);
    CHECK(source.find("texture2D(stage_texture1, frag_uv1.xy, lod_bias.y);") != std::string::npos);
}

TEST_CASE("Stage source: an LOD-free stage samples its varying without the bias") {
    auto key = rhi::gles2::make_stage_key(two_textured_stages());
    rhi::gles2::set_direct_reads(key, 1);
    auto source = stage_source(key);
    CHECK(source.find("vec4 texel0 = texture2D(stage_texture0, frag_uv0.xy);") != std::string::npos);
    CHECK(source.find("texture2D(stage_texture1, frag_uv1.xy, lod_bias.y);") != std::string::npos);
    rhi::gles2::set_direct_reads(key, 3);
    source = stage_source(key);
    CHECK(source.find("vec4 texel1 = texture2D(stage_texture1, frag_uv1.xy);") != std::string::npos);
    // No stage reads the bias any more, so the uniform is not declared.
    CHECK(source.find("lod_bias") == std::string::npos);
}

TEST_CASE("Stage source: the LOD-free bits are structural and kept only for sampled stages") {
    const auto plain = rhi::gles2::make_stage_key(two_textured_stages());
    auto direct = plain;
    rhi::gles2::set_direct_reads(direct, 1);
    CHECK_FALSE(direct == plain);
    // Stage 1 after a Disable, or one that reads no texture, has no sample to change.
    auto program = two_textured_stages();
    program.stages[1].color_op = rhi::StageOp::Disable;
    auto disabled = rhi::gles2::make_stage_key(program);
    const auto disabled_plain = disabled;
    rhi::gles2::set_direct_reads(disabled, 2);
    CHECK(disabled == disabled_plain);
    program = two_textured_stages();
    program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current,
                         rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current};
    auto untextured = rhi::gles2::make_stage_key(program);
    rhi::gles2::set_direct_reads(untextured, 3);
    CHECK(untextured.lod_free == 2);
}

// ---- The Cg stage dialect (spec M17-D9, plan Task 17) ----

namespace {
using rhi::CompareFunc;
using rhi::StageArg;
using rhi::StageOp;
using rhi::gxm::m17::BiasForm;
using rhi::gxm::m17::Family;
using rhi::gxm::m17::FragmentProgramKey;

constexpr StageOp kOps[] = {StageOp::Disable, StageOp::Modulate, StageOp::SelectArg1, StageOp::SelectArg2,
                            StageOp::BlendTextureAlpha};
constexpr StageArg kArgs[] = {StageArg::Texture, StageArg::Current, StageArg::Diffuse};

// A Stage-family key the way KeyDeriver writes it: the compare is both certified_alpha and values[12].
FragmentProgramKey stage_family_key(const rhi::ProgramKey& program, CompareFunc alpha = CompareFunc::Always) {
    FragmentProgramKey key;
    key.family = Family::Stage;
    key.stage = rhi::gles2::make_stage_key(program);
    key.certified_alpha = alpha;
    key.stage.values.back() = uint8_t(alpha);
    return key;
}

std::string cg_source(const FragmentProgramKey& key) {
    std::string source, reason;
    REQUIRE_MESSAGE(rhi::gxm::m17::build_native_cg_stage(key, source, reason), reason);
    CHECK(reason.empty());
    return source;
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) lines.push_back(line);
    return lines;
}

// The GLSL vocabulary in Cg's words: the only differences between the two dialects' arithmetic lines.
std::string in_cg_words(const std::string& glsl) {
    std::string out;
    for (size_t at = 0; at < glsl.size();) {
        if (!std::isalpha(static_cast<unsigned char>(glsl[at])) && glsl[at] != '_') { out += glsl[at++]; continue; }
        const size_t start = at;
        while (at < glsl.size() && (std::isalnum(static_cast<unsigned char>(glsl[at])) || glsl[at] == '_')) ++at;
        std::string word = glsl.substr(start, at - start);
        if (word == "vec2") word = "float2"; else if (word == "vec3") word = "float3";
        else if (word == "vec4") word = "float4"; else if (word == "mix") word = "lerp";
        out += word;
    }
    return out;
}

// The lines that carry the stage arithmetic and the alpha test, in order. The texture reads, the declarations and the
// entry's frame are dialect text and are compared by their own tests.
std::vector<std::string> arithmetic_lines(const std::string& source) {
    std::vector<std::string> out;
    for (const std::string& line : lines_of(source)) {
        static const char* const markers[] = {"stage_rgb", "stage_a", "current", "color", "alpha_value",
                                              "alpha_reference", "discard"};
        if (line.find("texel") != std::string::npos && line.find("= tex") != std::string::npos) continue;
        // The last line is the dialect's own: gl_FragColor in GLSL, the entry's return in Cg.
        if (line.find("gl_FragColor") != std::string::npos || line.find("return ") != std::string::npos) continue;
        for (const char* marker : markers)
            if (line.find(marker) != std::string::npos) { out.push_back(line); break; }
    }
    return out;
}

rhi::ProgramKey two_stage_program(StageOp op = StageOp::Modulate) {
    rhi::ProgramKey program;
    program.stages[0] = {op, StageArg::Texture, StageArg::Diffuse, op, StageArg::Texture, StageArg::Diffuse};
    program.stages[1] = {op, StageArg::Texture, StageArg::Current, op, StageArg::Texture, StageArg::Current};
    return program;
}
}  // namespace

TEST_CASE("Cg stage source matches GLSL arithmetic op for op") {
    size_t compared = 0;
    for (size_t stage = 0; stage < 2; ++stage)
        for (const StageOp color_op : kOps)
            for (const StageArg color1 : kArgs)
                for (const StageArg color2 : kArgs)
                    for (const StageOp alpha_op : kOps)
                        for (const StageArg alpha1 : kArgs)
                            for (const StageArg alpha2 : kArgs) {
                                // The other stage stays active and fixed, so CURRENT crosses a stage boundary.
                                rhi::ProgramKey program = two_stage_program();
                                program.stages[stage] = {color_op, color1, color2, alpha_op, alpha1, alpha2};
                                if (stage == 0 && color_op == StageOp::Disable) continue;  // stage 1 never runs
                                const auto key = stage_family_key(program);
                                std::string glsl, reason;
                                REQUIRE(rhi::gles2::build_stage_source(key.stage, glsl, reason));
                                const auto cg = cg_source(key);
                                const auto expected = arithmetic_lines(glsl), actual = arithmetic_lines(cg);
                                REQUIRE_FALSE(expected.empty());
                                REQUIRE(expected.size() == actual.size());
                                for (size_t line = 0; line < expected.size(); ++line)
                                    REQUIRE_MESSAGE(in_cg_words(expected[line]) == actual[line],
                                                    "line " << line << " of stage " << stage);
                                ++compared;
                            }
    CHECK(compared > 2000);
}

TEST_CASE("Cg stage source: the alpha test is one compare against the CPU's exact threshold") {
    // gles2::native_cg_alpha_test; the thresholds and their proof are uniform_plan's (tests/rhi/test_gxm_uniform_plan.cpp).
    const struct { CompareFunc func; const char* keep; const char* field; } comparisons[] = {
        {CompareFunc::Never, "color.a >= alpha_threshold", "uniform float alpha_threshold"},
        {CompareFunc::Less, "color.a < alpha_threshold", "uniform float alpha_threshold"},
        {CompareFunc::Equal, "color.a >= alpha_threshold.x && color.a < alpha_threshold.y", "uniform float2 alpha_threshold"},
        {CompareFunc::LessEqual, "color.a < alpha_threshold", "uniform float alpha_threshold"},
        {CompareFunc::Greater, "color.a >= alpha_threshold", "uniform float alpha_threshold"},
        {CompareFunc::NotEqual, "color.a < alpha_threshold.x || color.a >= alpha_threshold.y", "uniform float2 alpha_threshold"},
        {CompareFunc::GreaterEqual, "color.a >= alpha_threshold", "uniform float alpha_threshold"}};
    for (const auto& comparison : comparisons) {
        CAPTURE(int(comparison.func));
        const auto source = cg_source(stage_family_key(two_stage_program(), comparison.func));
        CHECK(contains(source, std::string("  if (") + comparison.keep + ") {} else discard;\n"));
        CHECK(contains(source, std::string(comparison.field) + " : BUFFER[0];"));
        CHECK_FALSE(contains(source, "alpha_value"));
        CHECK_FALSE(contains(source, "alpha_test"));
        CHECK(contains(source, "return color;"));
    }
}

TEST_CASE("Cg stage source: a certified Always program has no discard and no alpha uniform") {
    const auto source = cg_source(stage_family_key(two_stage_program(), CompareFunc::Always));
    CHECK_FALSE(contains(source, "discard"));
    CHECK_FALSE(contains(source, "alpha_test"));
    CHECK_FALSE(contains(source, "alpha_value"));
    // No numeric input at all: no buffer, no pragma.
    CHECK_FALSE(contains(source, "BUFFER"));
    CHECK_FALSE(contains(source, "register_buffer"));
}

TEST_CASE("Cg stage source: the read form follows the key's reads bits") {
    auto key = stage_family_key(two_stage_program());
    // Dropped and ControlWord: a direct read of the varying, as it arrives (non-dependent, M17-D8).
    for (const BiasForm form : {BiasForm::Dropped, BiasForm::ControlWord}) {
        key.reads[0].bias = key.reads[1].bias = form;
        const auto source = cg_source(key);
        CHECK(contains(source, "float4 texel0 = tex2D<float4>(stage_texture0, frag_uv0.xy);"));
        CHECK(contains(source, "float4 texel1 = tex2D<float4>(stage_texture1, frag_uv1.xy);"));
        CHECK_FALSE(contains(source, "lod_bias"));
        CHECK_FALSE(contains(source, "tex2Dbias"));
    }
    // ShaderBias: the exact bias in .w of tex2Dbias's float4, from the key-specialized block.
    key.reads[0].bias = BiasForm::ShaderBias;
    auto source = cg_source(key);
    CHECK(contains(source, "float4 texel0 = tex2Dbias(stage_texture0, float4(frag_uv0.xy, 0.0, lod_bias_0));"));
    CHECK(contains(source, "float4 texel1 = tex2D<float4>(stage_texture1, frag_uv1.xy);"));
    CHECK(contains(source, "uniform float lod_bias_0 : BUFFER[0];"));
    CHECK_FALSE(contains(source, "lod_bias_1"));
    // The fixed-function stage coordinates never divide by w, with or without unit_q (the GLSL reads .xy as well).
    key.reads[0].bias = BiasForm::Dropped;
    key.reads[0].unit_q = true;
    const auto unit_q = cg_source(key);
    CHECK(contains(unit_q, "tex2D<float4>(stage_texture0, frag_uv0.xy)"));
    CHECK_FALSE(contains(unit_q, "tex2Dproj"));
    CHECK_FALSE(contains(unit_q, "/ "));
    // Mirror on a colour target folds that coordinate alone (M17-D7).
    key.reads[0].unit_q = false;
    key.reads[0].fold_u = true;
    source = cg_source(key);
    CHECK(contains(source, "float fold_mirror(float coordinate)"));
    CHECK(contains(source, "tex2D<float4>(stage_texture0, float2(fold_mirror(frag_uv0.x), frag_uv0.y))"));
    key.reads[0].fold_u = false;
    key.reads[0].fold_v = true;
    CHECK(contains(cg_source(key), "tex2D<float4>(stage_texture0, float2(frag_uv0.x, fold_mirror(frag_uv0.y)))"));
    key.reads[0].fold_u = true;
    key.reads[0].bias = BiasForm::ShaderBias;
    CHECK(contains(cg_source(key), "tex2Dbias(stage_texture0, float4(fold_mirror(frag_uv0.x), "
                                   "fold_mirror(frag_uv0.y), 0.0, lod_bias_0))"));
    // Nothing folds, nothing declares the helper.
    key.reads[0] = {};
    CHECK_FALSE(contains(cg_source(key), "fold_mirror"));
    // No sampler wrapper survives from the diagnostic backend.
    CHECK_FALSE(contains(cg_source(key), "gxm_sample"));
}

TEST_CASE("Cg stage source: a stage that does not sample declares no texture, and the units keep their stage") {
    rhi::ProgramKey program;
    program.stages[0] = {StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current,
                         StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current};
    program.stages[1] = {StageOp::Modulate, StageArg::Texture, StageArg::Current,
                         StageOp::Modulate, StageArg::Texture, StageArg::Current};
    const auto source = cg_source(stage_family_key(program));
    CHECK_FALSE(contains(source, "stage_texture0"));
    CHECK(contains(source, "uniform sampler2D stage_texture1 : TEXUNIT1;"));
    CHECK(contains(source, "float4 texel1 = tex2D<float4>(stage_texture1, frag_uv1.xy);"));
    // A stage after a Disable never runs, so it is not sampled even though its operations name TEXTURE.
    program = two_stage_program();
    program.stages[0].color_op = StageOp::Disable;
    const auto cut = cg_source(stage_family_key(program));
    CHECK_FALSE(contains(cut, "stage_texture"));
}

namespace {
// The fields the Cg declares in its register buffer, in order, with the offsets the declarations imply.
struct DeclaredField { std::string name; size_t offset, size; };
std::vector<DeclaredField> declared_fields(const std::string& source) {
    std::vector<DeclaredField> fields;
    size_t offset = 0;
    for (const std::string& line : lines_of(source)) {
        size_t size = 0;
        std::string rest;
        if (line.rfind("uniform float4 ", 0) == 0) { size = 16; rest = line.substr(15); }
        else if (line.rfind("uniform float ", 0) == 0) { size = 4; rest = line.substr(14); }
        else continue;
        if (!contains(line, ": BUFFER[0];")) continue;
        fields.push_back({rest.substr(0, rest.find(' ')), offset, size});
        offset += size;
    }
    return fields;
}

void check_layout_matches(const FragmentProgramKey& key) {
    const auto source = cg_source(key);
    const auto layout = rhi::gxm::m17::fragment_layout(key);
    std::vector<DeclaredField> declared;
    for (const auto& field : declared_fields(source))
        if (field.name.rfind("stage_pad_", 0) != 0) declared.push_back(field);
    REQUIRE(declared.size() == layout.size());
    for (size_t i = 0; i < layout.size(); ++i) {
        CHECK(declared[i].name == rhi::gxm::m17::field_name(layout[i]));
        CHECK(declared[i].offset == layout[i].offset);
        CHECK(declared[i].size == layout[i].size);
    }
    // The pragma is there once, before the first declaration, exactly when the block is not empty.
    const size_t pragma = source.find("#pragma register_buffer BUFFER[0]\n");
    if (layout.empty()) { CHECK(pragma == std::string::npos); return; }
    REQUIRE(pragma != std::string::npos);
    CHECK(source.find("#pragma register_buffer", pragma + 1) == std::string::npos);
    CHECK(pragma < source.find("uniform float"));
}
}  // namespace

TEST_CASE("Cg stage source: the register buffer is exactly fragment_layout(key)") {
    auto key = stage_family_key(two_stage_program(), CompareFunc::Greater);
    check_layout_matches(key);                                     // alpha_test only
    key.reads[0].bias = BiasForm::ShaderBias;
    key.reads[1].bias = BiasForm::ShaderBias;
    check_layout_matches(key);                                     // alpha_test, lod_bias_0, lod_bias_1
    key.certified_alpha = CompareFunc::Always;
    key.stage.values.back() = uint8_t(CompareFunc::Always);
    check_layout_matches(key);                                     // lod_bias_0, lod_bias_1 only
    key.reads[0].bias = BiasForm::Dropped;
    check_layout_matches(key);                                     // lod_bias_1 alone, at byte 4
    const auto declared = declared_fields(cg_source(key));
    REQUIRE(declared.size() == 2);                                 // a one-float gap is padded so offset 4 holds
    CHECK(declared[0].name == "stage_pad_0");
    CHECK(declared[1].name == "lod_bias_1");
    CHECK(declared[1].offset == 4);
    check_layout_matches(stage_family_key(two_stage_program(), CompareFunc::Never));
    check_layout_matches(stage_family_key(two_stage_program(), CompareFunc::Always));
}

TEST_CASE("Cg stage source: inconsistent or malformed keys are rejected without partial source") {
    auto expect_rejected = [](const FragmentProgramKey& key) {
        std::string source = "stale", reason;
        CHECK_FALSE(rhi::gxm::m17::build_native_cg_stage(key, source, reason));
        CHECK(source.empty());
        CHECK_FALSE(reason.empty());
        CHECK(rhi::gxm::m17::build_native_cg_stage(key).empty());
    };
    auto key = stage_family_key(two_stage_program());
    auto bad = key;
    bad.family = Family::Combiner;
    expect_rejected(bad);
    for (size_t field = 0; field < 13; ++field) {
        bad = key;
        bad.stage.values[field] = 255;
        expect_rejected(bad);
    }
    // The certified compare must be the one the stage key carries; fragment_layout reads the key's value.
    bad = key;
    bad.certified_alpha = CompareFunc::Greater;
    expect_rejected(bad);
    // The Cg dialect needs its inputs.
    std::string source, reason;
    CHECK_FALSE(rhi::gles2::build_stage_source(key.stage, source, reason, rhi::gles2::StageDialect::NativeCg));
    CHECK(source.empty());
    CHECK_FALSE(reason.empty());
}

TEST_CASE("Cg stage dialect leaves the GLSL source as it was") {
    // The default dialect is GLSL ES, and its text is pinned in full by test_glsl_digests.cpp.
    const auto key = rhi::gles2::make_stage_key(two_stage_program());
    std::string by_default, explicit_glsl, reason;
    REQUIRE(rhi::gles2::build_stage_source(key, by_default, reason));
    REQUIRE(rhi::gles2::build_stage_source(key, explicit_glsl, reason, rhi::gles2::StageDialect::GlslEs));
    CHECK(by_default == explicit_glsl);
    CHECK(contains(by_default, "#version 100"));
    CHECK_FALSE(contains(by_default, "float4"));
}

TEST_CASE("Cg stage source compiles with psp2cgc -O3") {
    std::vector<FragmentProgramKey> keys;
    // The alpha-test and certified variants of the two-textured-stage material.
    for (const CompareFunc alpha : {CompareFunc::Always, CompareFunc::Never, CompareFunc::Less, CompareFunc::Equal,
                                    CompareFunc::LessEqual, CompareFunc::Greater, CompareFunc::NotEqual,
                                    CompareFunc::GreaterEqual})
        keys.push_back(stage_family_key(two_stage_program(), alpha));
    // Bias forms and folds on both stages, with and without the alpha test.
    for (const CompareFunc alpha : {CompareFunc::Always, CompareFunc::Greater}) {
        auto key = stage_family_key(two_stage_program(), alpha);
        key.reads[0].bias = BiasForm::ShaderBias;
        keys.push_back(key);
        key.reads[1].bias = BiasForm::ShaderBias;
        keys.push_back(key);
        key.reads[0].bias = BiasForm::Dropped;                       // lod_bias_1 alone, padded
        keys.push_back(key);
        key.reads[0].fold_u = key.reads[1].fold_v = true;
        keys.push_back(key);
        key.reads[0].fold_v = key.reads[1].fold_u = true;
        key.reads[0].bias = BiasForm::ControlWord;
        keys.push_back(key);
    }
    // Every operation and argument in each position of stage 0, stage 1 modulating the texture.
    for (const StageOp op : kOps)
        for (const StageArg first : kArgs)
            for (const StageArg second : kArgs) {
                auto program = two_stage_program();
                program.stages[0] = {op == StageOp::Disable ? StageOp::Modulate : op, first, second, op, second, first};
                keys.push_back(stage_family_key(program, CompareFunc::GreaterEqual));
            }
    // No texture at all, and a disabled chain.
    rhi::ProgramKey plain;
    plain.stages[0] = {StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current,
                       StageOp::SelectArg1, StageArg::Diffuse, StageArg::Current};
    keys.push_back(stage_family_key(plain, CompareFunc::Always));
    keys.push_back(stage_family_key(plain, CompareFunc::Greater));
    keys.push_back(stage_family_key(rhi::ProgramKey{}, CompareFunc::Always));

    for (const auto& key : keys) {
        const auto source = cg_source(key);
        const auto result = test_support::compile_cg(source, "sce_fp_psp2", {"-O3"});
        if (!result.ran) {
            MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
            return;
        }
        CHECK_MESSAGE(result.ok, result.output << "\n" << source);
    }
}
