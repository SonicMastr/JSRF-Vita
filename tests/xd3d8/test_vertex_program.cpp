// Draws with NV2A vertex programs (spec M3b §4.5): c[-38]/c[-37] from the viewport, decoding at CreateVertexShader,
// and the interpreted, pre-transformed vertices a draw records (rulings R5, R7).
#include <doctest/doctest.h>

#include <cstring>
#include <limits>
#include <algorithm>
#include <iterator>
#include <vector>
#include <rhi/native_vertices.h>
#include <rhi/vertex_payload.h>

#include "../xshader/microcode_builder.h"
#include "../xshader/native_fixtures.h"
#include "d3d_fixture.h"
#include <xd3d8_back/declaration.h>
#include "frame_builder.h"
#include "shaders.h"
#include "vertex_program.h"
#include <xd3d8_back/indexed_vertices.h>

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
    const float* scale = d.back_recorder.state().vs_constants[-38 + 96];
    const float* offset = d.back_recorder.state().vs_constants[-37 + 96];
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
    // native_fixtures appends the vs144-shaped program after its opcode
    // cases. Adding EXP/LOG/LIT moved it; never pin its old numeric index.
    const auto fixtures = xshader_test::native_fixtures();
    REQUIRE_FALSE(fixtures.empty());
    shader->native_kernel = xshader::native_fixture_kernel(fixtures.size()-1);
    REQUIRE(shader->native_kernel != nullptr);
    REQUIRE(detail::record_program_vertices(detail::device(), *shader, bytes(vertices.data()), sizeof(Vertex),
        uint32_t(vertices.size()), native, second, reason));
    REQUIRE(first.vertices.size == second.vertices.size);
    CHECK(std::memcmp(reference.arena().data() + first.vertices.offset,
                      native.arena().data() + second.vertices.offset, first.vertices.size) == 0);
    CHECK(second.program.vertex == rhi::VertexMode::PreTransformed);
}

TEST_CASE("GPU vertex recording rejects an unrepresentable stride without CPU expansion") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr);
    REQUIRE(bool(shader->gpu_program));
    // One vertex with padding is readable, but its 32-bit guest stride cannot
    // be represented by RHI's 16-bit layout. GPU-only270 must reject it.
    std::vector<uint8_t> input(65536);
    std::memcpy(input.data(),kVertices,sizeof(Vertex));
    rhi::FrameList cpu, candidate;
    rhi::DrawCall expected, actual;
    detail::SkipReason reason = detail::SkipReason::State;
    set_gpu_vertex_recording(false);
    REQUIRE(detail::record_program_vertices(detail::device(),*shader,input.data(),65536,1,cpu,expected,reason));
    CHECK(expected.program.vertex == rhi::VertexMode::PreTransformed);
    set_gpu_vertex_recording(true);
    CHECK_FALSE(detail::record_program_vertices(detail::device(),*shader,input.data(),65536,1,candidate,actual,reason));
    CHECK(reason == detail::SkipReason::Decl);
    CHECK(candidate.arena().empty());
    CHECK_FALSE(actual.vertex_data);
    CHECK(count_log_lines_starting_with("GPU vertex recording: guest stride exceeds the RHI GPU layout; draw skipped (decl)") == 1);
    rhi::FrameList representable; rhi::DrawCall edge;
    REQUIRE(detail::record_program_vertices(detail::device(),*shader,input.data(),65535,1,representable,edge,reason));
    CHECK(edge.program.vertex == rhi::VertexMode::Nv2a);
    CHECK(edge.layout.stride == 65535);
    CHECK(edge.vertices.size == 65535);
    CHECK(std::memcmp(representable.arena().data()+edge.vertices.offset,input.data(),65535) == 0);
}

TEST_CASE("GPU vertex recording skips a missing GPU program instead of invoking CPU workers") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(false);
    const auto handle = create_vs144_like_shader();
    const auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr);
    REQUIRE_FALSE(shader->gpu_program);
    set_gpu_vertex_recording(true);
    rhi::FrameList frame; rhi::DrawCall call;
    detail::SkipReason reason = detail::SkipReason::State;
    CHECK_FALSE(detail::record_program_vertices(detail::device(),*shader,bytes(kVertices),sizeof(Vertex),3,frame,call,reason));
    CHECK(reason == detail::SkipReason::Vsh);
    CHECK(frame.arena().empty());
    CHECK_FALSE(call.vertex_data);
    CHECK(count_log_lines_starting_with("GPU vertex recording: GPU recording was disabled at vertex shader creation; draw skipped (vsh)") == 1);
    D3DDevice_SetVertexShader(handle);
    D3DDevice_DrawVerticesUP(5,3,g_as<BYTE>(kVertices),sizeof(Vertex));
    CHECK(detail::device().stats.executed == 0);
    CHECK(detail::device().stats.skipped[size_t(detail::SkipReason::Vsh)] == 1);
    CHECK(detail::frame().draws().empty());
}

