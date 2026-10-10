// Draws with NV2A vertex programs (spec M3b §4.5): c[-38]/c[-37] from the viewport, decoding at CreateVertexShader,
// and the interpreted, pre-transformed vertices a draw records (rulings R5, R7).
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "../xshader/microcode_builder.h"
#include "d3d_fixture.h"
#include "declaration.h"
#include "frame_builder.h"
#include "shaders.h"
#include "vertex_program.h"

using namespace xd3d8;
namespace xshader { NativeVertexKernel native_fixture_kernel(size_t); }

namespace {

// vs144's declaration layout (survey §3): STREAM(0), v0 = FLOAT3, v1 = FLOAT3, v2 = FLOAT2, END; 32 bytes.
const DWORD kVs144Declaration[] = {0x20000000, 0x40320000, 0x40320001, 0x40220002, 0xFFFFFFFF};
// v0 = D3DCOLOR (0x40), a type xd3d8 does not read (facts §3: never used by the game).
const DWORD kColourDeclaration[] = {0x20000000, 0x40400000, 0xFFFFFFFF};
// A vertex state shader header (type 0x7378; facts §3), which decode() refuses.
const DWORD kStateShader[] = {0x00017378, 0, 0, 0, 1};

struct Vertex {
    float position[3];
    float normal[3];
    float uv[2];
};
static_assert(sizeof(Vertex) == 32, "the declaration's 32 bytes");

// Three vertices at object position (1, 2, 3) with different UVs; the vs144-like program puts (1, 2, 3) at window
// (400.53125, 120.53125), depth 8388607.5, clip w 8 (worked out in tests/xshader/test_interpreter.cpp).
const Vertex kVertices[3] = {{{1, 2, 3}, {0, 0, 1}, {0.25f, 0.75f}},
                             {{1, 2, 3}, {0, 0, 1}, {0.5f, 0.125f}},
                             {{1, 2, 3}, {0, 0, 1}, {1.0f, 1.0f}}};
const float kWindowPosition[4] = {400.53125f, 120.53125f, 8388607.5f, 8.0f};

void set_full_viewport() {
    const D3DVIEWPORT8 vp{0, 0, 640, 480, 0.0f, 1.0f};
    D3DDevice_SetViewport(g(&vp));
}

// Copies the declaration (up to D3DVSD_END; these have no D3DVSD_CONST data) and the program (its header, then the
// header's count of 4-dword instructions) into guest memory for CreateVertexShader.
DWORD create_shader(const DWORD* declaration, const uint32_t* program) {
    size_t declaration_dwords = 1;
    while (declaration[declaration_dwords - 1] != 0xFFFFFFFF) ++declaration_dwords;
    const size_t program_dwords = 1 + size_t(program[0] >> 16) * 4;
    DWORD handle = 0;
    REQUIRE(D3DDevice_CreateVertexShader(g(declaration, declaration_dwords), g(program, program_dwords), g(&handle),
                                         0) == kS_OK);
    return handle;
}

DWORD create_vs144_like_shader() {
    const std::vector<uint32_t> program = xshader_test::vs144_like_program();
    const DWORD handle = create_shader(kVs144Declaration, program.data());
    for (const xshader_test::ConstantValue& k : xshader_test::vs144_like_constants()) {
        const float value[4] = {k.x, k.y, k.z, k.w};
        D3DDevice_SetVertexShaderConstant(k.reg, g_as<float>(value), 1);
    }
    return handle;
}

const uint8_t* bytes(const Vertex* v) {
    return reinterpret_cast<const uint8_t*>(v);
}

}  // namespace

TEST_CASE("write_viewport_constants writes c[-38] and c[-37] for the 640x480 viewport") {
    D3dFixture f;
    create_jsrf_device();
    set_full_viewport();
    detail::Device& d = detail::device();
    detail::write_viewport_constants(d);
    // Facts §2 worked values (D24S8, no multisampling, screen-space offset 0.53125). Slots: register + 96.
    const float* scale = d.state.vs_constants[-38 + 96];
    const float* offset = d.state.vs_constants[-37 + 96];
    CHECK(scale[0] == 320.0f);
    CHECK(scale[1] == -240.0f);
    CHECK(scale[2] == 16777215.0f);
    CHECK(scale[3] == 0.0f);
    CHECK(offset[0] == 320.53125f);
    CHECK(offset[1] == 240.53125f);
    CHECK(offset[2] == 0.0f);
    CHECK(offset[3] == 0.0f);
}

