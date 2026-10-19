// A draw decided by the front and produced by the back (spec M18-D4.1, plan Task T2.5): each decision today's
// record_draw made is made at the point it made it, so the frame, the counters and the vertex constants come out as
// they did.
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "../xshader/microcode_builder.h"
#include "d3d_fixture.h"
#include "frame_builder.h"
#include "shaders.h"
#include "vertex_path.h"
#include "vertex_program.h"

using namespace xd3d8;

namespace {

// FVF 0x042 (XYZ | DIFFUSE), 16 bytes.
struct ColorVertex {
    float x, y, z;
    uint32_t diffuse;
};

// vs144's declaration (STREAM(0), v0 FLOAT3, v1 FLOAT3, v2 FLOAT2) and a 32-byte vertex for it.
const DWORD kVs144Declaration[] = {0x20000000, 0x40320000, 0x40320001, 0x40220002, 0xFFFFFFFF};
struct ShaderVertex {
    float position[3];
    float normal[3];
    float uv[2];
};

DWORD create_vs144_like_shader() {
    const std::vector<uint32_t> program = xshader_test::vs144_like_program();
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g(kVs144Declaration, 5), g(program.data(), program.size()), g(&handle), 0) ==
            kS_OK);
    for (const xshader_test::ConstantValue& k : xshader_test::vs144_like_constants()) {
        const float value[4] = {k.x, k.y, k.z, k.w};
        D3DDevice_SetVertexShaderConstant(k.reg, g_as<float>(value), 1);
    }
    return handle;
}

struct GpuRecording {
    explicit GpuRecording(bool on) { set_gpu_vertex_recording(on); }
    ~GpuRecording() { set_gpu_vertex_recording(false); }
};

const std::vector<rhi::Command> kOpenFrame = {rhi::Command::BeginFrame, rhi::Command::BeginPass};

}  // namespace

TEST_CASE("M18-D4.1: converted_index_count is the size of the indices converted_indices makes") {
    using detail::PrimConversion;
    std::vector<uint16_t> out;
    for (const PrimConversion conversion :
         {PrimConversion::LineLoopToStrip, PrimConversion::FanToTriangles, PrimConversion::QuadListToTriangles,
          PrimConversion::QuadStripToTriangles}) {
        size_t wrong = 0;
        for (uint32_t n = 0; n <= 4096; ++n) {
            detail::converted_indices(conversion, n, out);
            wrong += detail::converted_index_count(conversion, n) != out.size();
        }
        CHECK(wrong == 0);
    }
    CHECK(detail::converted_index_count(PrimConversion::Direct, 77) == 77);
}

TEST_CASE("M18-D4.1: a draw opens the frame where today's code first called frame(), a refused program draw included") {
    D3dFixture f;
    create_jsrf_device();
    const ColorVertex tri[3] = {};
    // A draw prepare() skips (an FVF with bits that are not FVF bits) never reached frame(): no frame opens.
    D3DDevice_SetVertexShader(0x2042);
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(tri), sizeof(ColorVertex));
    CHECK_FALSE(detail::device().recording_open);
    // A vertex-program draw refused by its declaration (a stride shorter than its 32 bytes): today's code passed frame()
    // to record_program_vertices before it checked, so the frame opens, with nothing in it.
    const DWORD handle = create_vs144_like_shader();
    D3DDevice_SetVertexShader(handle);
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(tri), sizeof(ColorVertex));
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::Decl)] == 1);
    CHECK(detail::device().recording_open);
    CHECK(detail::device().back_recorder.recording().commands() == kOpenFrame);
}

TEST_CASE("M18-D4.1: a program draw refused after its viewport registers still writes them, as today's code did") {
    D3dFixture f;
    create_jsrf_device();
    // A shader made with GPU recording off has no GPU program; drawn with recording on, it is refused after
    // write_viewport_constants (no GPU program, Vsh).
    const DWORD handle = create_vs144_like_shader();
    GpuRecording on(true);
    const D3DVIEWPORT8 vp{0, 0, 640, 480, 0.0f, 1.0f};
    D3DDevice_SetViewport(g(&vp));
    const detail::BackState& state = detail::device().back_recorder.state();
    const uint64_t before = state.vs_constant_generation;
    REQUIRE(state.vs_constants[-38 + 96][0] != 320.0f);   // not yet written
    D3DDevice_SetVertexShader(handle);
    const ShaderVertex v[3] = {};
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(v), sizeof(ShaderVertex));
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::Vsh)] == 1);
    CHECK(state.vs_constants[-38 + 96][0] == 320.0f);     // c[-38] = (W/2, -H/2, ...)
    CHECK(state.vs_constants[-37 + 96][1] == 240.53125f); // c[-37] = (..., H/2 + 0.53125, ...)
    CHECK(state.vs_constant_generation > before);
    // Drawn again with the same viewport, the registers are rewritten with the same bytes: no new generation.
    const uint64_t after = state.vs_constant_generation;
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(v), sizeof(ShaderVertex));
    CHECK(state.vs_constant_generation == after);
    CHECK(detail::frame().draws().empty());
}