TEST_CASE("GPU vertex recording retains the exact shader creation failure for a skipped draw") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    // Nine distinct declared inputs exceed the existing eight-slot RHI layout.
    // This is a real lowerer rejection, with valid decoded CPU instructions.
    const DWORD declaration[] = {0x20000000,0x40120000,0x40120001,0x40120002,0x40120003,
        0x40120004,0x40120005,0x40120006,0x40120007,0x40120008,0xFFFFFFFF};
    std::vector<uint32_t> program{(9u << 16) | 0x2078};
    for (uint32_t reg = 0; reg < 9; ++reg) {
        xshader_test::Fields fields;
        fields.mac = xshader_test::kMacMov; fields.a_mux = xshader_test::kMuxInput; fields.input = reg;
        fields.out_mask = 0xF; fields.out_address = xshader_test::output_address(0); fields.final = reg == 8;
        const auto encoded = xshader_test::encode(fields);
        program.insert(program.end(),encoded.begin(),encoded.end());
    }
    const auto handle = create_shader(declaration,program.data());
    const auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr); REQUIRE(shader->decoded); REQUIRE(shader->inputs_ok);
    REQUIRE_FALSE(shader->gpu_program);
    const float inputs[9] = {};
    rhi::FrameList frame; rhi::DrawCall call;
    detail::SkipReason reason = detail::SkipReason::State;
    for (unsigned repeat = 0; repeat < 2; ++repeat)
        CHECK_FALSE(detail::record_program_vertices(detail::device(),*shader,reinterpret_cast<const uint8_t*>(inputs),
            sizeof(inputs),1,frame,call,reason));
    CHECK(reason == detail::SkipReason::Vsh);
    CHECK(frame.arena().empty());
    CHECK(count_log_lines_starting_with("GPU vertex recording: vertex attribute budget exceeded; draw skipped (vsh)") == 1);
}

TEST_CASE("GPU vertex recording rejects a draw snapshot failure without CPU expansion") {
    g_log.clear();
    D3dFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    const auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr); REQUIRE(bool(shader->gpu_program));
    auto& d = detail::device();
    auto* saved_target = d.render_target;
    const auto saved_width = d.params.BackBufferWidth;
    d.render_target = nullptr; d.params.BackBufferWidth = 0;
    rhi::FrameList frame; rhi::DrawCall call;
    detail::SkipReason reason = detail::SkipReason::State;
    const bool recorded = detail::record_program_vertices(d,*shader,bytes(kVertices),sizeof(Vertex),3,frame,call,reason);
    d.render_target = saved_target; d.params.BackBufferWidth = saved_width;
    CHECK_FALSE(recorded);
    CHECK(reason == detail::SkipReason::Range);
    CHECK(frame.arena().empty());
    CHECK(count_log_lines_starting_with("GPU vertex recording: vertex snapshot has invalid target dimensions; draw skipped (range)") == 1);
}

TEST_CASE("GPU vertex recording does not consult CPU-only instruction support") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr); REQUIRE(bool(shader->gpu_program));
    // A valid, already lowered GPU program remains usable when CPU reference
    // metadata reports no implementation. No shader arithmetic is substituted.
    shader->prepared.unsupported = "test-only unavailable CPU instruction";
    rhi::FrameList gpu, cpu; rhi::DrawCall gpu_call, cpu_call;
    detail::SkipReason reason = detail::SkipReason::State;
    REQUIRE(detail::record_program_vertices(detail::device(),*shader,bytes(kVertices),sizeof(Vertex),3,gpu,gpu_call,reason));
    CHECK(gpu_call.program.vertex == rhi::VertexMode::Nv2a);
    CHECK(gpu_call.vertices.size == sizeof kVertices);
    set_gpu_vertex_recording(false);
    CHECK_FALSE(detail::record_program_vertices(detail::device(),*shader,bytes(kVertices),sizeof(Vertex),3,cpu,cpu_call,reason));
    CHECK(reason == detail::SkipReason::Vsh);
    CHECK(cpu.arena().empty());
}

