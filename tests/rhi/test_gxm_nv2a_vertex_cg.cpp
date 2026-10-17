#include <doctest/doctest.h>
#include "gxm/m17/nv2a_vertex_cg.h"
#include "gxm/m17/uniform_plan.h"
#include "../support/glsl_digest_inputs.h"
#include "../support/psp2cgc.h"
#include "../xshader/microcode_builder.h"
#include "../xshader/native_fixtures.h"

#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <vector>

// M17-D9 and D6: the Cg program of an NV2A vertex program (plan Task 19). The NV2A body is xshader::build_cg_vertex
// (tests/xshader/test_glsl_vertex.cpp checks its constant declarations); these tests check the wrapper around it, the
// tie between the declared constants and the bytes the uniform planner copies, and that psp2cgc accepts every program.
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {
namespace xt = xshader_test;

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::shared_ptr<const VertexProgramSnapshot> snapshot_of(const std::vector<uint32_t>& words, bool relative = false) {
    xshader::VertexGlslLimits limits;
    if (relative) { limits.constants = 192; limits.relative_constants = true; }
    std::string reason;
    auto shader = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(bool(shader), reason);
    return shader;
}

// arl a0, v15 ; mov oD0, c[a0 + 0] ; mov oPos, v0 (END): the shape tests/rhi/test_gxm_uniform_plan.cpp uses.
std::vector<uint32_t> relative_words() {
    xt::Fields arl;
    arl.mac = xt::kMacArl; arl.a_mux = xt::kMuxInput; arl.input = 15;
    xt::Fields read;
    read.mac = xt::kMacMov; read.a_mux = xt::kMuxConstant; read.relative = 1;
    read.constant = 96; read.out_mask = 15; read.out_address = xt::output_address(3);
    xt::Fields position;
    position.mac = xt::kMacMov; position.a_mux = xt::kMuxInput;
    position.out_mask = 15; position.out_address = 0; position.final = 1;
    return xt::program({xt::encode(arl), xt::encode(read), xt::encode(position)});
}

// The slots named by the "uniform float4 nv_constant_<slot> : BUFFER[0];" lines, in source order.
std::vector<unsigned> declared_slots(const std::string& source) {
    std::vector<unsigned> slots;
    const std::regex declaration(R"(uniform float4 nv_constant_(\d+) : BUFFER\[0\];)");
    for (std::sregex_iterator it(source.begin(), source.end(), declaration), end; it != end; ++it)
        slots.push_back(unsigned(std::stoul((*it)[1])));
    return slots;
}

// The numbers of the TEXCOORD semantics the source writes.
std::vector<unsigned> texcoord_outputs(const std::string& source) {
    std::vector<unsigned> numbers;
    const std::regex output(R"(out float4 \w+ : TEXCOORD(\d+))");
    for (std::sregex_iterator it(source.begin(), source.end(), output), end; it != end; ++it)
        numbers.push_back(unsigned(std::stoul((*it)[1])));
    return numbers;
}

std::string main_signature(const std::string& source) {
    const auto at = source.find("void main(");
    REQUIRE(at != std::string::npos);
    return source.substr(at, source.find(") {", at) - at);
}
}  // namespace

TEST_CASE("NV2A Cg: a static program declares its constants as a register buffer in ascending slot order") {
    const auto shader = snapshot_of(xt::vs144_like_program());
    REQUIRE(shader->lowered().constants.size() > 2);
    const std::string cg = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
    REQUIRE_FALSE(cg.empty());
    const auto slots = declared_slots(cg);
    REQUIRE(slots.size() == shader->lowered().constants.size());
    for (size_t i = 0; i < slots.size(); ++i) CHECK(slots[i] == shader->lowered().constants[i]);   // VertexDrawData order
    for (size_t i = 1; i < slots.size(); ++i) CHECK(slots[i - 1] < slots[i]);
    CHECK(contains(cg, "#pragma register_buffer BUFFER[0]\n"));
    CHECK_FALSE(contains(cg, "memory_buffer"));
    CHECK_FALSE(contains(cg, "nv_constants["));
    // The pragma comes before the first declaration, and the buffer has no other member.
    CHECK(cg.find("#pragma register_buffer BUFFER[0]\n") < cg.find("uniform float4 nv_constant_"));
    CHECK(contains(cg, "uniform float4 nv_target;"));   // the per-draw scalars stay in the default buffer
}