TEST_CASE("M18-D4.1: the draw packet names the shader SetVertexShader selected") {
    D3dFixture f;
    create_jsrf_device();
    GpuRecording on(true);
    const DWORD handle = create_vs144_like_shader();
    const D3DVIEWPORT8 vp{0, 0, 640, 480, 0.0f, 1.0f};
    D3DDevice_SetViewport(g(&vp));
    D3DDevice_SetVertexShader(handle);
    const ShaderVertex v[3] = {};
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(v), sizeof(ShaderVertex));
    const detail::VertexShaderState* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr);
    REQUIRE(detail::frame().draws().size() == 1);
    const rhi::DrawCall& draw = detail::frame().draws()[0];
    REQUIRE(bool(draw.vertex_data));
    CHECK(draw.vertex_data->shader_snapshot() == shader->gpu_program);
    CHECK(draw.program.vertex == rhi::VertexMode::Nv2a);
}

TEST_CASE("M18-D4.2: a snapshot goes to the back once per change, and its values are computed once per generation") {
    D3dFixture f;
    create_jsrf_device();
    D3DDevice_SetVertexShader(0x042);
    const ColorVertex tri[3] = {{0, 0, 0, 0xFFFFFFFF}, {1, 0, 0, 0xFFFFFFFF}, {0, 1, 0, 0xFFFFFFFF}};
    const detail::BackRecorder::Counts& counts = detail::device().back_recorder.counts();
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(tri), sizeof(ColorVertex));
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(tri), sizeof(ColorVertex));   // the same state
    CHECK(counts.snapshots == 1);
    CHECK(counts.pixel_halves == 1);
    f.set_render_state(61, 0x40);   // ALPHAREF, which only the pixel uniforms read
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(tri), sizeof(ColorVertex));
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(tri), sizeof(ColorVertex));
    CHECK(counts.snapshots == 2);
    CHECK(counts.pixel_halves == 2);
    REQUIRE(detail::frame().draws().size() == 4);
    CHECK(detail::frame().draws()[1].pixel_uniforms.alpha_ref == 0.0f);
    CHECK(detail::frame().draws()[2].pixel_uniforms.alpha_ref == doctest::Approx(0x40 / 255.0f));
}

TEST_CASE("M18-D4.1: the feedback skip keeps the draw's appends, as today's submit did, and records no draw") {
    D3dFixture f;
    create_jsrf_device();
    D3DTexture* texture = nullptr;
    REQUIRE(D3DDevice_CreateTexture(64, 64, 1, 0, 0x11, 0, out(texture)) == kS_OK);   // LIN_R5G6B5
    D3DSurface* level = nullptr;
    REQUIRE(D3DTexture_GetSurfaceLevel(gp(texture), 0, out(level)) == kS_OK);
    REQUIRE(D3DDevice_SetRenderTarget(gp(level), nullptr) == kS_OK);
    f.set_stage_state(0, 12, 2);   // COLOROP SELECTARG1
    f.set_stage_state(0, 14, 2);   // COLORARG1 TEXTURE
    f.set_stage_state(0, 16, 2);
    f.set_stage_state(0, 18, 2);
    D3DDevice_SetTexture(0, gp(texture));   // its level 0 is the target the pass draws to
    D3DDevice_SetVertexShader(0x104);       // XYZRHW | TEX1
    const float v[3][6] = {{0, 0, 0.5f, 1, 0, 0}, {8, 0, 0.5f, 1, 1, 0}, {0, 8, 0.5f, 1, 0, 1}};
    const size_t arena_before = detail::frame().arena().size();
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(v), sizeof v[0]);
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::Feedback)] == 1);
    CHECK(detail::device().stats.executed == 0);
    CHECK(detail::frame().draws().empty());
    // The three pre-transformed vertices were appended before the feedback check, as today.
    CHECK(detail::frame().arena().size() == arena_before + 3 * sizeof(detail::ClipVertex));
    D3DDevice_SetTexture(0, nullptr);
    D3DSurface* back = nullptr;
    D3DDevice_GetBackBuffer(0, 0, out(back));
    D3DDevice_SetRenderTarget(gp(back), nullptr);
    D3DResource_Release(resource(back));
    D3DResource_Release(resource(level));
    D3DResource_Release(resource(texture));
}

TEST_CASE("M18-D4.1: the pixel key warns once, at the first draw that needs it, as today") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    D3DDevice_SetVertexShader(0x042);
    f.set_stage_state(0, 12, 6);   // COLOROP 6 (ADDSIGNED): no rhi stage op
    const ColorVertex tri[3] = {};
    D3DDevice_SetVertexShader(0x2042);   // skipped in prepare(): the pixel key is not computed
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(tri), sizeof(ColorVertex));
    CHECK(count_log_lines_starting_with("pixel_key") == 0);
    D3DDevice_SetVertexShader(0x042);
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(tri), sizeof(ColorVertex));
    D3DDevice_DrawVerticesUP(5, 3, g_as<BYTE>(tri), sizeof(ColorVertex));
    CHECK(count_log_lines_starting_with("pixel_key") == 1);
}