TEST_CASE("GPU vertex recording owns exceptional input and constant bits without CPU expansion") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr); REQUIRE(bool(shader->gpu_program));
    static bool ran_cpu_kernel = false;
    ran_cpu_kernel = false;
    shader->native_kernel = [](const float (&)[192][4],const xshader::VertexIn*,size_t count,xshader::VertexOut* output) {
        ran_cpu_kernel = true;
        for (size_t i = 0; i < count; ++i) output[i] = xshader::VertexOut{};
    };
    const uint32_t patterns[] = {0x7FC12345u,0x7F812345u,0x7F800000u,0xFF800000u,
        0x00000001u,0x80000001u,0x7F7FFFFFu,0x80000000u};
    rhi::FrameList frame;
    std::vector<rhi::DrawCall> draws;
    std::vector<Vertex> originals;
    for (const auto pattern : patterns) {
        Vertex input = kVertices[0];
        std::memcpy(&input.position[0],&pattern,sizeof pattern);
        originals.push_back(input);
        const uint32_t constants[] = {pattern,0x80000000u,0x00000001u,0x3F800000u};
        D3DDevice_SetVertexShaderConstant(11,g_as<float>(constants),1);
        rhi::DrawCall call; detail::SkipReason reason = detail::SkipReason::State;
        REQUIRE(detail::record_program_vertices(detail::device(),*shader,bytes(&input),sizeof(Vertex),1,frame,call,reason));
        REQUIRE(call.program.vertex == rhi::VertexMode::Nv2a);
        REQUIRE(bool(call.vertex_data));
        CHECK(call.layout.stride == sizeof(Vertex)); CHECK(call.vertices.size == sizeof(Vertex));
        CHECK(std::memcmp(frame.arena().data()+call.vertices.offset,&input,sizeof input) == 0);
        draws.push_back(call);
        std::memset(&input,0,sizeof input);
    }
    detail::device().back_recorder.state().vs_constants.clear();
    D3DDevice_DeleteVertexShader(handle);
    CHECK_FALSE(ran_cpu_kernel);
    for (size_t i = 0; i < draws.size(); ++i) {
        const auto& draw = draws[i];
        CHECK(std::memcmp(frame.arena().data()+draw.vertices.offset,&originals[i],sizeof(Vertex)) == 0);
        const auto& slots = draw.vertex_data->shader().lowered().constants;
        const auto found = std::find(slots.begin(),slots.end(),uint16_t(11+96));
        REQUIRE(found != slots.end());
        const uint32_t expected[] = {patterns[i],0x80000000u,0x00000001u,0x3F800000u};
        CHECK(std::memcmp(draw.vertex_data->constants()[size_t(found-slots.begin())].data(),expected,sizeof expected) == 0);
    }
}

TEST_CASE("constant generation changes only when constant bytes change") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr); REQUIRE(bool(shader->gpu_program));
    detail::Device& d = detail::device();
    rhi::FrameList frame;
    const auto record = [&]() {
        rhi::DrawCall call; detail::SkipReason reason = detail::SkipReason::State;
        REQUIRE(detail::record_program_vertices(d,*shader,bytes(&kVertices[0]),sizeof(Vertex),1,frame,call,reason));
        REQUIRE(bool(call.vertex_data));
        return call.vertex_data->constant_generation();
    };
    // The first draw writes the viewport registers; every later draw rewrites the same bytes.
    const uint64_t first = record();
    CHECK(record() == first);                      // no SetVertexShaderConstant between two draws
    const uint32_t same_bits[] = {0x3FC00000u,0x40200000u,0x40600000u,0x40900000u};
    const uint32_t other_bits[] = {0x3FC00000u,0x40200000u,0x40600000u,0x40B00000u};
    D3DDevice_SetVertexShaderConstant(11,g_as<float>(same_bits),1);
    const uint64_t after_new_value = record();
    CHECK(after_new_value > first);                // different bytes bump it
    D3DDevice_SetVertexShaderConstant(11,g_as<float>(same_bits),1);
    CHECK(record() == after_new_value);            // identical bytes keep it
    D3DDevice_SetVertexShaderConstant(11,g_as<float>(other_bits),1);
    const uint64_t after_change = record();
    CHECK(after_change > after_new_value);
    // A multi-row write that differs in one row only still counts once as a change.
    const uint32_t rows[8] = {0x3FC00000u,0x40200000u,0x40600000u,0x40B00000u,1,2,3,4};
    D3DDevice_SetVertexShaderConstant(11,g_as<float>(rows),2);
    CHECK(record() > after_change);
    // The viewport registers: rewriting an unchanged viewport keeps the generation, a new viewport bumps it.
    const uint64_t before_viewport = d.back_recorder.state().vs_constant_generation;
    detail::write_viewport_constants(d);
    CHECK(d.back_recorder.state().vs_constant_generation == before_viewport);
    const D3DVIEWPORT8 smaller{0, 0, 320, 240, 0.0f, 1.0f};
    D3DDevice_SetViewport(g(&smaller));
    detail::write_viewport_constants(d);
    CHECK(d.back_recorder.state().vs_constant_generation > before_viewport);
    // An out-of-range write is refused and changes nothing.
    const uint64_t before_refused = d.back_recorder.state().vs_constant_generation;
    CHECK_FALSE(d.back_recorder.state().write_vs_constants(191,rows,2));
    CHECK(d.back_recorder.state().vs_constant_generation == before_refused);
    D3DDevice_DeleteVertexShader(handle);
}