TEST_CASE("NV2A Cg: a relative-addressed program declares one memory buffer, padded with zero rows when bounded") {
    const auto shader = snapshot_of(relative_words(), true);
    REQUIRE(shader->lowered().relative_constants);
    const std::string strict = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
    const std::string bounded = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Bounded, false);
    REQUIRE_FALSE(strict.empty());
    REQUIRE_FALSE(bounded.empty());
    CHECK(contains(strict, "#pragma memory_buffer BUFFER[0]\nuniform float4 nv_constants[192] : BUFFER[0];\n"));
    // The bounded program: a zero row, c[-96..95], a zero row (xshader glsl_vertex.cpp padded_constants). The read
    // `mov oD0, c[a0 + 0]` is register 96, row 97, and its index is clamped to the buffer with no validity select.
    CHECK(contains(bounded, "#pragma memory_buffer BUFFER[0]\nuniform float4 nv_constants[194] : BUFFER[0];\n"));
    CHECK(contains(bounded, "nv_constant_bounded(nv_a0f + 97.0)"));
    CHECK(contains(bounded, "return nv_constants[int(clamp(nv_index, 0.0, 193.0))];"));
    CHECK_FALSE(contains(bounded, "95.5"));
    CHECK_FALSE(contains(bounded, "nv_constant_at"));   // indexes the unpadded array: left out
    for (const std::string* cg : {&strict, &bounded}) {
        CHECK_FALSE(contains(*cg, "register_buffer"));
        CHECK(declared_slots(*cg).empty());
    }
}

TEST_CASE("NV2A Cg: the declared constants have the byte layout the uniform planner copies") {
    // The planner copies VertexDrawData::constants() (16 bytes a binding, binding order) for a static program and all
    // 192 registers for a relative one. A user buffer is laid out in declaration order, float4 elements 16 bytes
    // apart, so what must agree is the order and the count.
    UniformPlanner planner;
    SUBCASE("static") {
        const auto shader = snapshot_of(xt::vs144_like_program());
        float registers[192][4]{};
        for (unsigned slot = 0; slot < 192; ++slot)
            for (unsigned lane = 0; lane < 4; ++lane) registers[slot][lane] = float(1000 * slot + lane);
        std::string reason;
        const auto data = VertexDrawData::create(shader, registers, 640, 480, 1, reason, false, 1);
        REQUIRE_MESSAGE(bool(data), reason);
        const Block block = planner.nv2a_constants(*data, false);
        const std::string cg = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
        const auto slots = declared_slots(cg);
        REQUIRE(block.data != nullptr);
        REQUIRE(block.data_bytes == 16 * slots.size());
        REQUIRE(slots.size() == data->lowering().constants.size());
        for (size_t i = 0; i < slots.size(); ++i) {
            float element[4];
            std::memcpy(element, block.data + 16 * i, sizeof(element));   // buffer element i, as the shader reads it
            for (unsigned lane = 0; lane < 4; ++lane) CHECK(element[lane] == registers[slots[i]][lane]);
        }
        // The planner reserves whole 64-byte blocks, and the buffer is not longer than the block.
        CHECK(block.bytes >= 16 * slots.size());
        CHECK(block.bytes % 64 == 0);
    }
    SUBCASE("relative, bounded: nv_constants[194], register K at row K + 1 between two zero rows") {
        xshader::VertexGlslLimits limits;
        limits.constants = 192; limits.relative_constants = true;
        limits.arithmetic = xshader::VertexArithmetic::Bounded;
        std::string reason;
        const auto words = relative_words();
        const auto shader = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
        REQUIRE_MESSAGE(bool(shader), reason);
        float registers[192][4]{};
        for (unsigned slot = 0; slot < 192; ++slot)
            for (unsigned lane = 0; lane < 4; ++lane) registers[slot][lane] = float(1000 * slot + lane + 1);
        const auto data = VertexDrawData::create(shader, registers, 640, 480, 1, reason, true, 1);
        REQUIRE_MESSAGE(bool(data), reason);
        REQUIRE(data->lowering().arithmetic == xshader::VertexArithmetic::Bounded);
        const std::string cg = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Bounded, false);
        REQUIRE(contains(cg, "uniform float4 nv_constants[194] : BUFFER[0];"));
        const Block block = planner.nv2a_constants(*data, true);
        std::vector<uint8_t> buffer(block.bytes, 0xFF);
        copy_block(block, buffer.data());
        CHECK(block.bytes >= 194 * 16);
        for (unsigned row = 0; row < 194; ++row) {      // nv_constants[row] as the shader reads it
            float element[4];
            std::memcpy(element, buffer.data() + 16 * row, sizeof(element));
            for (unsigned lane = 0; lane < 4; ++lane)
                CHECK(element[lane] == (row == 0 || row == 193 ? 0.0f : registers[row - 1][lane]));
        }
    }
    SUBCASE("relative") {
        const auto shader = snapshot_of(relative_words(), true);
        float registers[192][4]{};
        for (unsigned slot = 0; slot < 192; ++slot)
            for (unsigned lane = 0; lane < 4; ++lane) registers[slot][lane] = float(1000 * slot + lane);
        std::string reason;
        const auto data = VertexDrawData::create(shader, registers, 640, 480, 1, reason, false, 1);
        REQUIRE_MESSAGE(bool(data), reason);
        const Block block = planner.nv2a_constants(*data, false);
        const std::string cg = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
        REQUIRE(contains(cg, "uniform float4 nv_constants[192] : BUFFER[0];"));
        REQUIRE(block.data != nullptr);
        CHECK(block.bytes == 192 * 16);
        CHECK(block.data_bytes == 192 * 16);
        for (unsigned slot = 0; slot < 192; ++slot) {      // nv_constants[slot] is guest register slot
            float element[4];
            std::memcpy(element, block.data + 16 * slot, sizeof(element));
            for (unsigned lane = 0; lane < 4; ++lane) CHECK(element[lane] == registers[slot][lane]);
        }
    }
}

