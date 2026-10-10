// The vertex half of fixed-function draws (spec M3b §4.4): transforms, texture-coordinate sources and matrices, and
// lighting. Each test sets every state it reads, so it does not depend on the default-state task's values.
#include <doctest/doctest.h>

#include <initializer_list>

#include "d3d_fixture.h"
#include "fixed_function.h"
#include "frame_builder.h"
#include "shadows.h"

using namespace xd3d8;

namespace {

// FVFs (facts §6; survey §2.2).
constexpr DWORD kFvfXyzNormalTex1 = 0x112;
constexpr DWORD kFvfXyzTex2 = 0x202;            // the city: two UV sets
constexpr DWORD kFvfXyzTex1 = 0x102;            // no normal
constexpr DWORD kFvfXyzDiffuseSpecTex1 = 0x1C2; // the sky: one UV set
constexpr DWORD kFvfXyzRhwDiffuseSpecTex1 = 0x1C4;
// State numbers (facts §5, §7).
constexpr DWORD kLighting = 92, kAmbient = 105, kTextureTransformFlags = 21;

void set_render_state(DWORD state, DWORD value) {
    detail::shadows().write(detail::kRenderStateBase + state * 4, value);
}
void set_stage_state(DWORD stage, DWORD state, DWORD value) {
    detail::shadows().write(detail::kTextureStateBase + stage * detail::kTextureStageStride + state * 4, value);
}
D3DMATRIX matrix(std::initializer_list<float> rows) {
    D3DMATRIX m{};
    int i = 0;
    for (float value : rows) {
        m.m[i / 4][i % 4] = value;
        ++i;
    }
    return m;
}
const D3DMATRIX kIdentity = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1});

// Lighting off, stages 0 and 1 on their own UV set with no texture transform, identity transforms: then each test
// changes only what it checks.
void baseline() {
    set_render_state(kLighting, 0);
    set_render_state(kAmbient, 0);
    for (DWORD stage = 0; stage < 2; ++stage) {
        D3DDevice_SetTextureState_TexCoordIndex(stage, stage);
        set_stage_state(stage, kTextureTransformFlags, 0);
    }
    for (DWORD t : {0u, 1u, 2u, 3u, 6u}) D3DDevice_SetTransform(t, g(&kIdentity));
}

// A key whose pixel stages 0 and 1 are active, as pixel_key() leaves it for a two-texture draw.
rhi::ProgramKey two_active_stages() {
    rhi::ProgramKey key;
    key.stages[0].color_op = rhi::StageOp::Modulate;
    key.stages[1].color_op = rhi::StageOp::Modulate;
    return key;
}

void check_row(const float* m, int row, float a, float b, float c, float d) {
    CAPTURE(row);
    CHECK(m[row * 4 + 0] == a);
    CHECK(m[row * 4 + 1] == b);
    CHECK(m[row * 4 + 2] == c);
    CHECK(m[row * 4 + 3] == d);
}

}  // namespace

TEST_CASE("world_view_proj is WORLD0 x VIEW x PROJECTION and world_view is WORLD0 x VIEW") {
    D3dFixture f;
    create_jsrf_device();
    baseline();
    const D3DMATRIX world = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1});      // translate (1, 2, 3)
    const D3DMATRIX view = matrix({2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 2, 0, 0, 0, 0, 1});       // scale 2
    const D3DMATRIX projection = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0.5f, 1, 0, 0, -0.5f, 0});
    D3DDevice_SetTransform(6, g(&world));
    D3DDevice_SetTransform(0, g(&view));
    D3DDevice_SetTransform(1, g(&projection));
    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK(key.vertex == rhi::VertexMode::FixedFunction);
    // WV = W x V (row vectors: world first): diag 2, translation (1, 2, 3) * 2 = (2, 4, 6).
    check_row(u.world_view, 0, 2, 0, 0, 0);
    check_row(u.world_view, 3, 2, 4, 6, 1);
    // WVP = WV x P: row 2 = 2 * P row 2 = (0, 0, 1, 2); row 3 = 2 P0 + 4 P1 + 6 P2 + P3 = (2, 4, 3 - 0.5, 6 + 0).
    check_row(u.world_view_proj, 0, 2, 0, 0, 0);
    check_row(u.world_view_proj, 1, 0, 2, 0, 0);
    check_row(u.world_view_proj, 2, 0, 0, 1, 2);
    check_row(u.world_view_proj, 3, 2, 4, 2.5f, 6);
}