TEST_CASE("GPU vertex recording copies raw bytes and constants without running the CPU program") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr);
    const auto original_kernel = shader->native_kernel;
    static bool ran_cpu_kernel = false;
    ran_cpu_kernel = false;
    shader->native_kernel = [](const float (&)[192][4],const xshader::VertexIn*,size_t,xshader::VertexOut*) {
        ran_cpu_kernel = true;
    };
    std::vector<Vertex> input(65);
    for (size_t i = 0; i < input.size(); ++i) input[i] = kVertices[i % 3];
    rhi::FrameList raw, cpu;
    rhi::DrawCall raw_draw, cpu_draw;
    detail::SkipReason reason = detail::SkipReason::State;
    REQUIRE(detail::record_program_vertices(detail::device(),*shader,bytes(input.data()),sizeof(Vertex),
        uint32_t(input.size()),raw,raw_draw,reason));
    CHECK_FALSE(ran_cpu_kernel);
    REQUIRE(raw_draw.program.vertex == rhi::VertexMode::Nv2a);
    REQUIRE(bool(raw_draw.vertex_data));
    CHECK(raw_draw.vertices.size == sizeof(Vertex) * input.size());
    CHECK(std::memcmp(raw.arena().data() + raw_draw.vertices.offset,input.data(),raw_draw.vertices.size) == 0);
    CHECK(raw_draw.layout.count == raw_draw.vertex_data->shader().lowered().inputs.size());
    CHECK(raw_draw.layout.stride == sizeof(Vertex));
    CHECK(raw_draw.vertex_data->width() == 640);
    CHECK(raw_draw.vertex_data->height() == 480);
    set_gpu_vertex_recording(false);
    shader->native_kernel = original_kernel;
    REQUIRE(detail::record_program_vertices(detail::device(),*shader,bytes(input.data()),sizeof(Vertex),
        uint32_t(input.size()),cpu,cpu_draw,reason));
    std::memset(input.data(),0,input.size() * sizeof(Vertex));
    detail::device().back_recorder.state().vs_constants.clear();
    D3DDevice_DeleteVertexShader(handle);
    rhi::NativeVertexFallback fallback;
    std::string why;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(raw,raw_draw,fallback,why),why);
    // Compare meaningful fields, since the renderer fallback carries fog
    // too and its stride is deliberately independent of ClipVertex.
    for (size_t i = 0; i < 65; ++i) {
        detail::ClipVertex expected;
        xshader::VertexOut actual;
        std::memcpy(&expected,cpu.arena().data()+cpu_draw.vertices.offset+i*sizeof expected,sizeof expected);
        std::memcpy(&actual,fallback.storage.arena().data()+fallback.draw.vertices.offset+i*sizeof actual,sizeof actual);
        CHECK(std::memcmp(expected.position,actual.pos,sizeof actual.pos) == 0);
        CHECK(std::memcmp(expected.diffuse,actual.d0,sizeof actual.d0) == 0);
        CHECK(std::memcmp(expected.specular,actual.d1,sizeof actual.d1) == 0);
        CHECK(std::memcmp(expected.uv,actual.t,sizeof actual.t) == 0);
    }
}