TEST_CASE("NV2A Cg: auxiliary outputs and PSIZE appear only for a point draw") {
    const auto shader = snapshot_of(xt::vs144_like_program());
    const std::string triangles = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
    const std::string points = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, true);
    REQUIRE_FALSE(triangles.empty());
    REQUIRE_FALSE(points.empty());
    CHECK_FALSE(contains(triangles, "PSIZE"));
    CHECK_FALSE(contains(triangles, "result_pts"));
    CHECK_FALSE(contains(triangles, "result_b0"));
    CHECK_FALSE(contains(triangles, "out float4 nv_pts"));   // the body does not export oPts, oB0, oB1
    CHECK(contains(points, "out float nv_point_size : PSIZE"));
    // The lowering exports oPts, oB0 and oB1 (the point-size source is oPts.x; the NV2A back colours are evaluated
    // exactly as in the GLSL and read by no fragment program).
    CHECK(contains(points, "out float4 nv_pts, out float4 nv_b0, out float4 nv_b1"));
    CHECK(contains(points, "nv_point_size = max(1.0, result_pts.x);"));
    CHECK_FALSE(contains(triangles, "out float4 nv_pts"));
    // Nothing but the point class differs in the position and varyings.
    CHECK(contains(points, "nv_position = float4(clip_x, clip_y, 2.0 * clip_z - window_w, window_w);"));
}

TEST_CASE("NV2A Cg: TEXCOORD outputs are one contiguous range from 0, with and without points") {
    const auto shader = snapshot_of(xt::vs144_like_program());
    for (bool points : {false, true}) {
        const std::string cg = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Bounded, points);
        REQUIRE_FALSE(cg.empty());
        const std::string signature = main_signature(cg);
        auto numbers = texcoord_outputs(signature);
        REQUIRE(numbers.size() == 4);   // the fragment programs read TEXCOORD0..3 (combiner_source.cpp:177-178)
        for (size_t i = 0; i < numbers.size(); ++i) CHECK(numbers[i] == i);
        CHECK(contains(signature, "out float4 nv_position : POSITION"));
        CHECK(contains(signature, "out float4 nv_diffuse : COLOR0"));
        CHECK(contains(signature, "out float4 nv_specular : COLOR1"));
        CHECK_FALSE(contains(signature, "FOG"));   // no fragment program reads the fog factor
    }
}