TEST_CASE("compiled vertex draws keep identical input expansion and clip conversion") {
    D3dFixture f;
    create_jsrf_device();
    set_full_viewport();
    const auto handle = create_vs144_like_shader();
    auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr);
    std::vector<Vertex> vertices(259); // worker split, chunk boundary and tail
    for (size_t i = 0; i < vertices.size(); ++i) vertices[i] = kVertices[i % 3];
    rhi::FrameList reference, native;
    rhi::DrawCall first, second;
    detail::SkipReason reason = detail::SkipReason::State;
    shader->native_kernel = nullptr;
    REQUIRE(detail::record_program_vertices(detail::device(), *shader, bytes(vertices.data()), sizeof(Vertex),
        uint32_t(vertices.size()), reference, first, reason));
    shader->native_kernel = xshader::native_fixture_kernel(16); // synthetic vs144-shaped program
    REQUIRE(shader->native_kernel != nullptr);
    REQUIRE(detail::record_program_vertices(detail::device(), *shader, bytes(vertices.data()), sizeof(Vertex),
        uint32_t(vertices.size()), native, second, reason));
    REQUIRE(first.vertices.size == second.vertices.size);
    CHECK(std::memcmp(reference.arena().data() + first.vertices.offset,
                      native.arena().data() + second.vertices.offset, first.vertices.size) == 0);
    CHECK(second.program.vertex == rhi::VertexMode::PreTransformed);
}

TEST_CASE("write_viewport_constants follows the viewport's position, size and depth range") {
    D3dFixture f;
    create_jsrf_device();
    const D3DVIEWPORT8 vp{10, 20, 100, 50, 0.25f, 0.75f};
    D3DDevice_SetViewport(g(&vp));
    detail::Device& d = detail::device();
    detail::write_viewport_constants(d);
    const float* scale = d.state.vs_constants[-38 + 96];
    const float* offset = d.state.vs_constants[-37 + 96];
    CHECK(scale[0] == 50.0f);            // W/2
    CHECK(scale[1] == -25.0f);           // -H/2
    CHECK(scale[2] == 8388607.5f);       // (0.75 - 0.25) * 16777215
    CHECK(offset[0] == 60.53125f);       // 50 + 10 + 0.53125
    CHECK(offset[1] == 45.53125f);       // 25 + 20 + 0.53125
    CHECK(offset[2] == 4194303.75f);     // 0.25 * 16777215
}

TEST_CASE("CreateVertexShader decodes the program and reads the declaration") {
    D3dFixture f;
    create_jsrf_device();
    const DWORD handle = create_vs144_like_shader();
    const detail::VertexShaderState* rec = detail::vertex_shader(handle);
    REQUIRE(rec);
    CHECK(rec->decoded);
    CHECK(rec->program.code.size() == 12);
    CHECK(rec->inputs_ok);
    CHECK(rec->inputs.count == 3);
    CHECK(rec->inputs.size == 32);
    // Prepared for the batch interpreter at the same time (spec M3b §4.5 "Cost"): the same 12 instructions.
    CHECK(rec->prepared.code.size() == 12);
    CHECK(rec->prepared.unsupported == nullptr);
}

TEST_CASE("CreateVertexShader records a program or declaration xd3d8 cannot use, with a warning") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    const DWORD state_shader = create_shader(kVs144Declaration, kStateShader);
    CHECK_FALSE(detail::vertex_shader(state_shader)->decoded);
    CHECK(count_log_lines_starting_with(
              "D3DDevice_CreateVertexShader: vertex program not decoded (program type 0x7378 is not supported") == 1);
    const std::vector<uint32_t> program = xshader_test::vs144_like_program();
    const DWORD colour = create_shader(kColourDeclaration, program.data());
    CHECK(detail::vertex_shader(colour)->decoded);
    CHECK_FALSE(detail::vertex_shader(colour)->inputs_ok);
    CHECK(count_log_lines_starting_with("D3DDevice_CreateVertexShader: a declaration token xd3d8 cannot read") == 1);
}