TEST_CASE("write_viewport_constants follows the viewport's position, size and depth range") {
    D3dFixture f;
    create_jsrf_device();
    const D3DVIEWPORT8 vp{10, 20, 100, 50, 0.25f, 0.75f};
    D3DDevice_SetViewport(g(&vp));
    detail::Device& d = detail::device();
    detail::write_viewport_constants(d);
    const float* scale = d.back_recorder.state().vs_constants[-38 + 96];
    const float* offset = d.back_recorder.state().vs_constants[-37 + 96];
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
    CHECK(detail::device().back_recorder.state().vs_constants[-38 + 96][0] == 320.0f);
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
        REQUIRE(xshader::run(shader.program, d.back_recorder.state().vs_constants.values(), in, want, nullptr));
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

TEST_CASE("GPU vertex recording compacts sparse indices in primitive order") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    D3DDevice_SetVertexShader(handle);
    Vertex vertices[9];
    for (size_t i = 0; i < 9; ++i) {
        vertices[i] = kVertices[i % 3];
        vertices[i].uv[0] = float(i);
    }
    const auto original = std::vector<uint8_t>(bytes(vertices), bytes(vertices) + sizeof vertices);
    const uint16_t indices[] = {8,1,3,3,1,8};
    D3DDevice_DrawIndexedVerticesUP(5,6,g_as<uint16_t>(indices),g_as<BYTE>(vertices),sizeof(Vertex));
    const auto& frame = detail::frame();
    REQUIRE(frame.draws().size() == 1);
    const auto& draw = frame.draws()[0];
    REQUIRE(draw.program.vertex == rhi::VertexMode::Nv2a);
    REQUIRE(draw.vertices.size == 3 * sizeof(Vertex));
    CHECK(draw.first == 0); CHECK(draw.count == 6);
    const uint16_t expected[] = {0,1,2,2,1,0};
    CHECK(draw.indices.size == sizeof expected);
    CHECK(std::memcmp(frame.arena().data()+draw.indices.offset,expected,sizeof expected) == 0);
    const unsigned source_index[] = {8,1,3};
    for (size_t i = 0; i < 3; ++i)
        CHECK(std::memcmp(frame.arena().data()+draw.vertices.offset+i*sizeof(Vertex),
                          &vertices[source_index[i]],sizeof(Vertex)) == 0);
    CHECK(std::memcmp(vertices,original.data(),sizeof vertices) == 0);
    const auto saved_draw = draw;
    const std::vector<uint8_t> saved_vertices(frame.arena().data()+draw.vertices.offset,
                                             frame.arena().data()+draw.vertices.offset+draw.vertices.size);
    std::memset(vertices,0,sizeof vertices);
    D3DDevice_DrawIndexedVerticesUP(5,6,g_as<uint16_t>(indices),g_as<BYTE>(vertices),sizeof(Vertex));
    D3DDevice_DeleteVertexShader(handle);
    CHECK(std::memcmp(frame.arena().data()+saved_draw.vertices.offset,saved_vertices.data(),saved_vertices.size()) == 0);
    CHECK(std::memcmp(frame.arena().data()+saved_draw.indices.offset,expected,sizeof expected) == 0);
    rhi::NativeVertexFallback delayed;
    std::string reason;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(frame,saved_draw,delayed,reason),reason);
}

namespace {
// The compacted vertices, gathered into a buffer of their own (the recorder gathers them straight into the arena).
std::vector<uint32_t> gathered_words(const detail::IndexedVertices& compact) {
    std::vector<uint32_t> out(compact.count());
    compact.gather(reinterpret_cast<uint8_t*>(out.data()));
    return out;
}
}  // namespace

TEST_CASE("indexed vertex compaction retains dense draws and supports the full U16 domain") {
    detail::IndexedVertices compact;
    const auto raw = [](const uint32_t* values) { return reinterpret_cast<const uint8_t*>(values); };
    const uint32_t values[] = {10,20,30,40};
    const uint16_t dense[] = {6,3,5,4,6};
    CHECK_FALSE(compact.compact(raw(values),sizeof(uint32_t),4,dense,5,3));
    CHECK(compact.count() == 0);
    const uint16_t sparse[] = {6,4,6};
    REQUIRE(compact.compact(raw(values),sizeof(uint32_t),4,sparse,3,3));
    const uint32_t expected_values[] = {40,20};
    const uint16_t expected_indices[] = {0,1,0};
    CHECK(compact.count() == 2);
    CHECK(compact.order() == std::vector<uint16_t>{3, 1});   // source vertices 6 - 3 and 4 - 3, in first-use order
    CHECK(gathered_words(compact) == std::vector<uint32_t>(std::begin(expected_values), std::end(expected_values)));
    CHECK(std::memcmp(compact.indices().data(),expected_indices,sizeof expected_indices) == 0);
    std::vector<uint32_t> large(65536);
    large[65535] = 77; large[0] = 88;
    const uint16_t edge[] = {65535,0,65535};
    REQUIRE(compact.compact(raw(large.data()),4,65536,edge,3,0));
    CHECK(gathered_words(compact) == std::vector<uint32_t>{77, 88});
    const uint16_t too_low[] = {2},too_high[] = {7};
    CHECK_FALSE(compact.compact(raw(values),4,4,too_low,1,3));
    CHECK_FALSE(compact.compact(raw(values),4,4,too_high,1,3));
    CHECK_FALSE(compact.compact(raw(values),0,4,sparse,3,3));
    CHECK_FALSE(compact.compact(raw(values),4,4,sparse,0,3));
}

