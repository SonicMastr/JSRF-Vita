#include <doctest/doctest.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <map>
#include <random>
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

rhi::ProgramKey two_stage_program(StageOp op = StageOp::Modulate) {
    rhi::ProgramKey program;
    program.stages[0] = {op, StageArg::Texture, StageArg::Diffuse, op, StageArg::Texture, StageArg::Diffuse};
    program.stages[1] = {op, StageArg::Texture, StageArg::Current, op, StageArg::Texture, StageArg::Current};
    return program;
}
}  // namespace

namespace {
// A small evaluator of the stage arithmetic both dialects emit, so the Cg's vector form can be checked against the
// GLSL's two lanes and clamp by what they compute rather than by their text. It knows exactly the grammar the stage
// emitters write: statements `[type] name = expr;`, the names current, frag_diffuse, texel0, texel1, stage_rgb and
// stage_a, `(a * b)`, `lerp(a, b, c)` and `mix(a, b, c)` (one function: Cg's lerp, a + c * (b - a)),
// `float4(x, y)`/`vec4(x, y)`, `clamp(x, 0.0, 1.0)`, the literals 0.0 and 1.0, and the swizzles .rgb and .a.
struct Value {
    std::array<float, 4> lane{};
    int size = 4;   // 4, 3 (rgb) or 1 (a scalar, which every lane of an operation reads)
    float at(int i) const { return size == 1 ? lane[0] : lane[size_t(i)]; }
};

class StageEvaluator {
public:
    std::map<std::string, Value> names;

    // Runs every arithmetic statement of `source`, skipping declarations, texture reads, the alpha test and the return.
    void run(const std::string& source) {
        std::istringstream lines(source);
        for (std::string line; std::getline(lines, line);) {
            const auto equals = line.find(" = ");
            if (equals == std::string::npos || line.find("tex2D") != std::string::npos ||
                line.find("texture2D") != std::string::npos || line.find("uniform") != std::string::npos)
                continue;
            std::string target = line.substr(0, equals);
            target = target.substr(target.find_last_of(' ') + 1);
            text_ = line.substr(equals + 3);
            at_ = 0;
            names[target] = expression();
            REQUIRE_MESSAGE(text_.compare(at_, 1, ";") == 0, "unparsed: " << line);
        }
    }

private:
    std::string text_;
    size_t at_ = 0;

    bool take(const char* token) {
        const size_t length = std::strlen(token);
        if (text_.compare(at_, length, token) != 0) return false;
        at_ += length;
        return true;
    }
    Value expression() {
        Value value = postfix();
        while (take(" * ")) {
            const Value right = postfix();
            Value product;
            product.size = std::max(value.size, right.size);
            for (int i = 0; i < product.size; ++i) product.lane[size_t(i)] = value.at(i) * right.at(i);
            value = product;
        }
        return value;
    }
    Value postfix() {
        Value value = primary();
        if (take(".rgb")) value.size = 3;
        else if (take(".a")) value = Value{{value.lane[3], 0, 0, 0}, 1};
        return value;
    }
    Value primary() {
        if (take("(")) {
            Value value = expression();
            REQUIRE(take(")"));
            return value;
        }
        if (take("lerp(") || take("mix(")) {
            const Value a = expression();
            REQUIRE(take(", "));
            const Value b = expression();
            REQUIRE(take(", "));
            const Value t = expression();
            REQUIRE(take(")"));
            Value value;
            for (int i = 0; i < 4; ++i) value.lane[size_t(i)] = a.at(i) + t.at(i) * (b.at(i) - a.at(i));
            return value;
        }
        if (take("float4(") || take("vec4(")) {
            const Value first = expression();
            REQUIRE(take(", "));
            const Value second = expression();
            REQUIRE(take(")"));
            REQUIRE(first.size == 3);
            REQUIRE(second.size == 1);
            return Value{{first.lane[0], first.lane[1], first.lane[2], second.lane[0]}, 4};
        }
        if (take("clamp(")) {
            const Value x = expression();
            REQUIRE(take(", 0.0, 1.0)"));
            Value value = x;
            for (auto& lane : value.lane) lane = std::min(std::max(lane, 0.0f), 1.0f);
            return value;
        }
        if (take("1.0")) return Value{{1.0f, 0, 0, 0}, 1};
        if (take("0.0")) return Value{{0.0f, 0, 0, 0}, 1};
        size_t end = at_;
        while (end < text_.size() && (std::isalnum(static_cast<unsigned char>(text_[end])) || text_[end] == '_')) ++end;
        const std::string name = text_.substr(at_, end - at_);
        at_ = end;
        const auto found = names.find(name);
        REQUIRE_MESSAGE(found != names.end(), "unknown name '" << name << "' in " << text_);
        return found->second;
    }
};

uint32_t float_bits(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}
}  // namespace