TEST_CASE("NV2A Cg: the inputs are ATTR arguments in register order, and an input-free program has none") {
    SUBCASE("inputs") {
        const auto shader = snapshot_of(xt::vs144_like_program());
        const std::string cg = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
        const std::string signature = main_signature(cg);
        std::vector<unsigned> attributes;
        const std::regex input(R"(float4 nv_input_(\d+) : ATTR(\d+))");
        for (std::sregex_iterator it(signature.begin(), signature.end(), input), end; it != end; ++it) {
            CHECK((*it)[1] == (*it)[2]);   // ATTRn carries register vn, so the binding plan indexes by NV2A register
            attributes.push_back(unsigned(std::stoul((*it)[1])));
        }
        REQUIRE(attributes.size() == shader->used_inputs().size());
        for (size_t i = 0; i < attributes.size(); ++i) CHECK(attributes[i] == shader->used_inputs()[i]);
        CHECK(contains(signature, "void main(float4 nv_input_"));
    }
    SUBCASE("none") {
        xt::Fields constant;   // mov oPos, c0
        constant.mac = xt::kMacMov; constant.a_mux = xt::kMuxConstant; constant.constant = 96;
        constant.out_mask = 15; constant.out_address = 0; constant.final = 1;
        const auto shader = snapshot_of(xt::program({xt::encode(constant)}));
        REQUIRE(shader->used_inputs().empty());
        const std::string cg = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
        CHECK(contains(cg, "void main(out float4 nv_position : POSITION"));
    }
}

TEST_CASE("NV2A Cg: the window-to-clip tail is the GLES2 tail term for term") {
    const auto shader = snapshot_of(xt::vs144_like_program());
    const std::string cg = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
    // Each term of libs/rhi/src/gles2/programs.cpp's tail, as GLSL there and as Cg here (vec -> float).
    struct Term { const char* glsl; const char* cg; };
    const Term terms[] = {
        {"float nv_window_w(float value) {", "float nv_window_w(float value) {"},
        {"if (value != value) return value;", "if (value != value) return value;"},
        {"bool positive = value > 0.0 || (value == 0.0 && 1.0 / value > 0.0);",
         "bool positive = value > 0.0 || (value == 0.0 && 1.0 / value > 0.0);"},
        {"return positive ? min(max(value, 5.42101086242752217e-20), 18446744073709551616.0)",
         "return positive ? min(max(value, 5.42101086242752217e-20), 18446744073709551616.0)"},
        {": min(max(value, -18446744073709551616.0), -5.42101086242752217e-20);",
         ": min(max(value, -18446744073709551616.0), -5.42101086242752217e-20);"},
        {"float window_w = nv_window_w(result_pos.w);", "float window_w = nv_window_w(result_pos.w);"},
        {"vec2 snapped = sign(result_pos.xy) * floor(abs(result_pos.xy * 16.0)) / 16.0;",
         "float2 snapped = sign(result_pos.xy) * floor(abs(result_pos.xy * 16.0)) / 16.0;"},
        {"float clip_x = (2.0 * snapped.x / nv_target.x - 1.0) * window_w;",
         "float clip_x = (2.0 * snapped.x / nv_target.x - 1.0) * window_w;"},
        {"float clip_y = (1.0 - 2.0 * snapped.y / nv_target.y) * window_w;",
         "float clip_y = (1.0 - 2.0 * snapped.y / nv_target.y) * window_w;"},
        {"float clip_z = (result_pos.z / nv_target.z) * window_w;",
         "float clip_z = (result_pos.z / nv_target.z) * window_w;"},
        {"2.0 * clip_z - window_w, window_w", "2.0 * clip_z - window_w, window_w"},
        {"frag_uv0.xy *= nv_texture_scale01.xy; frag_uv1.xy *= nv_texture_scale01.zw;",
         "nv_texcoord0.xy *= nv_texture_scale01.xy;"},
        {"frag_uv2.xy *= nv_texture_scale23.xy; frag_uv3.xy *= nv_texture_scale23.zw;",
         "nv_texcoord2.xy *= nv_texture_scale23.xy;"},
    };
    // The GLES2 side of the tie: read programs.cpp when the source tree is next to the test (a source checkout).
    const std::string here = __FILE__;
    const auto tests_at = here.find_last_of("/\\", here.find_last_of("/\\") - 1);
    std::string gles2_source;
    if (tests_at != std::string::npos) {
        std::ifstream file(here.substr(0, tests_at) + "/../libs/rhi/src/gles2/programs.cpp", std::ios::binary);
        std::ostringstream text;
        text << file.rdbuf();
        gles2_source = text.str();
    }
    if (gles2_source.empty()) MESSAGE("libs/rhi/src/gles2/programs.cpp is not readable: GLES2 side of the tie skipped");
    for (const Term& term : terms) {
        CHECK_MESSAGE(contains(cg, term.cg), term.cg);
        if (!gles2_source.empty()) CHECK_MESSAGE(contains(gles2_source, term.glsl), term.glsl);
    }
    // The one deliberate difference: GL's window rows run bottom-up, so the GLES2 tail writes -clip_y; the GXM
    // viewport has a negative y scale (spec M17 "Viewport and orientation"), so clip y is D3D's, unnegated.
    CHECK(contains(cg, "nv_position = float4(clip_x, clip_y, 2.0 * clip_z - window_w, window_w);"));
    CHECK_FALSE(contains(cg, "-clip_y"));
    // The fourth texture scale pair is applied to the right outputs.
    CHECK(contains(cg, "nv_texcoord1.xy *= nv_texture_scale01.zw;"));
    CHECK(contains(cg, "nv_texcoord3.xy *= nv_texture_scale23.zw;"));
    CHECK(contains(cg, "uniform float4 nv_texture_scale01;"));
    CHECK(contains(cg, "uniform float4 nv_texture_scale23;"));
}