TEST_CASE("GPU vertex recording gathers compacted vertices straight into the arena, with no second copy") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    const auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr); REQUIRE(bool(shader->gpu_program));
    Vertex vertices[9];
    for (size_t i = 0; i < 9; ++i) { vertices[i] = kVertices[i % 3]; vertices[i].uv[0] = float(i); }
    detail::IndexedVertices compact;
    const uint16_t indices[] = {8, 1, 3, 3, 1, 8};
    REQUIRE(compact.compact(bytes(vertices), sizeof(Vertex), 9, indices, 6, 0));
    rhi::FrameList frame; rhi::DrawCall call;
    detail::SkipReason reason = detail::SkipReason::State;
    REQUIRE(detail::record_program_vertices(detail::device(), *shader, bytes(vertices), sizeof(Vertex), compact.count(),
                                            frame, call, reason, &compact));
    CHECK(call.program.vertex == rhi::VertexMode::Nv2a);
    // The arena holds the three used vertices once, in first-use order, and nothing else.
    REQUIRE(call.vertices.size == 3 * sizeof(Vertex));
    CHECK(frame.arena().size() == 3 * sizeof(Vertex));
    const unsigned source_index[] = {8, 1, 3};
    for (size_t i = 0; i < 3; ++i)
        CHECK(std::memcmp(frame.arena().data() + call.vertices.offset + i * sizeof(Vertex), &vertices[source_index[i]],
                          sizeof(Vertex)) == 0);
    // A skipped draw gathers nothing: the arena is left as it was.
    auto& d = detail::device();
    const auto saved_width = d.params.BackBufferWidth;
    auto* saved_target = d.render_target;
    d.render_target = nullptr; d.params.BackBufferWidth = 0;   // an invalid target: the vertex snapshot refuses it
    rhi::FrameList skipped; rhi::DrawCall skipped_call;
    CHECK_FALSE(detail::record_program_vertices(d, *shader, bytes(vertices), sizeof(Vertex), compact.count(), skipped,
                                                skipped_call, reason, &compact));
    d.render_target = saved_target; d.params.BackBufferWidth = saved_width;
    CHECK(skipped.arena().empty());
    // The CPU route interprets one contiguous run of vertices, so it refuses a compacted draw.
    set_gpu_vertex_recording(false);
    rhi::FrameList cpu; rhi::DrawCall cpu_call;
    reason = detail::SkipReason::State;
    CHECK_FALSE(detail::record_program_vertices(d, *shader, bytes(vertices), sizeof(Vertex), compact.count(), cpu,
                                                cpu_call, reason, &compact));
    CHECK(reason == detail::SkipReason::Vsh);
    CHECK(cpu.arena().empty());
    D3DDevice_DeleteVertexShader(handle);
}

TEST_CASE("indexed recording retains count-dense raw inputs even with repeated indices") {
    detail::IndexedVertices compact;
    const uint32_t vertices[] = {10,20,30,40};
    const auto* raw = reinterpret_cast<const uint8_t*>(vertices);
    const uint16_t sparse[] = {6,4,6};
    REQUIRE(compact.compact(raw,4,4,sparse,3,3));
    // A draw may repeat two vertices enough to cover its whole span by count.
    // Retaining the source avoids remap/allocation work; it must discard any
    // previous compact output so the recorder retains both original inputs.
    const uint16_t repeated[] = {6,3,6,3,6,3};
    CHECK_FALSE(compact.compact(raw,4,4,repeated,6,3));
    CHECK(compact.count() == 0);
    CHECK(compact.order().empty());
    CHECK(compact.indices().empty());
    CHECK(vertices[0] == 10);
    CHECK(vertices[3] == 40);
}