TEST_CASE("lighting takes the material, AMBIENT and the first enabled directional light in camera space") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    baseline();
    set_render_state(kLighting, 1);
    set_render_state(kAmbient, 0x00FF8000);   // D3DCOLOR: R 1, G 128/255, B 0
    D3DMATERIAL8 material{};
    material.Diffuse = {0.5f, 0.5f, 0.5f, 0.8f};
    material.Ambient = {1.0f, 0.5f, 0.25f, 1.0f};
    material.Emissive = {0.1f, 0.2f, 0.3f, 0.0f};
    D3DDevice_SetMaterial(g(&material));
    // VIEW = a 90-degree turn about y (row vectors): rows (0, 0, -1), (0, 1, 0), (1, 0, 0).
    const D3DMATRIX view = matrix({0, 0, -1, 0, 0, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 1});
    D3DDevice_SetTransform(0, g(&view));
    D3DLIGHT8 sun{};
    sun.Type = 3;   // D3DLIGHT_DIRECTIONAL
    sun.Diffuse = {1.0f, 0.5f, 0.25f, 1.0f};
    sun.Ambient = {0.2f, 0.2f, 0.2f, 1.0f};
    sun.Direction = {0.0f, 0.0f, 2.0f};
    D3DDevice_SetLight(0, g(&sun));
    D3DDevice_LightEnable(0, 1);
    D3DLIGHT8 point{};
    point.Type = 1;   // D3DLIGHT_POINT: not drawn
    D3DDevice_SetLight(1, g(&point));
    D3DDevice_LightEnable(1, 1);
    D3DDevice_SetLight(2, g(&sun));   // a second directional light: not drawn
    D3DDevice_LightEnable(2, 1);

    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK(key.lighting);
    // (0, 0, 2) x VIEW = 2 * row 2 = (2, 0, 0), normalised.
    CHECK(u.light_direction[0] == 1.0f);
    CHECK(u.light_direction[1] == 0.0f);
    CHECK(u.light_direction[2] == 0.0f);
    CHECK(u.light_direction[3] == 0.0f);
    CHECK(u.light_diffuse[1] == 0.5f);
    CHECK(u.light_ambient[0] == doctest::Approx(0.2f));    // La x Ma = (0.2, 0.1, 0.05)
    CHECK(u.light_ambient[1] == doctest::Approx(0.1f));
    CHECK(u.light_ambient[2] == doctest::Approx(0.05f));
    CHECK(u.ambient[0] == 1.0f);                           // AMBIENT x Ma = (1, 128/255 * 0.5, 0)
    CHECK(u.ambient[1] == doctest::Approx(128.0f / 255.0f * 0.5f));
    CHECK(u.ambient[2] == 0.0f);
    CHECK(u.material_diffuse[3] == 0.8f);                  // the lit alpha
    CHECK(u.material_emissive[2] == 0.3f);
    CHECK(count_log_lines_starting_with("fixed-function lighting: only directional lights are drawn") == 1);
    CHECK(count_log_lines_starting_with("fixed-function lighting: more than one enabled directional light") == 1);
}

TEST_CASE("no lighting with LIGHTING 0, for XYZRHW, or without normals") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    baseline();
    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK_FALSE(key.lighting);
    set_render_state(kLighting, 1);   // the XDK default (facts §5), on with XYZRHW draws too (facts §8)
    detail::fixed_function_program(detail::device(), kFvfXyzRhwDiffuseSpecTex1, key, u);
    CHECK_FALSE(key.lighting);        // D3D never lights pre-transformed vertices: no warning either
    CHECK(count_log_lines_starting_with("fixed-function lighting") == 0);
    detail::fixed_function_program(detail::device(), kFvfXyzTex1, key, u);
    CHECK_FALSE(key.lighting);
    CHECK(count_log_lines_starting_with("fixed-function lighting: LIGHTING without vertex normals") == 1);
}