TEST_CASE("NV2A Cg: the default uniform buffer holds the four named float4 scalars and nothing else") {
    // The renderer writes these by name after every sceGxmBeginScene and program change (M17-D6,
    // UniformPlanner::default_needs_reserve); DefaultValues holds at most 16 words, exactly four float4. nv_special
    // is the body's constant {NaN, +inf, -inf, FLT_MAX} (the GLES2 backend uploads it once per program); the compiler
    // strips whichever of them a program does not read.
    const std::set<std::string> expected = {"nv_special", "nv_target", "nv_texture_scale01", "nv_texture_scale23"};
    const auto shader = snapshot_of(xt::vs144_like_program());
    const auto relative = snapshot_of(relative_words(), true);
    for (const auto& program : {shader, relative}) {
        for (auto arithmetic : {xshader::VertexArithmetic::Strict, xshader::VertexArithmetic::Bounded}) {
            for (bool points : {false, true}) {
                const std::string cg = build_nv2a_vertex_cg(*program, arithmetic, points);
                std::set<std::string> defaults;
                const std::regex plain(R"(uniform float4 (\w+);)");
                for (std::sregex_iterator it(cg.begin(), cg.end(), plain), end; it != end; ++it)
                    defaults.insert((*it)[1]);
                CHECK(defaults == expected);
                CHECK(defaults.size() * 4 <= DefaultValues::kMaxWords);
            }
        }
    }
}

TEST_CASE("NV2A Cg: the strict program holds no bounded product and the bounded one does") {
    const auto shader = snapshot_of(xt::vs144_like_program());
    const std::string strict = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
    const std::string bounded = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Bounded, false);
    CHECK_FALSE(contains(strict, "nv_mulf"));
    CHECK(contains(strict, "nv_mul("));
    CHECK(contains(bounded, "nv_mulf("));
    CHECK_FALSE(contains(strict, "vec4"));
    CHECK_FALSE(contains(bounded, "vec4"));
    // The bounded program's bindings are the strict program's (M17-D11: the strict key is the bounded one's fallback).
    CHECK(declared_slots(strict) == declared_slots(bounded));
}

// ---- psp2cgc compile checks (skipped, with a message, without JSRF_PSP2CGC) ----