TEST_CASE("record_program_vertices interprets every vertex into pre-transformed ClipVertex values") {
    D3dFixture f;
    create_jsrf_device();
    set_full_viewport();
    const DWORD handle = create_vs144_like_shader();
    rhi::FrameList frame;
    rhi::DrawCall call;
    detail::SkipReason reason = detail::SkipReason::Vsh;
    REQUIRE(detail::record_program_vertices(detail::device(), *detail::vertex_shader(handle), bytes(kVertices), 32, 3,
                                            frame, call, reason));
    CHECK(call.program.vertex == rhi::VertexMode::PreTransformed);
    CHECK_FALSE(call.program.lighting);
    CHECK(call.program.tex_source[0] == rhi::TexSource::UV0);
    CHECK(call.program.tex_source[1] == rhi::TexSource::UV1);
    CHECK(call.layout == detail::clip_vertex_layout());
    CHECK(call.viewport.x == 0.0f);   // ruling R7: the full surface, depth 0..1
    CHECK(call.viewport.y == 0.0f);
    CHECK(call.viewport.width == 640.0f);
    CHECK(call.viewport.height == 480.0f);
    CHECK(call.viewport.min_z == 0.0f);
    CHECK(call.viewport.max_z == 1.0f);
    REQUIRE(call.vertices.size == 3 * sizeof(detail::ClipVertex));

    detail::ClipVertex out[3];
    std::memcpy(out, frame.arena().data() + call.vertices.offset, sizeof out);
    // Ruling R7 takes the program's window position to clip space; hw_to_clip itself is Task 7's (and tested there).
    float expected[4];
    detail::hw_to_clip(kWindowPosition, 640.0f, 480.0f, 16777215.0f, expected);
    for (int k = 0; k < 4; ++k) CHECK(out[0].position[k] == expected[k]);
    CHECK(out[0].diffuse[0] == 0.5f);   // oD0 = c1 = (0.5, 0.25, 1, 0.75)
    CHECK(out[0].diffuse[3] == 0.75f);
    CHECK(out[0].specular[0] == 0.0f);  // oD1 never written: the NV2A's (0, 0, 0, 1)
    CHECK(out[0].specular[3] == 1.0f);
    CHECK(out[0].uv[0][0] == 0.25f);      // oT0.xy = v2
    CHECK(out[0].uv[0][1] == 0.75f);
    CHECK(out[1].uv[0][0] == 0.5f);       // each vertex is its own run
    CHECK(out[1].uv[0][1] == 0.125f);
    CHECK(out[0].uv[1][0] == 0.0f);       // oT1 never written
    // The call wrote the viewport constants it used.
    CHECK(detail::device().state.vs_constants[-38 + 96][0] == 320.0f);
}

TEST_CASE("record_program_vertices gives every vertex of a long draw what run() gives it, in order") {
    // Several of the interpreter's chunks and blocks, with a partial last one: each output must still be its own
    // vertex's, converted to clip space as for a single vertex.
    D3dFixture f;
    create_jsrf_device();
    set_full_viewport();
    const DWORD handle = create_vs144_like_shader();
    const detail::VertexShaderState& shader = *detail::vertex_shader(handle);
    std::vector<Vertex> vertices(1000);
    for (size_t i = 0; i < vertices.size(); ++i) {
        const float t = float(i);
        vertices[i] = Vertex{{t * 0.5f - 200.0f, 100.0f - t * 0.25f, t * 0.125f}, {0, 0, 1}, {t / 1000.0f, 1.0f - t / 1000.0f}};
    }
    rhi::FrameList frame;
    frame.append("pad", 3);   // the vertices do not start at offset 0
    rhi::DrawCall call;
    detail::SkipReason reason = detail::SkipReason::Vsh;
    detail::Device& d = detail::device();
    REQUIRE(detail::record_program_vertices(d, shader, reinterpret_cast<const uint8_t*>(vertices.data()), 32,
                                            uint32_t(vertices.size()), frame, call, reason));
    REQUIRE(call.vertices.size == vertices.size() * sizeof(detail::ClipVertex));
    for (size_t i = 0; i < vertices.size(); ++i) {
        CAPTURE(i);
        xshader::VertexIn in;
        detail::fetch_inputs(shader.inputs, reinterpret_cast<const uint8_t*>(&vertices[i]), in);
        xshader::VertexOut want;
        REQUIRE(xshader::run(shader.program, d.state.vs_constants, in, want, nullptr));
        float position[4];
        detail::hw_to_clip(want.pos, 640.0f, 480.0f, 16777215.0f, position);
        detail::ClipVertex got;
        std::memcpy(&got, frame.arena().data() + call.vertices.offset + i * sizeof got, sizeof got);
        for (int k = 0; k < 4; ++k) CHECK(got.position[k] == position[k]);
        for (int k = 0; k < 4; ++k) CHECK(got.diffuse[k] == want.d0[k]);
        for (int k = 0; k < 4; ++k) CHECK(got.specular[k] == want.d1[k]);
        for (int n = 0; n < 4; ++n) {   // all four oTn, w included (spec M5-D5)
            for (int k = 0; k < 4; ++k) CHECK(got.uv[n][k] == want.t[n][k]);
        }
    }
}