TEST_CASE("TEXCOORDINDEX picks the UV set; CAMERASPACENORMAL picks the normal") {
    D3dFixture f;
    create_jsrf_device();
    baseline();
    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzTex2, key, u);   // TCI = stage (the defaults)
    CHECK(key.tex_source[0] == rhi::TexSource::UV0);
    CHECK(key.tex_source[1] == rhi::TexSource::UV1);
    CHECK_FALSE(key.tex_matrix[0]);
    CHECK_FALSE(key.tex_matrix[1]);
    D3DDevice_SetTextureState_TexCoordIndex(1, 0x10001);   // CAMERASPACENORMAL (the high word; facts §7)
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK(key.tex_source[1] == rhi::TexSource::CameraSpaceNormal);
}

TEST_CASE("COUNT2 texture matrices go up as the game set them, for UV sets and generated coordinates alike") {
    D3dFixture f;
    create_jsrf_device();
    baseline();
    const D3DMATRIX scroll = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0.25f, 0.5f, 1, 0, 0, 0, 0, 1});   // 2D translate in row 2
    const D3DMATRIX sphere = matrix({0.5f, 0, 0, 0, 0, -0.5f, 0, 0, 0, 0, 1, 0, 0.5f, 0.5f, 0, 1});
    D3DDevice_SetTransform(2, g(&scroll));   // TEXTURE0
    D3DDevice_SetTransform(3, g(&sphere));   // TEXTURE1
    set_stage_state(0, kTextureTransformFlags, 2);   // COUNT2
    set_stage_state(1, kTextureTransformFlags, 2);
    D3DDevice_SetTextureState_TexCoordIndex(1, 0x10000);
    rhi::ProgramKey key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzNormalTex1, key, u);
    CHECK(key.tex_matrix[0]);
    CHECK(key.tex_matrix[1]);
    // D3D feeds a UV set to the matrix as (u, v, 1, 0), and so does the fixed vertex program (fixed.vs.hlsl), so the
    // matrix goes up unchanged: (u, v, 1, 0) x M = u M[0] + v M[1] + M[2] = (u + 0.25, v + 0.5, 1, 0).
    check_row(u.tex_matrix[0], 0, 1, 0, 0, 0);
    check_row(u.tex_matrix[0], 1, 0, 1, 0, 0);
    check_row(u.tex_matrix[0], 2, 0.25f, 0.5f, 1, 0);
    check_row(u.tex_matrix[0], 3, 0, 0, 0, 1);
    // The camera-space normal is fed as (nx, ny, nz, 1) by both: the matrix as set too.
    check_row(u.tex_matrix[1], 1, 0, -0.5f, 0, 0);
    check_row(u.tex_matrix[1], 3, 0.5f, 0.5f, 0, 1);
}

TEST_CASE("texture-coordinate problems warn only for stages the pixel key uses") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    baseline();
    rhi::ProgramKey key;   // stage 1 inactive (Disable): its TCI of 1 with a one-set FVF is harmless
    key.stages[0].color_op = rhi::StageOp::Modulate;
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzDiffuseSpecTex1, key, u);
    CHECK(key.tex_source[1] == rhi::TexSource::UV0);
    CHECK(count_log_lines_starting_with("fixed-function texgen") == 0);
    key = two_active_stages();   // now stage 1 is used and names a UV set the vertices do not have
    detail::fixed_function_program(detail::device(), kFvfXyzDiffuseSpecTex1, key, u);
    CHECK(key.tex_source[1] == rhi::TexSource::UV0);
    CHECK(count_log_lines_starting_with("fixed-function texgen: TEXCOORDINDEX names a UV set") == 1);
    D3DDevice_SetTextureState_TexCoordIndex(0, 0x10000);   // CAMERASPACENORMAL on vertices without normals
    detail::fixed_function_program(detail::device(), kFvfXyzTex1, key, u);
    CHECK(key.tex_source[0] == rhi::TexSource::UV0);
    CHECK(count_log_lines_starting_with("fixed-function texgen: CAMERASPACENORMAL without vertex normals") == 1);
}