namespace {
// Strict programs: fast math off (the bank builder compiles them with -nofastmath), once at the highest level and once
// at the M16 bank's setting. Bounded programs: -O3 with fast math off too (M17-D9 "Compile"): fast math reassociates the
// NV2A's left-to-right sums.
const std::vector<std::string> kStrictOptionsO3 = {"-O3", "-nofastmath"};
const std::vector<std::string> kStrictOptionsM16 = {"-O1", "-nofastmath", "-bestprecision", "-nofastint", "-Werror"};
const std::vector<std::string> kBoundedOptions = {"-O3", "-nofastmath"};

bool compile_all(const char* what, const std::string& source, const std::vector<std::string>& options) {
    const auto result = test_support::compile_cg(source, "sce_vp_psp2", options);
    if (!result.ran) return true;   // no compiler here
    INFO(what << "\n" << result.output << "\n" << source);
    CHECK(result.ok);
    return result.ok;
}
}  // namespace

TEST_CASE("NV2A Cg: psp2cgc compiles the fixture programs in both lowerings") {
    if (test_support::psp2cgc_path().empty()) {
        MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
        return;
    }
    size_t index = 0;
    for (xshader::Program program : xt::native_fixtures()) {
        program.code.back().final = true;   // the hand-assembled fixtures leave END to the caller
        xshader::VertexGlslLimits limits;
        limits.constants = 192; limits.relative_constants = true;
        std::string reason;
        auto shader = VertexProgramSnapshot::create(program, limits, reason);
        REQUIRE_MESSAGE(bool(shader), "fixture " << index << ": " << reason);
        const std::string label = "fixture " + std::to_string(index);
        const std::string strict = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, false);
        const std::string bounded = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Bounded, false);
        REQUIRE_MESSAGE(!strict.empty(), label);
        REQUIRE_MESSAGE(!bounded.empty(), label);
        compile_all((label + " strict -O3 -nofastmath").c_str(), strict, kStrictOptionsO3);
        compile_all((label + " strict M16 options").c_str(), strict, kStrictOptionsM16);
        compile_all((label + " bounded -O3 -nofastmath").c_str(), bounded, kBoundedOptions);
        ++index;
    }
    CHECK(index > 20);
}

TEST_CASE("NV2A Cg: psp2cgc compiles a relative-addressed program and a point variant") {
    if (test_support::psp2cgc_path().empty()) {
        MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
        return;
    }
    const auto relative = snapshot_of(relative_words(), true);
    const auto statics = snapshot_of(xt::vs144_like_program());
    for (bool points : {false, true}) {
        for (const auto& shader : {relative, statics}) {
            const std::string strict = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Strict, points);
            const std::string bounded = build_nv2a_vertex_cg(*shader, xshader::VertexArithmetic::Bounded, points);
            const char* kind = shader == relative ? (points ? "relative points" : "relative")
                                                  : (points ? "static points" : "static");
            compile_all((std::string(kind) + " strict -O3 -nofastmath").c_str(), strict, kStrictOptionsO3);
            compile_all((std::string(kind) + " strict M16 options").c_str(), strict, kStrictOptionsM16);
            compile_all((std::string(kind) + " bounded -O3 -nofastmath").c_str(), bounded, kBoundedOptions);
        }
    }
}

// ---- The strict programs are unchanged, and the bounded ones are branch-free (spec M17-D9) ----

namespace {
std::string hex64(uint64_t value) {
    char text[32];
    std::snprintf(text, sizeof text, "0x%016llxull", static_cast<unsigned long long>(value));
    return text;
}

struct FixtureProgram {
    std::string label;
    std::shared_ptr<const VertexProgramSnapshot> snapshot;
};

// The hand-assembled fixture programs (every MAC and ILU operation, paired issue, relative addressing, the logo-like
// program) and the relative-addressed program of the tests above. Synthetic, never game microcode.
std::vector<FixtureProgram> fixture_programs() {
    std::vector<FixtureProgram> programs;
    size_t index = 0;
    for (xshader::Program program : xt::native_fixtures()) {
        program.code.back().final = true;   // the hand-assembled fixtures leave END to the caller
        xshader::VertexGlslLimits limits;
        limits.constants = 192; limits.relative_constants = true;
        std::string reason;
        auto shader = VertexProgramSnapshot::create(program, limits, reason);
        REQUIRE_MESSAGE(bool(shader), "fixture " << index << ": " << reason);
        programs.push_back({"fixture " + std::to_string(index), std::move(shader)});
        ++index;
    }
    programs.push_back({"relative", snapshot_of(relative_words(), true)});
    {
        // LOG leaves a lane that may be NaN, ARL of it takes the bounded lowering's NaN-aware clamp (glsl_vertex.cpp
        // emit_mac_bounded), and the relative read uses the new a0.
        using namespace xshader;
        using namespace xshader_test::ops;
        Program program{{ilu(IluOp::Log, 1, kXYZW, v(0)), arl(r(1, "xxxx")),
                         relative(mac_out(MacOp::Mov, Output::Pos, kXYZW, c(0)))}};
        program.code.back().final = true;
        xshader::VertexGlslLimits limits;
        limits.constants = 192; limits.relative_constants = true;
        std::string reason;
        auto shader = VertexProgramSnapshot::create(program, limits, reason);
        REQUIRE_MESSAGE(bool(shader), "arl after a log: " << reason);
        programs.push_back({"arl after a log", std::move(shader)});
    }
    return programs;
}
}  // namespace