TEST_CASE("GPU vertex recording compacts converted fan and quad primitives") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    D3DDevice_SetVertexShader(create_vs144_like_shader());
    Vertex vertices[8];
    for (size_t i = 0; i < 8; ++i) { vertices[i] = kVertices[i % 3]; vertices[i].uv[0] = float(i); }
    const uint16_t indices[] = {7,1,5,3};
    // Xbox primitive 7 = triangle fan, 8 = quad list (M3b primitive facts).
    for (const DWORD primitive : {DWORD(7),DWORD(8)}) {
        D3DDevice_DrawIndexedVerticesUP(primitive,4,g_as<uint16_t>(indices),g_as<BYTE>(vertices),sizeof(Vertex));
        const auto& frame = detail::frame(); const auto& draw = frame.draws().back();
        REQUIRE(draw.vertices.size == 4 * sizeof(Vertex));
        CHECK(draw.prim == rhi::Prim::TriangleList); CHECK(draw.count == 6);
        const uint16_t expected[] = {0,1,2,0,2,3};
        REQUIRE(draw.indices.size == sizeof expected);
        CHECK(std::memcmp(frame.arena().data()+draw.indices.offset,expected,sizeof expected) == 0);
        for (size_t i = 0; i < 4; ++i)
            CHECK(std::memcmp(frame.arena().data()+draw.vertices.offset+i*sizeof(Vertex),&vertices[indices[i]],sizeof(Vertex)) == 0);
    }
}

TEST_CASE("GPU vertex recording compacts loops quad strips and polygons without changing assembly") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    D3DDevice_SetVertexShader(create_vs144_like_shader());
    Vertex vertices[8];
    for (size_t i = 0; i < 8; ++i) { vertices[i] = kVertices[i % 3]; vertices[i].uv[0] = float(i); }
    const uint16_t indices[] = {7, 1, 5, 3};
    for (const DWORD primitive : {DWORD(3), DWORD(9), DWORD(10)}) {
        D3DDevice_DrawIndexedVerticesUP(primitive, 4, g_as<uint16_t>(indices), g_as<BYTE>(vertices), sizeof(Vertex));
        const auto& frame = detail::frame();
        REQUIRE(!frame.draws().empty());
        const auto& draw = frame.draws().back();
        CHECK(draw.vertices.size == 4 * sizeof(Vertex));
        CHECK(draw.prim == (primitive == 3 ? rhi::Prim::LineStrip : rhi::Prim::TriangleList));
        const std::vector<uint16_t> expected = primitive == 3 ? std::vector<uint16_t>{0, 1, 2, 3, 0} :
            std::vector<uint16_t>{0, 1, 2, 0, 2, 3};
        REQUIRE(draw.indices.size == expected.size() * sizeof(uint16_t));
        CHECK(std::memcmp(frame.arena().data() + draw.indices.offset, expected.data(), draw.indices.size) == 0);
        const uint16_t strip_order[] = {7, 1, 3, 5};
        for (size_t i = 0; i < 4; ++i)
            CHECK(std::memcmp(frame.arena().data() + draw.vertices.offset + i * sizeof(Vertex),
                              &vertices[primitive == 9 ? strip_order[i] : indices[i]], sizeof(Vertex)) == 0);
        rhi::NativeVertexFallback fallback;
        std::string reason;
        CHECK_MESSAGE(rhi::lower_native_vertex_draw(frame, draw, fallback, reason), reason);
    }
}

TEST_CASE("GPU vertex recording selects the bounded program only when the option and the bindings allow it") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr); REQUIRE(bool(shader->gpu_program));
    // JSRF_FAST_VERTEX_LOWERING decides whether a bounded program exists.
    const bool option = JSRF_FAST_VERTEX_LOWERING != 0;
    CHECK((shader->gpu_program->bounded_lowering() != nullptr) == option);
    const auto record = [&](const Vertex& vertex) {
        rhi::FrameList frame;
        rhi::DrawCall call; detail::SkipReason reason = detail::SkipReason::State;
        REQUIRE(detail::record_program_vertices(detail::device(),*shader,bytes(&vertex),sizeof(Vertex),1,frame,call,reason));
        REQUIRE(bool(call.vertex_data));
        // The backend decides from the draw's own arena bytes (create_deferred).
        return call.vertex_data->resolve_lowering(frame.arena().data() + call.vertices.offset,
                                                  call.vertices.size / call.layout.stride, call.layout).arithmetic;
    };
    const auto bounded = option ? xshader::VertexArithmetic::Bounded : xshader::VertexArithmetic::Strict;
    const float finite[] = {1, -2, 0.5f, 1};
    D3DDevice_SetVertexShaderConstant(11,g_as<float>(finite),1);
    CHECK(record(kVertices[0]) == bounded);
    Vertex nan_vertex = kVertices[0];
    nan_vertex.position[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK(record(nan_vertex) == xshader::VertexArithmetic::Strict);
    const float infinite[] = {1, -2, std::numeric_limits<float>::infinity(), 1};
    D3DDevice_SetVertexShaderConstant(11,g_as<float>(infinite),1);
    CHECK(record(kVertices[0]) == xshader::VertexArithmetic::Strict);
    detail::device().back_recorder.state().vs_constants.clear();
    D3DDevice_DeleteVertexShader(handle);
}

