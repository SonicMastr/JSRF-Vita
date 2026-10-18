#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../support/psp2cgc.h"
#include "gxm/m17/fixed_vertex_cg.h"

// Spec M17-D9a, plan Task 18: the Cg of the fixed-function and pre-transformed vertex programs. The GLSL ES program
// libs/rhi/src/gles2/shaders/fixed.vert.glsl is the oracle; each test pins one rule of M17-D9a in the emitted text.

using rhi::AttribSlot;
using rhi::TexSource;
using rhi::VertexMode;
using rhi::gxm::m17::FixedVertexKey;
using rhi::gxm::m17::build_fixed_vertex_cg;

namespace {

FixedVertexKey fixed_function() {
    FixedVertexKey key;
    key.mode = VertexMode::FixedFunction;
    return key;
}

FixedVertexKey pre_transformed() {
    FixedVertexKey key;
    key.mode = VertexMode::PreTransformed;
    return key;
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// The text with every run of whitespace collapsed to one space, so an expression the emitter wraps over two lines
// still compares equal to the oracle's.
std::string squeeze(const std::string& text) {
    std::string out;
    bool space = false;
    for (const char c : text) {
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r') { space = true; continue; }
        if (space && !out.empty()) out += ' ';
        space = false;
        out += c;
    }
    return out;
}

std::string read_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// Every `uniform float4 name[rows] : BUFFER[0];` line (no brackets for one row), in order.
struct Declaration {
    std::string name;
    unsigned rows;
};
std::vector<Declaration> buffer_declarations(const std::string& source) {
    std::vector<Declaration> out;
    const std::regex pattern(R"(uniform float4 (\w+)(?:\[(\d+)\])? : BUFFER\[0\];)");
    for (auto it = std::sregex_iterator(source.begin(), source.end(), pattern); it != std::sregex_iterator(); ++it)
        out.push_back({(*it)[1].str(), (*it)[2].matched ? unsigned(std::stoul((*it)[2].str())) : 1u});
    return out;
}

}  // namespace

TEST_CASE("fixed vertex Cg: the position is (xyz, 1) even for a Float4 position") {
    const std::string source = build_fixed_vertex_cg(fixed_function());
    CHECK(contains(source, "transform_rows(float4(in_position.xyz, 1.0), world_view_proj[0], world_view_proj[1], "
                           "world_view_proj[2], world_view_proj[3])"));
    CHECK_FALSE(contains(source, "in_position.w"));
    // The GLSL oracle does the same for a fixed-function vertex.
    CHECK(contains(squeeze(read_file(JSRF_SOURCE_DIR "/libs/rhi/src/gles2/shaders/fixed.vert.glsl")),
                   "d3d_transform(vec4(in_position.xyz, 1.0), world_view_proj)"));
}

// M17-D1 "vertex arithmetic" (--gxm-gles2-compat): the twin of a fixed-function program computes every transform as
// GLES2's program does. vitaGL translates fixed.vert.glsl's `m * v` to Cg's mul(v, M) (vglMul) with M's rows the
// uploaded D3D rows, and the bank compiles the twin at vitaGL's settings (-O1, fast math), so the same products and
// sums come out in the same order: ((x r0 + y r1) + z r2) + r3, each rounded.
namespace {

FixedVertexKey gles2_twin(FixedVertexKey key) {
    key.gles2_arithmetic = true;
    return key;
}

}  // namespace

TEST_CASE("fixed vertex Cg: a GLES2-arithmetic twin transforms with mul(v, M) as vitaGL's translation does") {
    FixedVertexKey key = fixed_function();
    key.lighting = true;
    key.tex_source[0] = TexSource::CameraSpaceNormal;
    key.tex_matrix[0] = true;
    key.tex_matrix[1] = true;
    const std::string source = build_fixed_vertex_cg(gles2_twin(key));
    CHECK(contains(source, "float4 d3d_position = mul(float4(in_position.xyz, 1.0), float4x4(world_view_proj[0], "
                           "world_view_proj[1], world_view_proj[2], world_view_proj[3]));"));
    CHECK(contains(source, "float3 camera_normal = mul(float4(in_normal.xyz, 0.0), float4x4(world_view[0], "
                           "world_view[1], world_view[2], world_view[3])).xyz;"));
    CHECK(contains(source, "coordinates = mul(coordinates, float4x4(tex_matrix0[0], tex_matrix0[1], tex_matrix0[2], "
                           "tex_matrix0[3]));"));
    CHECK(contains(source, "coordinates = mul(coordinates, float4x4(tex_matrix1[0], tex_matrix1[1], tex_matrix1[2], "
                           "tex_matrix1[3]));"));
    CHECK_FALSE(contains(source, "transform_rows"));
    // Everything else is the program the key names: the same tail, outputs and lighting.
    const std::string normal = build_fixed_vertex_cg(key);
    CHECK(contains(normal, "transform_rows("));
    CHECK(contains(source, "out_clip = float4(d3d_position.x, d3d_position.y, d3d_position.z - d3d_position.w, "
                           "d3d_position.w);"));
    CHECK(contains(source, "float n_dot_l = max(0.0, dot(camera_normal, -light_direction.xyz));"));
    // A pre-transformed program does no transform: the bit changes nothing (the derivation never sets it there).
    CHECK(build_fixed_vertex_cg(gles2_twin(pre_transformed())) == build_fixed_vertex_cg(pre_transformed()));
}

TEST_CASE("fixed vertex Cg: the GLES2 twin compiles to GLES2's position instructions") {
    // The instructions psp2shaderperf -disasm shows for the position in vitaGL's O1 compile of fixed.vert.glsl (the
    // GLES2 arm's cache record of fixed.vert.glsl, spikes note "D15.5 drop-free"): x times row 0, y times row 1, their
    // sum, z times row 2 and the sum, then row 3 added (a mad by {1, 1}, exact) for x and y; z and w sum the same way.
    // The bank's -O3 fast-math program is r3 + z r2 + y r1 + x r0 as three mads instead.
    if (test_support::psp2cgc_path().empty()) {
        MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
        return;
    }
    const auto compiled = test_support::compile_cg(build_fixed_vertex_cg(gles2_twin(fixed_function())), "sce_vp_psp2",
                                                   {"-O1", "-bestprecision", "-fastmath"}, true);
    REQUIRE(compiled.ok);
    if (compiled.perf.empty()) {
        MESSAGE("psp2shaderperf is not beside psp2cgc: the instruction check is skipped");
        return;
    }
    const std::regex sequence(
        "mul\\.f32 +(i\\d)\\.xyzw, sa0\\.xyzw, pa\\d\\.xxxx[^\\n]*\\n[^\\n]*"
        "mul\\.f32 +(i\\d)\\.xyzw, sa4\\.xyzw, pa\\d\\.yyyy[^\\n]*\\n[^\\n]*"
        "add\\.f32 +\\1\\.xyzw, \\1\\.xyzw, \\2\\.xyzw[^\\n]*\\n[^\\n]*"
        "mul\\.f32 +\\2\\.xyzw, sa8\\.xyzw, pa\\d\\.[xz]{4}[^\\n]*\\n[^\\n]*"
        "add\\.f32 +\\1\\.xyzw, \\1\\.xyzw, \\2\\.xyzw[^\\n]*\\n[^\\n]*"
        "mad\\.f32 +o0\\.xy, sa12\\.xy, \\{1, 1\\}, \\1\\.xy");
    CHECK_MESSAGE(std::regex_search(compiled.perf, sequence), compiled.perf);
    // No position product is folded into a mad with the running sum.
    CHECK_FALSE(std::regex_search(compiled.perf, std::regex("mad\\.f32 [^\\n]*sa(0|4|8)\\.xyzw, pa")));
}

TEST_CASE("fixed vertex Cg: a pre-transformed position passes through with its own w") {
    const std::string source = build_fixed_vertex_cg(pre_transformed());
    CHECK(contains(source, "float4 d3d_position = in_position;"));
    CHECK_FALSE(contains(source, "transform_rows"));
}

TEST_CASE("fixed vertex Cg: the clip tail converts depth once and does not negate y") {
    // GXM's negative-Y viewport handles the orientation (spec M17-D9a, orientation paragraph of M17-D4); the GLSL
    // negates y because GL's viewport is bottom-up. A fixed-function program's z is already doubled by the CPU
    // (world_view_proj's z column, UniformPlanner::fixed_block), so its tail subtracts w; a pre-transformed one doubles.
    CHECK(contains(build_fixed_vertex_cg(fixed_function()),
                   "out_clip = float4(d3d_position.x, d3d_position.y, d3d_position.z - d3d_position.w, d3d_position.w);"));
    CHECK(contains(build_fixed_vertex_cg(pre_transformed()), "out_clip = float4(d3d_position.x, d3d_position.y, "
                                                             "2.0 * d3d_position.z - d3d_position.w, d3d_position.w);"));
}

TEST_CASE("fixed vertex Cg: the doubled z column gives the clip z the 2z - w tail gave") {
    // transform_rows is x*row0 + y*row1 + z*row2 + w*row3, left to right. With every row's z doubled, each product and
    // each sum of the z lane is exactly twice the original (scaling by 2 commutes with rounding), so z' - w rounds the
    // same 2z - w the old tail's multiply-add rounded, fused or not. Random projections and positions of the size the
    // game uses, compared bit for bit.
    std::mt19937 engine(0x2D);
    std::uniform_real_distribution<float> entry(-4.0f, 4.0f), coordinate(-2000.0f, 2000.0f);
    const auto bits = [](float value) { uint32_t out; std::memcpy(&out, &value, 4); return out; };
    for (int sample = 0; sample < 200000; ++sample) {
        float rows[4][4];
        for (auto& row : rows) for (float& value : row) value = entry(engine);
        const float position[4] = {coordinate(engine), coordinate(engine), coordinate(engine), 1.0f};
        const auto lane = [&](int column, float scale) {
            float sum = position[0] * (rows[0][column] * scale);
            for (int row = 1; row < 4; ++row) sum = sum + position[row] * (rows[row][column] * scale);
            return sum;
        };
        const float z = lane(2, 1.0f), w = lane(3, 1.0f), doubled = lane(2, 2.0f);
        const float separate = 2.0f * z - w;
        const float fused = float(2.0 * double(z) - double(w));
        const float now = doubled - w;
        if (bits(doubled) != bits(2.0f * z) || bits(now) != bits(separate) || bits(now) != bits(fused)) {
            FAIL_CHECK("sample " << sample << ": z " << z << " w " << w);
            break;
        }
    }
}

TEST_CASE("fixed vertex Cg: .zyxw only for a D3DCOLOR attribute") {
    SUBCASE("neither attribute a D3DCOLOR") {
        CHECK_FALSE(contains(build_fixed_vertex_cg(fixed_function()), ".zyxw"));
        CHECK_FALSE(contains(build_fixed_vertex_cg(pre_transformed()), ".zyxw"));
    }
    SUBCASE("diffuse only") {
        for (const VertexMode mode : {VertexMode::FixedFunction, VertexMode::PreTransformed}) {
            FixedVertexKey key;
            key.mode = mode;
            key.diffuse_d3dcolor = true;
            const std::string source = build_fixed_vertex_cg(key);
            CHECK(contains(source, "out_diffuse = in_diffuse.zyxw;"));
            CHECK(contains(source, "out_specular = in_specular;"));
        }
    }
    SUBCASE("specular only") {
        FixedVertexKey key = fixed_function();
        key.specular_d3dcolor = true;
        const std::string source = build_fixed_vertex_cg(key);
        CHECK(contains(source, "out_diffuse = in_diffuse;"));
        CHECK(contains(source, "out_specular = in_specular.zyxw;"));
    }
    SUBCASE("a lit vertex reads neither colour attribute") {
        FixedVertexKey key = fixed_function();
        key.lighting = true;
        key.diffuse_d3dcolor = true;
        key.specular_d3dcolor = true;
        const std::string source = build_fixed_vertex_cg(key);
        CHECK_FALSE(contains(source, "= in_diffuse"));   // the signature declares the attributes; the body reads none
        CHECK_FALSE(contains(source, "= in_specular"));
        CHECK_FALSE(contains(source, ".zyxw"));
    }
}

TEST_CASE("fixed vertex Cg: a texture matrix takes (u, v, 1, 0)") {
    FixedVertexKey key = fixed_function();
    key.tex_matrix[0] = true;
    const std::string source = build_fixed_vertex_cg(key);
    // Stage 0 uses its matrix, stage 1 does not.
    CHECK(contains(source, "float4(uv.xy, 1.0, 0.0)"));
    CHECK(contains(source, "transform_rows(coordinates, tex_matrix0[0], tex_matrix0[1], tex_matrix0[2], tex_matrix0[3])"));
    CHECK_FALSE(contains(source, "tex_matrix1"));
    // Without any matrix the coordinates are the attribute as it is, and no matrix is declared.
    const std::string plain = build_fixed_vertex_cg(fixed_function());
    CHECK_FALSE(contains(plain, "float4(uv.xy, 1.0, 0.0)"));
    CHECK_FALSE(contains(plain, "tex_matrix"));
}

TEST_CASE("fixed vertex Cg: camera-space-normal texgen is (n, 1), and a matrix still applies to it") {
    FixedVertexKey key = fixed_function();
    key.tex_source[1] = TexSource::CameraSpaceNormal;
    const std::string source = build_fixed_vertex_cg(key);
    CHECK(contains(source, "float4(camera_normal, 1.0)"));
    CHECK(contains(source, "float4(in_normal.xyz, 0.0)"));
    // The camera-space normal is (n, 0) * world_view; world_view is declared because the normal needs it.
    CHECK(contains(source, "world_view[0]"));

    key.tex_matrix[1] = true;
    const std::string with_matrix = build_fixed_vertex_cg(key);
    CHECK(contains(with_matrix, "tex_matrix1[0]"));
    // Texgen output is multiplied by the matrix as it is, with no (u, v, 1, 0) rewrite.
    CHECK_FALSE(contains(with_matrix, "float4(uv.xy, 1.0, 0.0)"));
}

TEST_CASE("fixed vertex Cg: a stage reads UV0 or UV1 as the key says") {
    FixedVertexKey key = fixed_function();
    key.tex_source[0] = TexSource::UV1;
    key.tex_source[1] = TexSource::UV0;
    const std::string source = build_fixed_vertex_cg(key);
    CHECK(contains(source, "float4 uv = in_uv1;"));
    CHECK(contains(source, "float4 uv = in_uv0;"));
    // Stages 2 and 3 always take their own set (spec M5-D5).
    CHECK(contains(source, "out_uv2 = in_uv2;"));
    CHECK(contains(source, "out_uv3 = in_uv3;"));
}

TEST_CASE("fixed vertex Cg: the lit diffuse formula matches the GLSL oracle term for term") {
    FixedVertexKey key = fixed_function();
    key.lighting = true;
    const std::string source = squeeze(build_fixed_vertex_cg(key));
    const std::string glsl = squeeze(read_file(JSRF_SOURCE_DIR "/libs/rhi/src/gles2/shaders/fixed.vert.glsl"));

    // The sum, in the oracle's grouping: ((emissive + ambient) + light_ambient) + (((n.l * Ld) * Md)).
    const std::string sum =
        "material_emissive.rgb + ambient.rgb + light_ambient.rgb + n_dot_l * light_diffuse.rgb * material_diffuse.rgb";
    CHECK(contains(glsl, sum));
    CHECK(contains(source, sum));
    CHECK(contains(glsl, "float n_dot_l = max(0.0, dot(camera_normal, -light_direction.xyz));"));
    CHECK(contains(source, "float n_dot_l = max(0.0, dot(camera_normal, -light_direction.xyz));"));
    // saturate(x) is clamp(x, 0, 1); the alpha is the material's, saturated.
    CHECK(contains(source, "float4(saturate(" + sum + "), saturate(material_diffuse.a))"));
    // SPECULARENABLE is 0 on every lit draw (M3b facts section 8).
    CHECK(contains(source, "out_specular = float4(0.0, 0.0, 0.0, 0.0);"));
}

TEST_CASE("fixed vertex Cg: an unlit vertex has no lighting code and declares no light uniform") {
    const std::string source = build_fixed_vertex_cg(fixed_function());
    CHECK_FALSE(contains(source, "n_dot_l"));
    CHECK_FALSE(contains(source, "light_direction"));
    CHECK_FALSE(contains(source, "material_emissive"));
}

TEST_CASE("fixed vertex Cg: a pre-transformed stage reads UV1 when its source is UV1 and UV0 otherwise") {
    FixedVertexKey key = pre_transformed();
    key.tex_source[0] = TexSource::UV1;
    key.tex_source[1] = TexSource::UV0;
    std::string source = build_fixed_vertex_cg(key);
    CHECK(contains(source, "out_uv0 = in_uv1;"));
    CHECK(contains(source, "out_uv1 = in_uv0;"));

    // CameraSpaceNormal is not a pre-transformed source; like the GLSL, anything but UV1 selects UV0.
    key.tex_source[0] = TexSource::CameraSpaceNormal;
    key.tex_source[1] = TexSource::UV1;
    source = build_fixed_vertex_cg(key);
    CHECK(contains(source, "out_uv0 = in_uv0;"));
    CHECK(contains(source, "out_uv1 = in_uv1;"));

    // No matrices, no lighting and no vertex uniforms in a pre-transformed program, whatever the key's other fields.
    key.lighting = true;
    key.tex_matrix[0] = key.tex_matrix[1] = true;
    source = build_fixed_vertex_cg(key);
    CHECK_FALSE(contains(source, "register_buffer"));
    CHECK_FALSE(contains(source, "BUFFER"));
    CHECK_FALSE(contains(source, "tex_matrix"));
    CHECK_FALSE(contains(source, "n_dot_l"));
    CHECK(contains(source, "out_uv2 = in_uv2;"));
    CHECK(contains(source, "out_uv3 = in_uv3;"));
}

TEST_CASE("fixed vertex Cg: PSIZE is written only for points, as max(1, size) with a PointSize attribute") {
    for (const VertexMode mode : {VertexMode::FixedFunction, VertexMode::PreTransformed}) {
        FixedVertexKey key;
        key.mode = mode;

        // Not points: no PSIZE output, and the PointSize attribute is not read even when the layout has one.
        CHECK_FALSE(contains(build_fixed_vertex_cg(key), "PSIZE"));
        key.point_size_input = true;
        CHECK_FALSE(contains(build_fixed_vertex_cg(key), "PSIZE"));
        CHECK_FALSE(contains(build_fixed_vertex_cg(key), "in_point_size"));

        // Points without the attribute: size 1.
        key.point_size_input = false;
        key.points = true;
        std::string source = build_fixed_vertex_cg(key);
        CHECK(contains(source, "out float out_point_size : PSIZE"));
        CHECK(contains(source, "out_point_size = 1.0;"));
        CHECK_FALSE(contains(source, "in_point_size"));

        // Points with the attribute: max(1, s).
        key.point_size_input = true;
        source = build_fixed_vertex_cg(key);
        CHECK(contains(source, "out float out_point_size : PSIZE"));
        CHECK(contains(source, "out_point_size = max(1.0, in_point_size);"));
    }
}

TEST_CASE("fixed vertex Cg: TEXCOORD outputs are contiguous from TEXCOORD0 in every program") {
    for (const VertexMode mode : {VertexMode::FixedFunction, VertexMode::PreTransformed}) {
        for (const bool points : {false, true}) {
            FixedVertexKey key;
            key.mode = mode;
            key.points = points;
            const std::string source = build_fixed_vertex_cg(key);
            std::set<int> indices;
            const std::regex pattern(R"(out float4 \w+ : TEXCOORD(\d+))");
            for (auto it = std::sregex_iterator(source.begin(), source.end(), pattern); it != std::sregex_iterator();
                 ++it)
                indices.insert(std::stoi((*it)[1].str()));
            CHECK(indices == std::set<int>{0, 1, 2, 3});
            // For a stage fragment program: TEXCOORD0 and TEXCOORD1, float2, still one range from 0.
            key.stage_fragment = true;
            const std::string stage = build_fixed_vertex_cg(key);
            std::set<int> stage_indices;
            const std::regex any(R"(out float\d? \w+ : TEXCOORD(\d+))");
            for (auto it = std::sregex_iterator(stage.begin(), stage.end(), any); it != std::sregex_iterator(); ++it)
                stage_indices.insert(std::stoi((*it)[1].str()));
            CHECK(stage_indices == std::set<int>{0, 1});
        }
    }
}

TEST_CASE("fixed vertex Cg: for a stage fragment program only COLOR0 and TEXCOORD0/1.xy are written, with the same values") {
    // A stage program reads COLOR0 and the .xy of TEXCOORD0 and TEXCOORD1 (gles2/stage_source.cpp NativeCg). Every value
    // the stage-output program writes is the full program's, computed by the same text; the rest are not written.
    for (const FixedVertexKey& base : {fixed_function(), pre_transformed()}) {
        for (const bool lit : {false, true}) {
            for (const bool matrix : {false, true}) {
                FixedVertexKey full = base;
                full.lighting = lit;
                full.tex_matrix[0] = matrix;
                full.tex_source[1] = TexSource::UV1;
                FixedVertexKey staged = full;
                staged.stage_fragment = true;
                const std::string all = build_fixed_vertex_cg(full), stage = build_fixed_vertex_cg(staged);
                CHECK(contains(stage, "out float4 out_clip : POSITION, out float4 out_diffuse : COLOR0,"));
                CHECK(contains(stage, "out float2 out_uv0 : TEXCOORD0, out float2 out_uv1 : TEXCOORD1"));
                for (const char* gone : {"COLOR1", "TEXCOORD2", "TEXCOORD3", "out_specular", "out_uv2", "out_uv3"})
                    CHECK_MESSAGE(!contains(stage, gone), gone);
                // The same position and colour lines, and each UV is the full program's coordinates' .xy.
                const auto lines_with = [](const std::string& source, const std::string& part) {
                    std::vector<std::string> found;
                    std::istringstream in(source);
                    for (std::string line; std::getline(in, line);)
                        if (line.find(part) != std::string::npos) found.push_back(line);
                    return found;
                };
                CHECK(lines_with(stage, "out_clip =") == lines_with(all, "out_clip ="));
                CHECK(lines_with(stage, "d3d_position =") == lines_with(all, "d3d_position ="));
                CHECK(lines_with(stage, "out_diffuse") .size() == lines_with(all, "out_diffuse").size());
                for (const std::string& line : lines_with(all, "out_uv0 =")) {
                    const std::string staged_line = line.substr(0, line.size() - 1) + ".xy;";
                    CHECK_MESSAGE(contains(stage, staged_line), staged_line);
                }
                for (const std::string& line : lines_with(all, "out_uv1 =")) {
                    const std::string staged_line = line.substr(0, line.size() - 1) + ".xy;";
                    CHECK_MESSAGE(contains(stage, staged_line), staged_line);
                }
            }
        }
    }
}

TEST_CASE("fixed vertex Cg: VertexUniforms is one register_buffer block at the C++ struct's offsets") {
    using rhi::gxm::m17::vertex_uniform_fields;

    // The table is the struct's layout: contiguous float4 rows covering all 352 bytes.
    size_t expected = 0;
    for (const auto& field : vertex_uniform_fields()) {
        CHECK_MESSAGE(field.offset == expected, field.name);
        expected += size_t(field.rows) * 16;
    }
    CHECK(expected == sizeof(rhi::VertexUniforms));

    // A fully-loaded key declares every field, in struct order, bound to BUFFER[0].
    FixedVertexKey key = fixed_function();
    key.lighting = true;
    key.tex_matrix[0] = key.tex_matrix[1] = true;
    const std::string source = build_fixed_vertex_cg(key);
    CHECK(contains(source, "#pragma register_buffer BUFFER[0]"));
    CHECK(source.find("#pragma register_buffer BUFFER[0]") < source.find("uniform float4"));
    const auto declared = buffer_declarations(source);
    REQUIRE(declared.size() == vertex_uniform_fields().size());
    size_t offset = 0;
    for (size_t i = 0; i < declared.size(); ++i) {
        const auto& field = vertex_uniform_fields()[i];
        CHECK_MESSAGE(declared[i].name == field.name, field.name);
        CHECK_MESSAGE(declared[i].rows == field.rows, field.name);
        CHECK_MESSAGE(offset == field.offset, field.name);   // the running offset of the declarations
        offset += size_t(declared[i].rows) * 16;
    }
    CHECK(offset == sizeof(rhi::VertexUniforms));
}

TEST_CASE("fixed vertex Cg: a program declares the prefix of VertexUniforms it reads, at the same offsets") {
    using rhi::gxm::m17::vertex_uniform_fields;
    const auto& fields = vertex_uniform_fields();
    auto declared_names = [](const FixedVertexKey& key) {
        std::vector<std::string> names;
        for (const auto& declaration : buffer_declarations(build_fixed_vertex_cg(key))) names.push_back(declaration.name);
        return names;
    };
    auto prefix = [&](size_t count) {
        std::vector<std::string> names;
        for (size_t i = 0; i < count; ++i) names.push_back(fields[i].name);
        return names;
    };

    // Unlit, no texgen, no matrix: only WORLD*VIEW*PROJECTION.
    CHECK(declared_names(fixed_function()) == prefix(1));
    // The normal matrix is read by camera-space-normal texgen...
    FixedVertexKey key = fixed_function();
    key.tex_source[0] = TexSource::CameraSpaceNormal;
    CHECK(declared_names(key) == prefix(2));
    // ...a texture matrix pulls in the fields before it, as padding in the block (the fields keep their offsets)...
    key = fixed_function();
    key.tex_matrix[1] = true;
    CHECK(declared_names(key) == prefix(4));
    // ...and lighting needs the whole block.
    key = fixed_function();
    key.lighting = true;
    CHECK(declared_names(key) == prefix(fields.size()));
    // A pre-transformed program has none.
    CHECK(declared_names(pre_transformed()).empty());
}

TEST_CASE("fixed vertex Cg: a key that names the NV2A mode has no fixed program") {
    FixedVertexKey key;
    key.mode = VertexMode::Nv2a;
    CHECK(build_fixed_vertex_cg(key).empty());
}

TEST_CASE("fixed vertex Cg: the source is deterministic and distinct per program") {
    FixedVertexKey a = fixed_function();
    FixedVertexKey b = fixed_function();
    b.lighting = true;
    CHECK(build_fixed_vertex_cg(a) == build_fixed_vertex_cg(a));
    CHECK(build_fixed_vertex_cg(a) != build_fixed_vertex_cg(b));
}

namespace {

// Every key the struct can express: both modes, and every combination of the other fields (4608 keys). The emitter
// ignores fields a mode does not read, so many keys share a source; each distinct source is compiled once.
std::vector<FixedVertexKey> every_key() {
    std::vector<FixedVertexKey> keys;
    const TexSource sources[3] = {TexSource::UV0, TexSource::UV1, TexSource::CameraSpaceNormal};
    for (const VertexMode mode : {VertexMode::FixedFunction, VertexMode::PreTransformed})
        for (unsigned bits = 0; bits < 2 * 2 * 2 * 2 * 2 * 2 * 2; ++bits)
            for (unsigned s0 = 0; s0 < 3; ++s0)
                for (unsigned s1 = 0; s1 < 3; ++s1) {
                    FixedVertexKey key;
                    key.mode = mode;
                    key.lighting = bits & 1;
                    key.tex_matrix[0] = bits & 2;
                    key.tex_matrix[1] = bits & 4;
                    key.diffuse_d3dcolor = bits & 8;
                    key.specular_d3dcolor = bits & 16;
                    key.point_size_input = bits & 32;
                    key.points = bits & 64;
                    key.tex_source[0] = sources[s0];
                    key.tex_source[1] = sources[s1];
                    keys.push_back(key);
                    key.stage_fragment = true;   // the outputs of a stage fragment program
                    keys.push_back(key);
                }
    return keys;
}

}  // namespace

TEST_CASE("fixed vertex Cg: fixed_vertex_attributes_read names exactly the attributes the body reads") {
    using rhi::gxm::m17::fixed_vertex_attributes_read;
    const char* const names[9] = {"in_position", "in_normal", "in_diffuse", "in_specular", "in_uv0",
                                  "in_uv1",      "in_uv2",    "in_uv3",      "in_point_size"};
    for (const FixedVertexKey& key : every_key()) {
        const std::string source = build_fixed_vertex_cg(key);
        // main's signature declares the attributes; its body starts after the signature's closing ") {".
        const std::string body = source.substr(source.find(") {\n", source.find("void main(")) + 4);
        uint32_t read = 0;
        for (unsigned slot = 0; slot < 9; ++slot) {
            if (std::regex_search(body, std::regex("\\b" + std::string(names[slot]) + "\\b"))) read |= 1u << slot;
        }
        CHECK(fixed_vertex_attributes_read(key) == read);
    }
    FixedVertexKey nv2a;
    nv2a.mode = VertexMode::Nv2a;
    CHECK(fixed_vertex_attributes_read(nv2a) == 0);
}

TEST_CASE("fixed vertex Cg: psp2cgc -O3 compiles the program of every key") {
    if (test_support::psp2cgc_path().empty()) {
        MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
        return;
    }
    std::set<std::string> sources;
    for (const FixedVertexKey& key : every_key()) sources.insert(build_fixed_vertex_cg(key));
    // 1152 fixed-function keys collapse to 540 programs (432 unlit + 108 lit: a lit program ignores the colour
    // formats, and a program that is not for points ignores the PointSize attribute), and 1152 pre-transformed
    // keys to 48 (their texture matrices, lighting and CameraSpaceNormal sources are not in the program). With
    // stage_fragment the specular format is not read either: 216 unlit + 108 lit fixed-function and 24 pre-transformed.
    CHECK(sources.size() == 588 + 348);

    // One compile at a time: with several in parallel psp2cgc intermittently fails to open its input file on Windows
    // ("permission denied", seen with 8 workers), and 588 serial compiles take under a minute.
    size_t failures = 0;
    for (const std::string& source : sources) {
        const auto result = test_support::compile_cg(source, "sce_vp_psp2", {"-O3"});
        CHECK(result.ran);
        if (!result.ok && failures++ < 3) FAIL_CHECK(result.output << "\n--- source ---\n" << source);
    }
    CHECK(failures == 0);
}