TEST_CASE("NV2A Cg: the strict programs are byte-identical to the pre-bounded-tail emitter") {
    // FNV-1a 64 of the strict Cg of every fixture program, triangles and points, written before the bounded lowering
    // got its branch-free tail and helpers. The strict text is what the strict programs of the production bank compile
    // from (compiled with -nofastmath, qualified on the device), so a change to it is a re-qualification, not a
    // refactor: re-baseline a row only on purpose and say so in the commit.
    const std::map<std::string, uint64_t> pinned = {
        {"fixture 0", 0x19bd3c0398e19577ull},
        {"fixture 0 points", 0x0309ef612add18e9ull},
        {"fixture 1", 0x06ef75f26991a274ull},
        {"fixture 1 points", 0xe3dc27b5c664affaull},
        {"fixture 2", 0xabe35654d9603034ull},
        {"fixture 2 points", 0x3186fbee61bc82d6ull},
        {"fixture 3", 0x1f42b7d2fe0fd6d5ull},
        {"fixture 3 points", 0x8e384409f5f84bb9ull},
        {"fixture 4", 0x156c1877c8094e68ull},
        {"fixture 4 points", 0xfd421d3e0edb45baull},
        {"fixture 5", 0x2476259bb76f781full},
        {"fixture 5 points", 0xcdb228b033655de7ull},
        {"fixture 6", 0x1bd85d6c9893e10cull},
        {"fixture 6 points", 0x6dcbd689aadf83a0ull},
        {"fixture 7", 0x1f6658883b254f5dull},
        {"fixture 7 points", 0x49ce248e6741b937ull},
        {"fixture 8", 0x1bc50560ee665e34ull},
        {"fixture 8 points", 0x4abf031b8a153eb6ull},
        {"fixture 9", 0x46f2fa272b07bec0ull},
        {"fixture 9 points", 0x90fab8fc603193c2ull},
        {"fixture 10", 0x951c9316c7a03230ull},
        {"fixture 10 points", 0x77d8041e7a532ce2ull},
        {"fixture 11", 0xdb0d3a10e0e73514ull},
        {"fixture 11 points", 0xcbf93543216526baull},
        {"fixture 12", 0x9a400676fb3bc896ull},
        {"fixture 12 points", 0x56bc38a4d8b0a5aaull},
        {"fixture 13", 0xe5421cd75ac4c132ull},
        {"fixture 13 points", 0x8ec46d59fac41b42ull},
        {"fixture 14", 0xe57a6f64ac495c5dull},
        {"fixture 14 points", 0x4572c97daea4c23dull},
        {"fixture 15", 0x3fd8153533a46c4bull},
        {"fixture 15 points", 0x4dddc6cfbe2df5f7ull},
        {"fixture 16", 0xc08d7dfad4355f9cull},
        {"fixture 16 points", 0x4388adacdcca10c8ull},
        {"fixture 17", 0xb2c1378dd1ae9d38ull},
        {"fixture 17 points", 0xf0e6c193156c9438ull},
        {"fixture 18", 0x55cf3c519d795285ull},
        {"fixture 18 points", 0x4f8a1c658acbf0a5ull},
        {"fixture 19", 0xf0d7e23a173cf57full},
        {"fixture 19 points", 0xe4091b8146733d6full},
        {"fixture 20", 0xf6a42d2c8fe7c09bull},
        {"fixture 20 points", 0xd8604d6666afade3ull},
        {"fixture 21", 0x79bdd9d54a105845ull},
        {"fixture 21 points", 0xbd30c828ea722c41ull},
        {"fixture 22", 0x04606c70e1d879b9ull},
        {"fixture 22 points", 0xd29c39c855635b17ull},
        {"relative", 0x4e4df594c7653469ull},
        {"relative points", 0xce2390adfa2321f3ull},
        {"arl after a log", 0x447606d19751b633ull},
        {"arl after a log points", 0xf2c2ea96e169e9ffull},
    };
    std::set<std::string> seen;
    for (const FixtureProgram& program : fixture_programs()) {
        for (bool points : {false, true}) {
            const std::string name = program.label + (points ? " points" : "");
            const std::string cg = build_nv2a_vertex_cg(*program.snapshot, xshader::VertexArithmetic::Strict, points);
            REQUIRE_FALSE(cg.empty());
            seen.insert(name);
            const uint64_t digest = test_support::fnv1a64(cg);
            const auto row = pinned.find(name);
            if (row == pinned.end()) {
                FAIL_CHECK("no pinned digest; baseline row:  {\"" << name << "\", " << hex64(digest) << "},");
            } else {
                CHECK_MESSAGE(row->second == digest, "strict Cg changed; actual row:  {\"" << name << "\", "
                                                       << hex64(digest) << "},");
            }
        }
    }
    for (const auto& row : pinned) CHECK_MESSAGE(seen.count(row.first) == 1, "pinned digest without a program: " << row.first);
}