TEST_CASE("Cg stage source computes what the GLSL computes, on every input a stage program receives") {
    // The Cg writes a stage as one vector operation where it can and has no final clamp (stage_source.cpp,
    // native_stage). Its inputs are in [0, 1]: unorm texels and a COLOR0 stored as unsigned char4. For every stage
    // configuration, on random inputs in [0, 1] (with exact 0s and 1s and values next to 1), the Cg's CURRENT must equal
    // the GLSL's clamped colour bit for bit in every lane: the vector form is each lane's same operation, and the clamp
    // was the identity.
    std::mt19937 engine(0x5A9E);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const float edges[] = {0.0f, 1.0f, std::nextafter(1.0f, 0.0f), 0.5f, 1.0f / 255.0f, 254.0f / 255.0f};
    const auto random_value = [&]() {
        Value value;
        for (auto& lane : value.lane) lane = engine() % 4 == 0 ? edges[engine() % 6] : unit(engine);
        return value;
    };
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
                                CHECK(cg.find("clamp") == std::string::npos);
                                for (int sample = 0; sample < 12; ++sample) {
                                    StageEvaluator gl, native;
                                    for (const char* name : {"frag_diffuse", "texel0", "texel1"}) {
                                        const Value input = random_value();
                                        gl.names[name] = native.names[name] = input;
                                    }
                                    gl.run(glsl);
                                    native.run(cg);
                                    const Value expected = gl.names.at("color"), actual = native.names.at("current");
                                    for (size_t lane = 0; lane < 4; ++lane)
                                        REQUIRE_MESSAGE(float_bits(expected.lane[lane]) == float_bits(actual.lane[lane]),
                                                        "stage " << stage << " lane " << lane << "\n" << cg);
                                    ++compared;
                                }
                            }
    CHECK(compared > 20000);
}

TEST_CASE("Cg stage source: a stage is one vector operation where its halves are the same operation") {
    // MODULATE(TEXTURE, DIFFUSE) and MODULATE(TEXTURE, CURRENT) on both halves; then the colour modulated with CURRENT
    // under a passed-through alpha, and two different halves.
    const auto both = cg_source(stage_family_key(two_stage_program()));
    CHECK(contains(both, "  current = (texel0 * frag_diffuse);\n"));
    CHECK(contains(both, "  current = (texel1 * current);\n"));
    CHECK(contains(both, "  if (current.a >= alpha_threshold) {} else discard;\n") == false);   // Always: no test
    CHECK(contains(both, "  return current;\n}\n"));
    rhi::ProgramKey program = two_stage_program();
    program.stages[1] = {StageOp::Modulate, StageArg::Texture, StageArg::Current, StageOp::Disable, StageArg::Texture,
                         StageArg::Current};
    CHECK(contains(cg_source(stage_family_key(program)), "  current = current * float4(texel1.rgb, 1.0);\n"));
    program.stages[1] = {StageOp::Modulate, StageArg::Texture, StageArg::Current, StageOp::SelectArg2,
                         StageArg::Texture, StageArg::Current};
    CHECK(contains(cg_source(stage_family_key(program)), "  current = current * float4(texel1.rgb, 1.0);\n"));
    program.stages[1] = {StageOp::Modulate, StageArg::Texture, StageArg::Current, StageOp::SelectArg1,
                         StageArg::Texture, StageArg::Current};
    CHECK(contains(cg_source(stage_family_key(program)), "  current = float4((texel1 * current).rgb, texel1.a);\n"));
    // With an alpha test the compare reads CURRENT's alpha.
    CHECK(contains(cg_source(stage_family_key(two_stage_program(), CompareFunc::Greater)),
                   "  if (current.a >= alpha_threshold) {} else discard;\n  return current;\n"));
}