TEST_CASE("record_program_vertices skips what it cannot run, with the reason") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device();
    set_full_viewport();
    const std::vector<uint32_t> vs144 = xshader_test::vs144_like_program();
    rhi::FrameList frame;
    rhi::DrawCall call;
    detail::SkipReason reason = detail::SkipReason::State;

    const DWORD undecoded = create_shader(kVs144Declaration, kStateShader);
    CHECK_FALSE(detail::record_program_vertices(detail::device(), *detail::vertex_shader(undecoded), bytes(kVertices),
                                                32, 3, frame, call, reason));
    CHECK(reason == detail::SkipReason::Vsh);

    const DWORD colour = create_shader(kColourDeclaration, vs144.data());
    CHECK_FALSE(detail::record_program_vertices(detail::device(), *detail::vertex_shader(colour), bytes(kVertices), 32,
                                                3, frame, call, reason));
    CHECK(reason == detail::SkipReason::Decl);

    const DWORD good = create_shader(kVs144Declaration, vs144.data());
    CHECK_FALSE(detail::record_program_vertices(detail::device(), *detail::vertex_shader(good), bytes(kVertices), 16,
                                                3, frame, call, reason));   // stride 16 < the declaration's 32 bytes
    CHECK(reason == detail::SkipReason::Decl);
    CHECK(count_log_lines_starting_with("D3DDevice_SetStreamSource: stream stride shorter than") == 1);

    CHECK(frame.arena().empty()); // Every rejected draw above recorded nothing.
    // M16 vertex-ops note: DPH is now implemented in the reference and batch.
    xshader_test::Fields dph;
    dph.mac = xshader_test::kMacDph;
    dph.a_mux = xshader_test::kMuxInput;
    dph.b_mux = xshader_test::kMuxConstant;
    dph.out_mask = 0xF;
    dph.out_address = xshader_test::output_address(0);
    dph.final = 1;
    const std::vector<uint32_t> dph_program = xshader_test::program({xshader_test::encode(dph)});
    const DWORD supported = create_shader(kVs144Declaration, dph_program.data());
    CHECK(detail::vertex_shader(supported)->decoded);
    CHECK(detail::record_program_vertices(detail::device(), *detail::vertex_shader(supported), bytes(kVertices), 32,
                                                3, frame, call, reason));
    CHECK(count_log_lines_starting_with("xshader::run: the vertex program uses dph") == 0);
    REQUIRE(call.vertices.size > 0);
    CHECK(call.vertices.size == 3 * call.layout.stride);
}

TEST_CASE("DrawVertices with a vertex shader records one pre-transformed draw and no skip") {
    D3dFixture f;
    create_jsrf_device();
    set_full_viewport();
    const DWORD handle = create_vs144_like_shader();
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(UINT(sizeof kVertices), 0, 0, 0, out(vb)) == kS_OK);
    BYTE* data = nullptr;
    REQUIRE(D3DVertexBuffer_Lock(gp(vb), 0, 0, out(data), 0) == kS_OK);
    std::memcpy(data, kVertices, sizeof kVertices);
    D3DDevice_SetStreamSource(0, gp(vb), UINT(sizeof(Vertex)));
    D3DDevice_SetVertexShader(handle);
    D3DDevice_DrawVertices(5 /*TRIANGLELIST*/, 0, 3);

    const detail::Device& d = detail::device();
    CHECK(d.stats.executed == 1);
    for (size_t reason = 0; reason < size_t(detail::SkipReason::kCount); ++reason) CHECK(d.stats.skipped[reason] == 0);
    const rhi::FrameList& frame = detail::frame();
    REQUIRE(frame.draws().size() == 1);
    const rhi::DrawCall& call = frame.draws()[0];
    CHECK(call.program.vertex == rhi::VertexMode::PreTransformed);
    CHECK(call.count == 3);
    detail::ClipVertex first;
    std::memcpy(&first, frame.arena().data() + call.vertices.offset, sizeof first);
    float expected[4];
    detail::hw_to_clip(kWindowPosition, 640.0f, 480.0f, 16777215.0f, expected);
    for (int k = 0; k < 4; ++k) CHECK(first.position[k] == expected[k]);
}