TEST_CASE("NV2A Cg: the bounded programs hold no branching statement") {
    // The source-level half of the branch-free rule (the compiled half is the psp2shaderperf test below, which needs
    // the SDK): no if, else, loop or switch in any bounded program, helpers and wrapper included.
    const std::regex control(R"(\b(if|else|for|while|do|switch)\b)");
    for (const FixtureProgram& program : fixture_programs()) {
        for (bool points : {false, true}) {
            const std::string cg = build_nv2a_vertex_cg(*program.snapshot, xshader::VertexArithmetic::Bounded, points);
            REQUIRE_FALSE(cg.empty());
            std::smatch found;
            CHECK_MESSAGE(!std::regex_search(cg, found, control),
                          program.label << (points ? " points" : "") << " has a '" << found.str() << "' statement");
        }
    }
}

TEST_CASE("NV2A Cg: psp2shaderperf finds no branch and parallel mode in the bounded fixture programs") {
    if (test_support::psp2cgc_path().empty()) {
        MESSAGE("JSRF_PSP2CGC is not set: psp2shaderperf branch checks skipped");
        return;
    }
    double total_cycles = 0.0;
    size_t analysed = 0;
    for (const FixtureProgram& program : fixture_programs()) {
        for (bool points : {false, true}) {
            const std::string label = program.label + (points ? " points" : "");
            const std::string cg = build_nv2a_vertex_cg(*program.snapshot, xshader::VertexArithmetic::Bounded, points);
            REQUIRE_FALSE(cg.empty());
            const auto compiled = test_support::compile_cg(cg, "sce_vp_psp2", kBoundedOptions, true);
            INFO(label << "\n" << compiled.output << "\n" << compiled.perf << "\n" << cg);
            REQUIRE(compiled.ok);
            if (compiled.perf.empty()) {
                MESSAGE("psp2shaderperf.exe is not beside psp2cgc.exe: branch checks skipped");
                return;
            }
            const auto perf = test_support::parse_perf(compiled.perf);
            REQUIRE(perf.parsed);
            CHECK_MESSAGE(perf.branches == 0, label << ": " << perf.branches << " br instruction(s)");
            CHECK_MESSAGE(perf.mode == "parallel", label << ": " << perf.mode << " mode");
            MESSAGE(label << ": " << perf.cycles << " cycles, " << perf.mode << " mode, " << perf.branches << " br");
            total_cycles += perf.cycles;
            ++analysed;
        }
    }
    MESSAGE(analysed << " bounded fixture programs, " << total_cycles << " cycles in all");
}