TEST_CASE("Cg stage source: lerp of values in [0, 1] stays in [0, 1], so the clamp the Cg leaves out was the identity") {
    // BLENDTEXTUREALPHA is the one stage operation whose result is not one of its operands or a product of two values
    // in [0, 1]: lerp(a, b, t) = a + t * (b - a), computed with separate roundings or with a fused multiply-add.
    std::mt19937 engine(0x1E4);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    const float edges[] = {0.0f, 1.0f, std::nextafter(1.0f, 0.0f), std::nextafter(0.0f, 1.0f), 0.5f};
    for (int sample = 0; sample < 2000000; ++sample) {
        const float a = sample % 7 == 0 ? edges[engine() % 5] : unit(engine);
        const float b = sample % 5 == 0 ? edges[engine() % 5] : unit(engine);
        const float t = sample % 3 == 0 ? edges[engine() % 5] : unit(engine);
        const float difference = b - a;
        const float separate = a + t * difference;
        const float fused = float(double(a) + double(t) * double(difference));   // one rounding of an exact product
        if (!(separate >= 0.0f && separate <= 1.0f && fused >= 0.0f && fused <= 1.0f)) {
            FAIL_CHECK("lerp(" << a << ", " << b << ", " << t << ") = " << separate << " / " << fused);
            break;
        }
    }
}

TEST_CASE("Cg stage source: the alpha test is one compare against the CPU's exact threshold") {
    // gles2::native_cg_alpha_test; the thresholds and their proof are uniform_plan's (tests/rhi/test_gxm_uniform_plan.cpp).
    const struct { CompareFunc func; const char* keep; const char* field; } comparisons[] = {
        {CompareFunc::Never, "current.a >= alpha_threshold", "uniform float alpha_threshold"},
        {CompareFunc::Less, "current.a < alpha_threshold", "uniform float alpha_threshold"},
        {CompareFunc::Equal, "current.a >= alpha_threshold.x && current.a < alpha_threshold.y", "uniform float2 alpha_threshold"},
        {CompareFunc::LessEqual, "current.a < alpha_threshold", "uniform float alpha_threshold"},
        {CompareFunc::Greater, "current.a >= alpha_threshold", "uniform float alpha_threshold"},
        {CompareFunc::NotEqual, "current.a < alpha_threshold.x || current.a >= alpha_threshold.y", "uniform float2 alpha_threshold"},
        {CompareFunc::GreaterEqual, "current.a >= alpha_threshold", "uniform float alpha_threshold"}};
    for (const auto& comparison : comparisons) {
        CAPTURE(int(comparison.func));
        const auto source = cg_source(stage_family_key(two_stage_program(), comparison.func));
        CHECK(contains(source, std::string("  if (") + comparison.keep + ") {} else discard;\n"));
        CHECK(contains(source, std::string(comparison.field) + " : BUFFER[0];"));
        CHECK_FALSE(contains(source, "alpha_value"));
        CHECK_FALSE(contains(source, "alpha_test"));
        CHECK(contains(source, "return current;"));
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
        // The bank's options for a stage program (tools/gxmbank options_for): fast math off pins the alpha's order of
        // multiplication, which the alpha test compares.
        const auto result = test_support::compile_cg(source, "sce_fp_psp2", {"-O3", "-nofastmath"}, true);
        if (!result.ran) {
            MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
            return;
        }
        CHECK_MESSAGE(result.ok, result.output << "\n" << source);
        if (result.perf.empty()) continue;   // psp2shaderperf.exe not beside psp2cgc.exe
        const auto perf = test_support::parse_perf(result.perf);
        CHECK_MESSAGE(perf.mode == "parallel", source);
        CHECK_MESSAGE(perf.branches == 0, source);
    }
}