TEST_CASE("GPU vertex recording proves bounded attributes over exactly the compacted vertices it gathers") {
    D3dFixture f;
    create_jsrf_device(); set_full_viewport();
    struct RecordingReset { ~RecordingReset() { set_gpu_vertex_recording(false); } } reset;
    set_gpu_vertex_recording(true);
    const auto handle = create_vs144_like_shader();
    const auto* shader = detail::vertex_shader(handle);
    REQUIRE(shader != nullptr); REQUIRE(bool(shader->gpu_program));
    // A bounded snapshot whatever JSRF_FAST_VERTEX_LOWERING says: the
    // same limits CreateVertexShader passes with the option on (shaders.cpp).
    xshader::VertexGlslLimits limits;
    limits.constants = 192; limits.relative_constants = true;
    limits.arithmetic = xshader::VertexArithmetic::Bounded;
    limits.declared_inputs = 0;
    for (uint8_t i = 0; i < shader->inputs.count; ++i)
        limits.declared_inputs |= uint16_t(1u << shader->inputs.registers[i].reg);
    std::string reason;
    detail::VertexShaderState bounded_shader = *shader;
    bounded_shader.gpu_program = rhi::VertexProgramSnapshot::create_microcode(shader->microcode.data(),
        shader->microcode.size(), limits, reason, shader->native_kernel);
    REQUIRE_MESSAGE(bool(bounded_shader.gpu_program), reason);
    REQUIRE(bounded_shader.gpu_program->bounded_lowering() != nullptr);
    // Nine vertices; the indices use source vertices 8, 1 and 3, which the
    // recorder compacts to three vertices in that order (first use).
    Vertex vertices[9];
    for (size_t i = 0; i < 9; ++i) { vertices[i] = kVertices[i % 3]; vertices[i].uv[0] = float(i); }
    const uint16_t indices[] = {8, 1, 3, 3, 1, 8};
    const auto record = [&]() {
        detail::IndexedVertices compact;
        REQUIRE(compact.compact(bytes(vertices), sizeof(Vertex), 9, indices, 6, 0));
        REQUIRE(compact.count() == 3);
        rhi::FrameList frame; rhi::DrawCall call;
        detail::SkipReason skip = detail::SkipReason::State;
        REQUIRE(detail::record_program_vertices(detail::device(), bounded_shader, bytes(vertices), sizeof(Vertex),
                                                compact.count(), frame, call, skip, &compact));
        REQUIRE(bool(call.vertex_data));
        CHECK(&call.vertex_data->lowering() == &call.vertex_data->shader().lowered());   // nothing decided yet
        return call.vertex_data->resolve_lowering(frame.arena().data() + call.vertices.offset,
                                                  call.vertices.size / call.layout.stride, call.layout).arithmetic;
    };
    CHECK(record() == xshader::VertexArithmetic::Bounded);
    // A NaN in a used vertex the first three source vertices do not include:
    // the bounded program would turn the NV2A's 0 * NaN = 0 (vs144's matrix
    // rows have zero lanes) into NaN, so the draw must take the strict one.
    vertices[8].position[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK(record() == xshader::VertexArithmetic::Strict);
    vertices[8].position[1] = 0x1p25f;   // finite, but past the 2^24 bound
    CHECK(record() == xshader::VertexArithmetic::Strict);
    vertices[8].position[1] = kVertices[2].position[1];
    // Vertex 0 is not drawn: what it holds cannot change the draw's program.
    vertices[0].position[1] = std::numeric_limits<float>::infinity();
    CHECK(record() == xshader::VertexArithmetic::Bounded);
    D3DDevice_DeleteVertexShader(handle);
}