TEST_CASE("a fixed-function DrawVertices carries the vertex state") {
    D3dFixture f;
    create_jsrf_device();
    baseline();
    const D3DMATRIX world = matrix({1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 2, 3, 1});
    D3DDevice_SetTransform(6, g(&world));
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(3 * 32, 0, 0, 0, out(vb)) == kS_OK);   // FVF 0x112: 12 + 12 + 8 = 32 bytes
    BYTE* data = nullptr;
    REQUIRE(D3DVertexBuffer_Lock(gp(vb), 0, 0, out(data), 0) == kS_OK);
    for (int i = 0; i < 3 * 32; ++i) data[i] = 0;
    D3DDevice_SetStreamSource(0, gp(vb), 32);
    D3DDevice_SetVertexShader(kFvfXyzNormalTex1);
    D3DDevice_DrawVertices(5 /*TRIANGLELIST*/, 0, 3);
    const rhi::FrameList& frame = detail::frame();
    REQUIRE(frame.draws().size() == 1);
    const rhi::DrawCall& call = frame.draws()[0];
    CHECK(call.program.vertex == rhi::VertexMode::FixedFunction);
    check_row(call.vertex_uniforms.world_view_proj, 3, 1, 2, 3, 1);   // identity VIEW and PROJECTION
    check_row(call.vertex_uniforms.world_view, 3, 1, 2, 3, 1);        // the normal matrix, new in this task
}

// Spec M5-D5: under a pixel shader pixel_key leaves every fixed-function stage Disable, yet the combiners still read
// stages 0 and 1 by their texture modes, so their coordinates follow TEXCOORDINDEX, texgen and the texture matrix.
TEST_CASE("under a pixel shader, a stage whose texture mode is not NONE keeps its coordinate source and matrix") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    baseline();
    rhi::ProgramKey key;
    key.combiners = true;                         // stages 0 and 1 stay Disable, as pixel_key leaves them
    set_render_state(117, 0x01 | (0x01 << 5));   // PSTEXTUREMODES: PROJECT2D on stages 0 and 1, NONE on 2 and 3
    set_stage_state(0, kTextureTransformFlags, 2);   // COUNT2 on stage 0
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzTex2, key, u);
    CHECK(key.tex_source[0] == rhi::TexSource::UV0);
    CHECK(key.tex_source[1] == rhi::TexSource::UV1);   // TEXCOORDINDEX 1 (the default), not UV set 0
    CHECK(key.tex_matrix[0]);
    CHECK_FALSE(key.tex_matrix[1]);
    // Stage 1 in mode NONE reads no coordinates: its UV set 1, which this FVF lacks, is not warned about.
    set_render_state(117, 0x01);
    detail::fixed_function_program(detail::device(), kFvfXyzDiffuseSpecTex1, key, u);
    CHECK(key.tex_source[1] == rhi::TexSource::UV0);
    CHECK(count_log_lines_starting_with("fixed-function texgen") == 0);
}

TEST_CASE("under a pixel shader, stages 2 and 3 read UV sets 2 and 3 as they are, and say so when told otherwise") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    baseline();
    rhi::ProgramKey key;
    key.combiners = true;
    set_render_state(117, 0x01 << 10);   // PROJECT2D on stage 2 only
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzTex2, key, u);   // TEXCOORDINDEX 2: its own set
    CHECK(count_log_lines_starting_with("pixel-shader stage coordinates") == 0);
    D3DDevice_SetTextureState_TexCoordIndex(2, 0);   // stage 2 asks for UV set 0, which the vertex program ignores
    detail::fixed_function_program(detail::device(), kFvfXyzTex2, key, u);
    CHECK(count_log_lines_starting_with("pixel-shader stage coordinates") == 1);
}

TEST_CASE("fixed-function pixel stages ignore coordinate state on stages 2 and 3") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    baseline();
    // A combiner draw can leave this state behind; the next two-stage fixed-function draw must ignore it (M5-D5).
    for (DWORD stage : {2u, 3u}) {
        D3DDevice_SetTextureState_TexCoordIndex(stage, 0);
        set_stage_state(stage, kTextureTransformFlags, 2);
    }
    auto key = two_active_stages();
    rhi::VertexUniforms u{};
    detail::fixed_function_program(detail::device(), kFvfXyzTex2, key, u);
    CHECK(key.tex_source[0] == rhi::TexSource::UV0);
    CHECK(key.tex_source[1] == rhi::TexSource::UV1);
    CHECK(count_log_lines_starting_with("pixel-shader stage coordinates") == 0);
}
