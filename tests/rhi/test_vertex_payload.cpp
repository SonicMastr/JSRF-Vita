#include <doctest/doctest.h>
#include "frame_arena_bytes.h"
#include <rhi/rhi.h>
#include <rhi/vertex_payload.h>
#include <rhi/vertex_constants.h>
#include <rhi/native_vertices.h>
#include <xshader/gpu_vertex.h>
#include <xshader/vertex_output.h>
#include "gxm/vertex_fallback.h"
#include "gxm/diagnostic_support.h"
#include <algorithm>
#include <cstring>
#include <limits>
#include <cmath>
#include "../xshader/microcode_builder.h"

namespace {
xshader::Program source_program() {
    xshader::Instruction ins;
    ins.mac = xshader::MacOp::Mad; ins.a.type = xshader::RegType::Input;
    ins.b.type = ins.c.type = xshader::RegType::Constant;
    ins.input_index = 3; ins.constant_index = -37;
    ins.output = xshader::Output::Pos; ins.output_mask = 15; ins.final = true;
    return xshader::Program{{ins}};
}

TEST_CASE("backend native qualified RCC admission preserves binding and point guards") {
    xshader::Instruction ins;
    ins.ilu = xshader::IluOp::Rcc; ins.c.type = xshader::RegType::Input;
    ins.output = xshader::Output::Pts; ins.output_mask = 8;
    ins.output_from_ilu = true; ins.final = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{ins}},{},reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    REQUIRE_MESSAGE(bool(data),reason);
    rhi::FrameList frame;
    rhi::DrawCall draw; draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
    draw.layout.count = 1; draw.layout.stride = 4;
    draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float1,0};
    const float values[] = {-1,0,1}; draw.vertices = frame.append(values,sizeof values);
    const auto original = test_support::arena_bytes(frame);
    xshader::VertexDomainOptions qualified; qualified.clamped_reciprocal_zero = true;
    CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,draw,reason));
    CHECK(rhi::native_vertex_bindings_supported(frame,draw,reason,qualified));
    draw.prim = rhi::Prim::PointList;
    CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,draw,reason,qualified));
    CHECK(reason == "vertex point-size range requires CPU fallback");
    draw.prim = rhi::Prim::TriangleList;
    uint32_t nan = 0x7FC00000u;
    std::memcpy(frame.arena_bytes(draw.vertices),&nan,4);
    CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,draw,reason,qualified));
    CHECK(reason == "exceptional vertex input requires CPU fallback");
    std::memcpy(frame.arena_bytes(draw.vertices),original.data()+draw.vertices.offset,draw.vertices.size);
    CHECK(test_support::arena_bytes(frame) == original);
}
size_t kernel_calls = 0, kernel_vertices = 0;
void padding_kernel(const float (&)[192][4], const xshader::VertexIn* inputs, size_t count,
                    xshader::VertexOut* outputs) {
    for (size_t i = 0; i < count; ++i) {
        outputs[i] = {};
        outputs[i].d1[3] = 1;
        for (auto& texture : outputs[i].t) texture[3] = 1;
        std::memcpy(outputs[i].pos, inputs[i].v[3], 16);
        std::memcpy(outputs[i].d0, inputs[i].v[7], 16);
    }
}
void reference_kernel(const float (&constants)[192][4],const xshader::VertexIn* inputs,size_t count,
                       xshader::VertexOut* outputs) {
    ++kernel_calls; kernel_vertices += count;
    for (size_t i = 0; i < count; ++i) {
        const char* unsupported = nullptr;
        CHECK(xshader::run(source_program(),constants,inputs[i],outputs[i],&unsupported));
    }
}
rhi::FrameList record_draw(std::shared_ptr<const rhi::VertexDrawData> data, rhi::Target target = {},
    uint8_t layout_count = 1, rhi::AttribSlot slot = rhi::AttribSlot::Position,
    rhi::VertexMode mode = rhi::VertexMode::Nv2a) {
    float vertices[3][4] = {{1,2,3,4}, {5,6,7,8}, {9,10,11,12}};
    rhi::FrameList frame;
    frame.begin_frame(1); frame.begin_pass(target, {});
    rhi::DrawCall draw;
    draw.program.vertex = mode;
    draw.vertex_data = std::move(data);
    draw.layout.stride = 16; draw.layout.count = layout_count;
    draw.layout.attributes[0] = {slot, rhi::AttribType::Float4, 0};
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.count = 3;
    frame.draw(draw); frame.end_pass(); frame.present();
    std::memset(vertices, 0, sizeof vertices); // the caller's source dies on return
    return frame;
}
}

TEST_CASE("owned constant registers store only values and diagnose boundary bits explicitly") {
    // GPU-only recording has no numeric validity metadata to maintain on writes.
    CHECK(sizeof(rhi::VertexConstantRegisters) == sizeof(rhi::VertexConstantRegisters::Values));
    rhi::VertexConstantRegisters bank;
    const uint32_t accepted[]={0,0x80000000u,0x00800000u,0x80800000u,0x5E800000u,0xDE800000u};
    const uint32_t rejected[]={1,0x80000001u,0x007FFFFFu,0x5E800001u,0x7F800000u,0x7FC00000u,0x7F800001u};
    for(size_t row:{size_t(0),size_t(64),size_t(191)}) for(size_t lane=0;lane<4;++lane) {
        for(auto word:accepted) {
            uint32_t value[4]{};value[lane]=word;
            REQUIRE(bank.write(row,value,1));CHECK(bank.all_supported());
            CHECK(std::memcmp(bank[row],value,16)==0);
        }
        for(auto word:rejected) {
            uint32_t value[4]{};value[lane]=word;
            REQUIRE(bank.write(row,value,1));CHECK_FALSE(bank.supported(row));
            auto copy=bank;bank.clear();CHECK(bank.all_supported());
            CHECK_FALSE(copy.all_supported());CHECK(std::memcmp(copy[row],value,16)==0);
        }
    }
    CHECK_FALSE(bank.write(191,accepted,2));CHECK_FALSE(bank.write(193,nullptr,0));
    CHECK_FALSE(bank.write(0,nullptr,1));CHECK(bank.all_supported());
    CHECK(bank.write(192,nullptr,0));
    const uint32_t values[8]={1,0,0,0,0,0,0,0};REQUIRE(bank.write(0,values,2));
    REQUIRE(bank.write(1,bank[0],2)); // overlapping const view preserves copied bytes
    CHECK_FALSE(bank.supported(0));CHECK_FALSE(bank.supported(1));CHECK(bank.supported(2));
}

TEST_CASE("draw data carries the constant generation it was created with") {
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(source_program(),{},reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    rhi::VertexConstantRegisters registers;
    float raw[192][4]{};
    CHECK(rhi::VertexDrawData::create(shader,registers,640,480,1,reason)->constant_generation() == 0);
    CHECK(rhi::VertexDrawData::create(shader,raw,640,480,1,reason)->constant_generation() == 0);
    CHECK(rhi::VertexDrawData::create(shader,registers,640,480,1,reason,false,42)->constant_generation() == 42);
    CHECK(rhi::VertexDrawData::create(shader,raw,640,480,1,reason,false,uint64_t(1) << 40)->constant_generation() ==
          (uint64_t(1) << 40));
}

TEST_CASE("constant validity follows selected immutable snapshot values") {
    std::string reason;
    auto shader=rhi::VertexProgramSnapshot::create(source_program(),{},reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    REQUIRE(shader->lowered().constants == std::vector<uint8_t>{59});
    rhi::VertexConstantRegisters bank;
    uint32_t exceptional[4]={0x7F800001u,0,0,0};
    REQUIRE(bank.write(97,exceptional,1)); // unbound signaling NaN must not reject
    auto original=rhi::VertexDrawData::create(shader,bank,640,480,1,reason);
    REQUIRE(bool(original));
    CHECK(original->constants_supported());
    REQUIRE(bank.write(59,exceptional,1));
    auto rejected=rhi::VertexDrawData::create(shader,bank,640,480,1,reason);
    REQUIRE(bool(rejected));
    CHECK_FALSE(rejected->constants_supported());
    CHECK(std::memcmp(rejected->constants()[0].data(),exceptional,16)==0);
    const float repaired[4]={1,2,3,4};REQUIRE(bank.write(59,repaired,1));
    auto current=rhi::VertexDrawData::create(shader,bank,640,480,1,reason);
    REQUIRE(bool(current));
    CHECK(current->constants_supported());
    bank.clear();
    CHECK(original->constants_supported());
    CHECK_FALSE(rejected->constants_supported());
    CHECK(std::memcmp(current->constants()[0].data(),repaired,16)==0);
    // The raw-array API must derive exactly the same property without trusting
    // an external boolean, and preserve exceptional bits for CPU fallback.
    float raw[192][4]{};std::memcpy(raw[59],exceptional,16);
    auto raw_data=rhi::VertexDrawData::create(shader,raw,640,480,1,reason);
    REQUIRE(bool(raw_data));
    CHECK_FALSE(raw_data->constants_supported());
    auto frame=record_draw(raw_data);
    const auto& draw=frame.draws()[0];
    CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,draw,reason));
    CHECK(reason == "exceptional vertex constant requires CPU fallback");
    auto program=source_program();program.code[0].relative=true;
    xshader::VertexGlslLimits limits;limits.constants=192;limits.relative_constants=true;
    auto relative=rhi::VertexProgramSnapshot::create(program,limits,reason);
    REQUIRE_MESSAGE(bool(relative),reason);REQUIRE(relative->lowered().relative_constants);
    REQUIRE(bank.write(97,exceptional,1));
    auto full=rhi::VertexDrawData::create(relative,bank,640,480,1,reason);
    REQUIRE(bool(full));CHECK_FALSE(full->constants_supported());
    CHECK(full->constants().size()==192);
}

TEST_CASE("vertex payload owns exact microcode including words after END") {
    xshader_test::Fields fields;
    fields.mac = xshader_test::kMacMov; fields.a_mux = xshader_test::kMuxInput;
    fields.input = 3; fields.out_mask = 15; fields.out_address = 0; fields.final = 1;
    auto words = xshader_test::program({xshader_test::encode(fields), xshader_test::encode({})});
    const auto original = words;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), {}, reason);
    REQUIRE_MESSAGE(bool(shader), reason);
    REQUIRE(shader->program().code.size() == 1);
    CHECK(shader->microcode() == original);
    words.back() ^= 0x80000000u; // after END: same decoded program, different bank identity
    auto other = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), {}, reason);
    REQUIRE_MESSAGE(bool(other), reason);
    CHECK(shader->microcode() != other->microcode());
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
    auto frame = record_draw(data);
    words.clear(); words.shrink_to_fit(); data.reset(); shader.reset(); other.reset();
    CHECK(frame.draws()[0].vertex_data->shader().microcode() == original);
    CHECK(frame.draws()[0].vertex_data->shader().lowered().inputs == std::vector<uint8_t>{3});
    CHECK(rhi::validate(frame).empty());
    CHECK(rhi::VertexProgramSnapshot::create(source_program(), {}, reason)->microcode().empty());
}

TEST_CASE("vertex payload refuses ambiguous or malformed microcode identities") {
    const auto valid = xshader_test::vs144_like_program();
    std::string reason;
    CHECK_FALSE(bool(rhi::VertexProgramSnapshot::create_microcode(nullptr, valid.size(), {}, reason)));
    CHECK_FALSE(reason.empty());
    CHECK_FALSE(bool(rhi::VertexProgramSnapshot::create_microcode(valid.data(), 0, {}, reason)));
    CHECK_FALSE(bool(rhi::VertexProgramSnapshot::create_microcode(valid.data(), valid.size()-1, {}, reason)));
    auto words = valid; words.push_back(0);
    CHECK_FALSE(bool(rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), {}, reason)));
    words = valid; words[0] ^= 1;
    CHECK_FALSE(bool(rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), {}, reason)));
    words = valid; words[1+4+1] |= 15u << 21; // invalid MAC opcode before END
    CHECK_FALSE(bool(rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), {}, reason)));
    CHECK_FALSE(reason.empty());
}

TEST_CASE("vertex payload snapshots program constants and caller bytes before delayed use") {
    auto program = source_program();
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(program, {}, reason);
    REQUIRE_MESSAGE(bool(shader), reason);
    CHECK(shader->binding_bounds_sufficient()); // one MAD cannot overflow this binding envelope
    float constants[192][4]{};
    constants[59][2] = 0.75f;
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 16777215, reason);
    REQUIRE_MESSAGE(bool(data), reason);
    auto frame = record_draw(data);
    program.code[0].input_index = 5; program.code.clear();
    constants[59][2] = 99;
    data.reset(); shader.reset();
    REQUIRE(frame.draws().size() == 1);
    const auto& owned = *frame.draws()[0].vertex_data;
    CHECK(owned.shader().program().code[0].input_index == 3);
    CHECK(owned.shader().lowered().constants == std::vector<uint8_t>{59});
    REQUIRE(owned.constants().size() == 1); // no per-draw copy of all 192 slots
    CHECK(owned.constants()[0][2] == 0.75f);
    CHECK(owned.width() == 640); CHECK(owned.height() == 480); CHECK(owned.depth_scale() == 16777215);
    float copied[12]{};
    std::memcpy(copied, frame.arena().data() + frame.draws()[0].vertices.offset, sizeof copied);
    CHECK(copied[0] == 1); CHECK(copied[11] == 12);
    CHECK(rhi::validate(frame).empty());
}

TEST_CASE("backend native vertex fallback renders exclusively from owned snapshots") {
    std::string reason;
    auto program = source_program();
    auto shader = rhi::VertexProgramSnapshot::create(program, {}, reason);
    REQUIRE(bool(shader));
    float constants[192][4]{};
    constants[59][0] = 2.0f; constants[59][1] = 3.0f;
    constants[59][2] = 4.0f; constants[59][3] = 1.0f;
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
    auto source = record_draw(data);
    REQUIRE(rhi::validate(source).empty());
    constants[59][0] = 99; program.code.clear(); shader.reset(); data.reset();
    const auto source_bytes = test_support::arena_bytes(source);
    SUBCASE("inherited fixed-function state leaves every programmable output unchanged") {
        rhi::NativeVertexFallback baseline, altered;
        REQUIRE(rhi::lower_native_vertex_draw(source, source.draws()[0], baseline, reason));
        auto draw = source.draws()[0];
        draw.program.lighting = true;
        draw.program.tex_source[0] = rhi::TexSource::CameraSpaceNormal;
        draw.program.tex_source[1] = rhi::TexSource::UV1;
        draw.program.tex_matrix[0] = draw.program.tex_matrix[1] = true;
        // These uniforms belong only to fixed-function execution. An NV2A
        // snapshot must not read them or apply another coordinate transform.
        std::memset(&draw.vertex_uniforms, 0xFF, sizeof draw.vertex_uniforms);
        REQUIRE(rhi::lower_native_vertex_draw(source, draw, altered, reason));
        CHECK(test_support::arena_bytes(altered.storage) == test_support::arena_bytes(baseline.storage));
        CHECK(altered.draw.program == baseline.draw.program);
        CHECK(test_support::arena_bytes(source) == source_bytes);
    }
    rhi::NativeVertexFallback fallback;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(source, source.draws()[0], fallback, reason), reason);
    CHECK(test_support::arena_bytes(source) == source_bytes);
    CHECK(fallback.draw.program.vertex == rhi::VertexMode::PreTransformed);
    CHECK_FALSE(bool(fallback.draw.vertex_data));
    CHECK(fallback.draw.layout.count == 7);
    CHECK(fallback.draw.count == 3);
    // MAD produces window position (4,9,16,5) for the first source vertex;
    // target conversion must happen exactly once, with the snap-to-1/16 rule.
    float position[4];
    std::memcpy(position, fallback.storage.arena().data() + fallback.draw.vertices.offset, sizeof position);
    CHECK(position[0] == (2.0f * 4.0f / 640.0f - 1.0f) * 5.0f);
    CHECK(position[1] == (1.0f - 2.0f * 9.0f / 480.0f) * 5.0f);
    CHECK(position[2] == 80.0f);
    CHECK(position[3] == 5.0f);
}

TEST_CASE("backend native vertex fallback retains the verified native kernel across delayed draws") {
    kernel_calls = kernel_vertices = 0;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(source_program(),{},reason,&reference_kernel);
    REQUIRE(bool(shader));
    float constants[192][4]{};
    constants[59][0] = 2; constants[59][1] = 3; constants[59][2] = 4; constants[59][3] = 1;
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    auto source = record_draw(data);
    std::memset(constants,0,sizeof constants); shader.reset(); data.reset();
    rhi::NativeVertexFallback fallback;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(source,source.draws()[0],fallback,reason),reason);
    CHECK(kernel_calls == 1); CHECK(kernel_vertices == 3);
    float position[4];
    std::memcpy(position,fallback.storage.arena().data()+fallback.draw.vertices.offset,sizeof position);
    CHECK(position[3] == 5);
}

TEST_CASE("backend native vertex fallback scales target texel outputs after program execution") {
    auto program = source_program();
    auto& ins = program.code[0];
    ins.mac = xshader::MacOp::Mov; ins.a.type = xshader::RegType::Constant;
    ins.output = xshader::Output::T2;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(program,{},reason);
    REQUIRE(bool(shader));
    float constants[192][4]{};
    constants[59][0] = 64; constants[59][1] = 32; constants[59][2] = 2; constants[59][3] = 4;
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    auto source = record_draw(data,{},0);
    auto draw = source.draws()[0];
    draw.vertex_texture_scale[2][0] = 1.0f/64;
    draw.vertex_texture_scale[2][1] = 1.0f/32;
    rhi::NativeVertexFallback fallback;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(source,draw,fallback,reason),reason);
    xshader::VertexOut output;
    std::memcpy(&output,fallback.storage.arena().data()+fallback.draw.vertices.offset,sizeof output);
    CHECK(output.t[2][0] == 1); CHECK(output.t[2][1] == 1);
    CHECK(output.t[2][2] == 2); CHECK(output.t[2][3] == 4);
}

TEST_CASE("backend native vertex fallback owns point sizes without widening ordinary vertices") {
    kernel_calls = kernel_vertices = 0;
    auto program = source_program();
    program.code[0].final = false;
    auto point = program.code[0];
    point.mac = xshader::MacOp::Mov; point.a.type = xshader::RegType::Input;
    point.output = xshader::Output::Pts; point.output_mask = 8; point.final = true;
    program.code.push_back(point);
    std::string reason;
    // This legacy kernel computes the same ordinary outputs, but its ABI
    // cannot export the added oPts instruction. Point draws must bypass it.
    auto shader = rhi::VertexProgramSnapshot::create(program,{},reason,&reference_kernel);
    REQUIRE_MESSAGE(bool(shader),reason);
    float constants[192][4]{};
    constants[59][3] = 1;
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    REQUIRE_MESSAGE(bool(data),reason);
    rhi::FrameList source;
    source.begin_frame(1); source.begin_pass({},{});
    rhi::DrawCall draw;
    draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
    draw.prim = rhi::Prim::PointList; draw.first = 1; draw.count = 3;
    draw.layout.stride = 16; draw.layout.count = 1;
    draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
    // More than one batch and a partial final batch. The caller's storage is
    // destroyed before execution, and indexed order differs from source order.
    std::vector<std::array<float,4>> raw(xshader::kBatchLanes + 3);
    for (size_t i=0;i<raw.size();++i) raw[i] = {float(i)+0.5f,0,0,1};
    draw.vertices = source.append(raw.data(),raw.size()*sizeof raw[0]);
    const uint16_t indices[] = {0xFFFF,34,2,2};
    draw.indices = source.append(indices,sizeof indices);
    source.draw(draw); source.end_pass(); source.present();
    CHECK(rhi::validate(source).empty());
    raw.clear(); shader.reset(); data.reset(); draw.vertex_data.reset();
    rhi::NativeVertexFallback fallback;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(source,source.draws()[0],fallback,reason),reason);
    REQUIRE(fallback.point_sizes.size() == xshader::kBatchLanes + 3);
    CHECK(kernel_calls == 0); CHECK(kernel_vertices == 0);
    for (size_t i=0;i<fallback.point_sizes.size();++i) CHECK(fallback.point_sizes[i] == float(i)+0.5f);
    CHECK(sizeof(xshader::VertexOut) == 116);
    CHECK(fallback.draw.layout.stride == 116);
    CHECK(fallback.draw.first == 1); CHECK(fallback.draw.count == 3);
    CHECK(std::memcmp(fallback.storage.arena().data()+fallback.draw.indices.offset,indices,sizeof indices) == 0);
    auto triangle = source.draws()[0]; triangle.prim = rhi::Prim::TriangleList;
    REQUIRE(rhi::lower_native_vertex_draw(source,triangle,fallback,reason));
    CHECK(kernel_calls == 2); CHECK(kernel_vertices == xshader::kBatchLanes + 3);
    CHECK(fallback.point_sizes.empty());
    REQUIRE(rhi::lower_native_vertex_draw(source,source.draws()[0],fallback,reason));
    const auto retained_bytes = test_support::arena_bytes(fallback.storage);
    CHECK_FALSE(rhi::lower_native_vertex_draw(fallback.storage,fallback.draw,fallback,reason));
    CHECK(fallback.point_sizes.empty());
    CHECK(test_support::arena_bytes(fallback.storage) == retained_bytes);
    REQUIRE(rhi::lower_native_vertex_draw(source,source.draws()[0],fallback,reason));
    auto invalid = source.draws()[0]; invalid.vertex_data.reset();
    CHECK_FALSE(rhi::lower_native_vertex_draw(source,invalid,fallback,reason));
    CHECK(fallback.point_sizes.empty());
}

TEST_CASE("backend native vertex point fallback preserves exceptional size bits") {
    auto program = source_program();
    program.code[0].final = false;
    auto point = program.code[0];
    point.mac = xshader::MacOp::Mov; point.a.type = xshader::RegType::Input;
    point.output = xshader::Output::Pts; point.output_mask = 8; point.final = true;
    program.code.push_back(point);
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(program,{},reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    float constants[192][4]{};
    constants[59][3] = 1;
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    REQUIRE_MESSAGE(bool(data),reason);
    // IEEE-754 binary32: -0, -4.5, +infinity and a quiet NaN with a distinct
    // payload. Raw preservation must not clamp or canonicalize these sizes.
    const uint32_t bits[] = {0x80000000,0xC0900000,0x7F800000,0x7FC12345};
    float raw[4][4]{};
    for (size_t i=0;i<4;++i) { std::memcpy(&raw[i][0],&bits[i],4); raw[i][3] = 1; }
    rhi::FrameList source;
    rhi::DrawCall draw;
    draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
    draw.prim = rhi::Prim::PointList; draw.count = 4;
    draw.layout.stride = 16; draw.layout.count = 1;
    draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float4,0};
    draw.vertices = source.append(raw,sizeof raw);
    std::memset(raw,0,sizeof raw); shader.reset(); data.reset();
    rhi::NativeVertexFallback fallback;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(source,draw,fallback,reason),reason);
    REQUIRE(fallback.point_sizes.size() == 4);
    for (size_t i=0;i<4;++i) {
        uint32_t actual; std::memcpy(&actual,&fallback.point_sizes[i],4);
        CHECK(actual == bits[i]);
    }
}

TEST_CASE("vertex payload target draw survives queue drop while backbuffer draw is released") {
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(source_program(), {}, reason);
    REQUIRE_MESSAGE(bool(shader), reason);
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader, constants, 32, 32, 1, reason);
    REQUIRE_MESSAGE(bool(data), reason);
    std::weak_ptr<const rhi::VertexDrawData> lifetime = data;
    SUBCASE("render target survives") {
        auto dropped = record_draw(data, rhi::Target{7,0}); data.reset();
        rhi::FrameList next; next.begin_frame(2); next.begin_pass({}, {}); next.end_pass(); next.present();
        next.absorb_resources(std::move(dropped)); dropped.reset();
        CHECK_FALSE(lifetime.expired());
        REQUIRE(next.draws().size() == 1);
        CHECK(next.draws()[0].vertex_data->width() == 32);
        float first = 0; std::memcpy(&first, next.arena().data() + next.draws()[0].vertices.offset, sizeof first);
        CHECK(first == 1);
        CHECK(rhi::validate(next).empty());
        next.reset(); CHECK(lifetime.expired());
    }
    SUBCASE("back buffer draw is discarded") {
        auto dropped = record_draw(data); data.reset();
        rhi::FrameList next; next.begin_frame(2); next.begin_pass({}, {}); next.end_pass(); next.present();
        next.absorb_resources(std::move(dropped)); dropped.reset();
        CHECK(lifetime.expired()); CHECK(next.draws().empty());
    }
}

TEST_CASE("vertex payload rejects exceptional intermediates and preserves their owned CPU fallback") {
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.output = xshader::Output::Pos; position.output_mask = 15;
    xshader::Instruction reciprocal;
    reciprocal.ilu = xshader::IluOp::Rcp; reciprocal.c.type = xshader::RegType::Constant;
    reciprocal.ilu_temp_mask = 15;
    xshader::Instruction nan;
    nan.mac = xshader::MacOp::Add; nan.a.type = nan.c.type = xshader::RegType::Temp;
    nan.c.negate = true; nan.output = xshader::Output::D0; nan.output_mask = 15; nan.final = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{position,reciprocal,nan}},{},reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    CHECK_FALSE(shader->binding_bounds_sufficient()); // RCP needs draw-specific denominator bounds
    float constants[192][4]{}; // all finite, but RCP(0) makes a nonfinite intermediate
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    REQUIRE(bool(data));
    auto frame = record_draw(data);
    CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,frame.draws()[0],reason));
    CHECK(reason == "vertex intermediate range requires CPU fallback at instruction 1");
    rhi::NativeVertexFallback fallback;
    REQUIRE_MESSAGE(rhi::lower_native_vertex_draw(frame,frame.draws()[0],fallback,reason),reason);
    for (size_t i = 0; i < 3; ++i) {
        xshader::VertexOut output;
        std::memcpy(&output,fallback.storage.arena().data()+fallback.draw.vertices.offset+i*sizeof output,sizeof output);
        for (float channel : output.d0) CHECK(channel == 1); // NaN-to-one colour rule
    }
    constants[96][0] = 2;
    data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    frame = record_draw(data);
    CHECK_MESSAGE(rhi::native_vertex_bindings_supported(frame,frame.draws()[0],reason),reason);
}

TEST_CASE("vertex payload admission scans groups tails padding and packed bytes without changing owned data") {
    xshader::Instruction ins;
    ins.ilu = xshader::IluOp::Rcp; ins.c.type = xshader::RegType::Input;
    ins.output = xshader::Output::D0; ins.output_from_ilu = true; ins.output_mask = 15; ins.final = true;
    std::string reason;
    auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{ins}},{},reason);
    REQUIRE(bool(shader));
    float constants[192][4]{};
    auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    rhi::FrameList frame;
    float vertices[130]; for (auto& value : vertices) value = 2;
    rhi::DrawCall draw; draw.vertex_data = data; draw.program.vertex = rhi::VertexMode::Nv2a;
    draw.layout.stride = 4; draw.layout.count = 1;
    draw.layout.attributes[0] = {rhi::AttribSlot(0),rhi::AttribType::Float1,0};
    draw.vertices = frame.append(vertices,sizeof vertices);
    CHECK_MESSAGE(rhi::native_vertex_bindings_supported(frame,draw,reason),reason);
    vertices[129] = 0; draw.vertices = frame.append(vertices,sizeof vertices);
    const auto before = test_support::arena_bytes(frame);
    CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,draw,reason));
    CHECK(reason == "vertex intermediate range requires CPU fallback at instruction 0");
    CHECK(test_support::arena_bytes(frame) == before);
    // FLOAT1's declared W is one, not an undeclared zero lane.
    for (auto& lane : ins.c.swizzle) lane = 3;
    shader = rhi::VertexProgramSnapshot::create(xshader::Program{{ins}},{},reason);
    draw.vertex_data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    CHECK_MESSAGE(rhi::native_vertex_bindings_supported(frame,draw,reason),reason);
    draw.layout.attributes[0].type = rhi::AttribType::UByte4Norm;
    uint8_t packed[4] = {128,64,32,255}; draw.vertices = frame.append(packed,sizeof packed);
    CHECK(rhi::native_vertex_bindings_supported(frame,draw,reason));
    packed[3] = 0; draw.vertices = frame.append(packed,sizeof packed);
    CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,draw,reason));
}

TEST_CASE("vertex payload admission keeps mixed unaligned declarations and group tails exact") {
    xshader::Instruction position;
    position.mac=xshader::MacOp::Mov; position.a.type=xshader::RegType::Input;
    position.input_index=3; position.output=xshader::Output::Pos; position.output_mask=15;
    xshader::Instruction reciprocal;
    reciprocal.ilu=xshader::IluOp::Rcp; reciprocal.c.type=xshader::RegType::Input;
    reciprocal.input_index=7; reciprocal.output=xshader::Output::D0;
    reciprocal.output_from_ilu=true; reciprocal.output_mask=15; reciprocal.final=true;
    std::string reason;
    auto shader=rhi::VertexProgramSnapshot::create(xshader::Program{{position,reciprocal}},{},reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    float constants[192][4]{};
    auto data=rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    REQUIRE(bool(data));
    constexpr unsigned stride=21, count=130;
    uint8_t raw[stride*count]{};
    for(unsigned vertex=0;vertex<count;++vertex) {
        const float xyz[]={1,-2,3},denominator=2;
        std::memcpy(raw+vertex*stride+1,xyz,sizeof xyz);
        std::memcpy(raw+vertex*stride+17,&denominator,sizeof denominator);
    }
    rhi::FrameList frame;
    rhi::DrawCall draw; draw.program.vertex=rhi::VertexMode::Nv2a; draw.vertex_data=data;
    draw.layout.stride=stride; draw.layout.count=2;
    draw.layout.attributes[0]={rhi::AttribSlot(0),rhi::AttribType::Float3,1};
    draw.layout.attributes[1]={rhi::AttribSlot(1),rhi::AttribType::Float1,17};
    draw.vertices=frame.append(raw,sizeof raw);
    CHECK_MESSAGE(rhi::native_vertex_bindings_supported(frame,draw,reason),reason);
    const float zero=0;
    std::memcpy(raw+(count-1)*stride+17,&zero,sizeof zero);
    draw.vertices=frame.append(raw,sizeof raw);
    const auto before=test_support::arena_bytes(frame);
    CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,draw,reason));
    CHECK(reason=="vertex intermediate range requires CPU fallback at instruction 1");
    CHECK(test_support::arena_bytes(frame)==before);
    const uint32_t denormal_bits=1;
    std::memcpy(raw+129*stride+1,&denormal_bits,sizeof denormal_bits);
    draw.vertices=frame.append(raw,sizeof raw);
    CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,draw,reason));
    CHECK(reason=="exceptional vertex input requires CPU fallback");
}

TEST_CASE("vertex payload admission refines small rejected ranges without admitting zero divisors") {
    xshader::Instruction reciprocal;
    reciprocal.ilu=xshader::IluOp::Rcp; reciprocal.c.type=xshader::RegType::Input;
    reciprocal.output=xshader::Output::D0; reciprocal.output_from_ilu=true;
    reciprocal.output_mask=15; reciprocal.final=true;
    std::string reason;
    auto shader=rhi::VertexProgramSnapshot::create(xshader::Program{{reciprocal}},{},reason);
    REQUIRE_MESSAGE(bool(shader),reason);
    float constants[192][4]{};
    auto data=rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    REQUIRE(bool(data));
    // Four-vertex subranges have nonzero divisors; the whole enclosure spans
    // zero even though no vertex does. M16 admission still proves every part.
    for (unsigned count:{16u,17u,32u,33u,129u}) {
        CAPTURE(count);
        std::vector<float> values(count);
        for(unsigned i=0;i<count;++i) values[i]=(i/4)%2 ? 2.0f : -2.0f;
        rhi::FrameList frame;
        rhi::DrawCall draw; draw.program.vertex=rhi::VertexMode::Nv2a; draw.vertex_data=data;
        draw.layout.stride=4; draw.layout.count=1;
        draw.layout.attributes[0]={rhi::AttribSlot(0),rhi::AttribType::Float1,0};
        draw.vertices=frame.append(values.data(),values.size()*sizeof(float));
        const auto before=test_support::arena_bytes(frame);
        CHECK(rhi::native_vertex_bindings_supported(frame,draw,reason)==(count<=32));
        CHECK(test_support::arena_bytes(frame)==before);
        auto point_program=reciprocal;
        point_program.output=xshader::Output::Pts; point_program.output_mask=8;
        auto point_shader=rhi::VertexProgramSnapshot::create(xshader::Program{{point_program}},{},reason);
        REQUIRE(bool(point_shader));
        auto point_draw=draw; point_draw.prim=rhi::Prim::PointList;
        point_draw.vertex_data=rhi::VertexDrawData::create(point_shader,constants,640,480,1,reason);
        REQUIRE(bool(point_draw.vertex_data));
        CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,point_draw,reason));
        CHECK(test_support::arena_bytes(frame)==before);
        // Failure retains the original group diagnostic, including late tails.
        values.back()=0;
        draw.vertices=frame.append(values.data(),values.size()*sizeof(float));
        const auto with_zero=test_support::arena_bytes(frame);
        CHECK_FALSE(rhi::native_vertex_bindings_supported(frame,draw,reason));
        CHECK(reason=="vertex intermediate range requires CPU fallback at instruction 0");
        CHECK(test_support::arena_bytes(frame)==with_zero);
    }
}

TEST_CASE("vertex payload admission preserves normalized byte extrema across group tails") {
    xshader::Instruction reciprocal;
    reciprocal.ilu = xshader::IluOp::Rcp;
    reciprocal.c.type = xshader::RegType::Input;
    reciprocal.input_index = 7;
    reciprocal.output = xshader::Output::D0;
    reciprocal.output_from_ilu = true;
    reciprocal.output_mask = 15;
    reciprocal.final = true;
    float constants[192][4]{};
    for (unsigned lane = 0; lane < 4; ++lane) {
        for (auto& component : reciprocal.c.swizzle) component = uint8_t(lane);
        std::string reason;
        auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{reciprocal}}, {}, reason);
        REQUIRE_MESSAGE(bool(shader), reason);
        auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
        REQUIRE(bool(data));
        // Odd stride/offset prevent aligned-word assumptions. The last two
        // vertices belong to a separate 128-vertex admission group (M16).
        constexpr unsigned stride = 7, count = 130;
        std::array<uint8_t, stride * count> raw{};
        for (unsigned vertex = 0; vertex < count; ++vertex)
            for (unsigned component = 0; component < 4; ++component)
                raw[vertex * stride + 1 + component] = uint8_t(1 + vertex % 255);
        for (unsigned value = 0; value < 256; ++value) {
            CAPTURE(lane);
            CAPTURE(value);
            raw[(count - 1) * stride + 1 + lane] = uint8_t(value);
            rhi::FrameList frame;
            rhi::DrawCall draw;
            draw.program.vertex = rhi::VertexMode::Nv2a;
            draw.vertex_data = data;
            draw.layout.stride = stride;
            draw.layout.count = 1;
            draw.layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::UByte4Norm, 1};
            draw.vertices = frame.append(raw.data(), raw.size());
            const auto before = test_support::arena_bytes(frame);
            CHECK(rhi::native_vertex_bindings_supported(frame, draw, reason) == (value != 0));
            CHECK(reason == (value == 0 ? "vertex intermediate range requires CPU fallback at instruction 0" : ""));
            CHECK(test_support::arena_bytes(frame) == before);
        }
    }
}

TEST_CASE("vertex payload point admission checks final masked and dual-issued size") {
    xshader::Instruction point;
    point.mac = xshader::MacOp::Mov; point.a.type = xshader::RegType::Input;
    point.input_index = 3; point.output = xshader::Output::Pts;
    point.output_mask = 8; point.final = true;
    float constants[192][4]{};
    std::string reason;
    const auto admitted = [&](xshader::Program program, rhi::Prim primitive) {
        auto shader = rhi::VertexProgramSnapshot::create(program,{},reason);
        REQUIRE_MESSAGE(bool(shader),reason);
        auto data = rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
        REQUIRE(bool(data));
        auto frame = record_draw(data);
        auto draw = frame.draws()[0]; draw.prim = primitive;
        return rhi::native_vertex_bindings_supported(frame,draw,reason);
    };
    CHECK(admitted(xshader::Program{{point}},rhi::Prim::PointList));
    point.a.negate = true;
    CHECK_FALSE(admitted(xshader::Program{{point}},rhi::Prim::PointList));
    CHECK(reason == "vertex point-size range requires CPU fallback");
    CHECK(admitted(xshader::Program{{point}},rhi::Prim::TriangleList));
    point.output_mask = 4; // oPts.y leaves the default x=0 intact.
    CHECK(admitted(xshader::Program{{point}},rhi::Prim::PointList));
    point.output_mask = 8; point.final = false;
    auto overwrite = point; overwrite.a.negate = false; overwrite.final = true;
    CHECK(admitted(xshader::Program{{point,overwrite}},rhi::Prim::PointList));
    point.final = true; // A post-END write cannot rescue a negative size.
    CHECK_FALSE(admitted(xshader::Program{{point,overwrite}},rhi::Prim::PointList));
    point.ilu = xshader::IluOp::Mov; point.c.type = xshader::RegType::Input;
    point.output_from_ilu = true;
    CHECK(admitted(xshader::Program{{point}},rhi::Prim::PointList));
    point.c.negate = true;
    CHECK_FALSE(admitted(xshader::Program{{point}},rhi::Prim::PointList));
}

TEST_CASE("vertex payload fallback reuses batches without stale undeclared inputs or FLOATn padding") {
    xshader::Instruction position;
    position.mac = xshader::MacOp::Mov; position.a.type = xshader::RegType::Input;
    position.input_index = 3; position.output = xshader::Output::Pos; position.output_mask = 15;
    auto color = position;
    color.input_index = 7; color.output = xshader::Output::D0; color.final = true;
    xshader::VertexGlslLimits limits; limits.declared_inputs = 1u << 3;
    float constants[192][4]{};
    std::string reason;
    rhi::NativeVertexFallback reused;
    for (bool native : {false, true}) for (unsigned lanes : {4u,1u,3u,2u,4u}) {
        CAPTURE(native); CAPTURE(lanes);
        auto seeded_limits = limits;
        seeded_limits.declared_inputs |= 1u << 7;
        auto seeded_shader = rhi::VertexProgramSnapshot::create(xshader::Program{{position,color}}, seeded_limits,
            reason, native ? padding_kernel : nullptr);
        REQUIRE(bool(seeded_shader));
        auto seeded_data = rhi::VertexDrawData::create(seeded_shader, constants, 640, 480, 1, reason);
        REQUIRE(bool(seeded_data));
        float seeded_vertices[65][8];
        for (auto& vertex : seeded_vertices) for (auto& value : vertex) value = 1;
        rhi::FrameList seeded_frame; rhi::DrawCall seeded_draw;
        seeded_draw.program.vertex = rhi::VertexMode::Nv2a; seeded_draw.vertex_data = seeded_data;
        seeded_draw.layout.stride = 32; seeded_draw.layout.count = 2;
        seeded_draw.layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float4, 0};
        seeded_draw.layout.attributes[1] = {rhi::AttribSlot(1), rhi::AttribType::Float4, 16};
        seeded_draw.vertices = seeded_frame.append(seeded_vertices, sizeof seeded_vertices);
        REQUIRE(rhi::lower_native_vertex_draw(seeded_frame, seeded_draw, reused, reason));
        auto shader = rhi::VertexProgramSnapshot::create(xshader::Program{{position,color}}, limits,
            reason, native ? padding_kernel : nullptr);
        REQUIRE_MESSAGE(bool(shader), reason);
        REQUIRE(shader->lowered().inputs == std::vector<uint8_t>{3});
        auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
        REQUIRE(bool(data));
        constexpr unsigned count = 65; // two complete batches and one tail
        const unsigned stride = lanes * 4 + 1;
        std::vector<uint8_t> raw(count * stride);
        for (unsigned vertex = 0; vertex < count; ++vertex) for (unsigned lane = 0; lane < lanes; ++lane) {
            const float value = float(vertex + lane + 1);
            std::memcpy(raw.data() + vertex * stride + 1 + lane * 4, &value, 4);
        }
        rhi::FrameList frame; rhi::DrawCall draw;
        draw.program.vertex = rhi::VertexMode::Nv2a; draw.vertex_data = data;
        draw.layout.stride = uint16_t(stride); draw.layout.count = 1;
        draw.layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType(lanes - 1), 1};
        draw.vertices = frame.append(raw.data(), raw.size());
        REQUIRE(rhi::lower_native_vertex_draw(frame, draw, reused, reason));
        for (unsigned vertex = 0; vertex < count; ++vertex) {
            xshader::VertexIn input{};
            input.v[3][3] = 1;
            std::memcpy(input.v[3], raw.data() + vertex * stride + 1, lanes * 4);
            xshader::VertexOut expected;
            const char* unsupported = nullptr;
            REQUIRE(xshader::run(shader->program(), constants, input, expected, &unsupported));
            float clip[4];
            xshader::window_to_clip(expected.pos, 640, 480, 1, clip);
            std::memcpy(expected.pos, clip, sizeof clip);
            CHECK(std::memcmp(reused.storage.arena_bytes(reused.draw.vertices) + vertex * sizeof expected,
                &expected, sizeof expected) == 0);
        }
    }
}

TEST_CASE("GXM CPU vertex fallback writes final packets without an intermediate arena") {
    std::string reason;
    float constants[192][4]{};
    for (auto& value : constants[59]) value = 1;
    auto shader = rhi::VertexProgramSnapshot::create(source_program(), {}, reason);
    REQUIRE(bool(shader));
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 16777215, reason);
    REQUIRE(bool(data));
    for (unsigned mode = 0; mode < 3; ++mode) {
        CAPTURE(mode);
        auto frame = record_draw(data);
        auto draw = frame.draws()[0];
        draw.first = 1; draw.count = 2;
        draw.program.combiners = mode == 2;
        if (mode == 1) {
            draw.program.stages[0].color_op = rhi::StageOp::SelectArg1;
            draw.program.stages[0].color_arg1 = rhi::StageArg::Texture;
        }
        const uint16_t indices[] = {2,1,0};
        draw.indices = frame.append(indices, sizeof indices);
        draw.vertex_texture_scale[0][0] = 0.125f;
        draw.vertex_texture_scale[0][1] = 0.25f;
        const auto original = test_support::arena_bytes(frame);
        rhi::NativeVertexFallback reference, scratch;
        REQUIRE(rhi::lower_native_vertex_draw(frame, draw, reference, reason));
        rhi::FrameList packed; rhi::DrawCall output;
        REQUIRE_MESSAGE(rhi::gxm::vertex_fallback(frame, draw, scratch, packed, output, reason), reason);
        CHECK(scratch.storage.arena().empty());
        const auto layout = mode == 2 ? rhi::gxm::diagnostic_combiner_layout() :
            (mode == 1 ? rhi::gxm::diagnostic_textured_layout() : rhi::gxm::diagnostic_layout());
        CHECK(output.layout == layout);
        CHECK(output.first == draw.first); CHECK(output.count == draw.count);
        CHECK(output.vertices.size == 3 * layout.stride);
        CHECK(std::memcmp(packed.arena_bytes(output.indices), indices, sizeof indices) == 0);
        for (unsigned vertex = 0; vertex < 3; ++vertex) {
            xshader::VertexOut expected;
            std::memcpy(&expected, reference.storage.arena_bytes(reference.draw.vertices) + vertex * sizeof expected, sizeof expected);
            const auto* actual = packed.arena_bytes(output.vertices) + vertex * layout.stride;
            CHECK(std::memcmp(actual, &expected, mode == 2 ? 112 : 32) == 0);
            if (mode == 1) CHECK(std::memcmp(actual + 32, expected.t[0], 16) == 0);
        }
        CHECK(test_support::arena_bytes(frame) == original);
    }
}

TEST_CASE("GXM CPU point fallback packs owned sizes with original first and indices") {
    auto program=source_program(); program.code[0].final=false;
    auto point=program.code[0]; point.mac=xshader::MacOp::Mov;
    point.output=xshader::Output::Pts; point.output_mask=8; point.final=true;
    program.code.push_back(point);
    float constants[192][4]{};
    std::string reason;
    auto shader=rhi::VertexProgramSnapshot::create(program,{},reason);
    REQUIRE(bool(shader));
    auto data=rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    auto frame=record_draw(data); auto draw=frame.draws()[0];
    draw.prim=rhi::Prim::PointList; draw.first=1; draw.count=2;
    const uint16_t indices[]={2,1,0}; draw.indices=frame.append(indices,sizeof indices);
    rhi::NativeVertexFallback scratch; rhi::FrameList packed; rhi::DrawCall output;
    REQUIRE_MESSAGE(rhi::gxm::vertex_fallback(frame,draw,scratch,packed,output,reason),reason);
    CHECK(output.layout==rhi::gxm::diagnostic_layout(true));
    CHECK(output.first==1); CHECK(output.count==2);
    CHECK(std::memcmp(packed.arena_bytes(output.indices),indices,sizeof indices)==0);
    for (unsigned i=0;i<3;++i) {
        float size; std::memcpy(&size,packed.arena_bytes(output.vertices)+i*36+32,4);
        CHECK(size==float(i*4+1));
    }
    point.a.negate=true; program.code.back()=point;
    shader=rhi::VertexProgramSnapshot::create(program,{},reason);
    draw.vertex_data=rhi::VertexDrawData::create(shader,constants,640,480,1,reason);
    CHECK_FALSE(rhi::gxm::vertex_fallback(frame,draw,scratch,packed,output,reason));
    CHECK(reason=="GXM point size must be finite and nonnegative");
    CHECK(packed.arena().empty()); CHECK(output.vertices.size==0);
}

TEST_CASE("vertex payload validation refuses NV2A draws without immutable metadata") {
    auto frame = record_draw({});
    CHECK(rhi::validate(frame) == "NV2A draw without vertex data");
}

TEST_CASE("vertex payload rejects malformed dimensions constants and layouts before use") {
    std::string reason;
    float constants[192][4]{};
    CHECK_FALSE(bool(rhi::VertexDrawData::create({}, constants, 640, 480, 1, reason)));
    CHECK(reason == "vertex snapshot has no program");
    auto shader = rhi::VertexProgramSnapshot::create(source_program(), {}, reason);
    REQUIRE(bool(shader));
    for (float bad : {0.0f, -1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        CAPTURE(bad);
        CHECK_FALSE(bool(rhi::VertexDrawData::create(shader, constants, bad, 480, 1, reason)));
        CHECK_FALSE(bool(rhi::VertexDrawData::create(shader, constants, 640, bad, 1, reason)));
        CHECK_FALSE(bool(rhi::VertexDrawData::create(shader, constants, 640, 480, bad, reason)));
        CHECK(reason == "vertex snapshot has invalid target dimensions");
    }
    constants[59][0] = std::numeric_limits<float>::quiet_NaN();
    const auto exceptional = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
    REQUIRE(bool(exceptional)); // keep exceptional bits for backend fallback
    CHECK(std::isnan(exceptional->constants()[0][0]));
    constants[59][0] = 0;
    constants[0][0] = std::numeric_limits<float>::quiet_NaN(); // unread data is irrelevant
    auto data = rhi::VertexDrawData::create(shader, constants, 640, 480, 1, reason);
    REQUIRE(bool(data));
    CHECK(rhi::validate(record_draw(data, {}, 9)) == "Draw layout with more than 8 attributes");
    CHECK(rhi::validate(record_draw(data, {}, 0)) == "NV2A draw input layout disagrees with its program");
    CHECK(rhi::validate(record_draw(data, {}, 1, rhi::AttribSlot::Tex3)) == "NV2A draw input layout disagrees with its program");
    CHECK(rhi::validate(record_draw(data, {}, 1, rhi::AttribSlot::Position, rhi::VertexMode::PreTransformed)) == "vertex payload on a fixed draw");
    auto relative = source_program(); relative.code[0].relative = true;
    CHECK_FALSE(bool(rhi::VertexProgramSnapshot::create(relative, {}, reason)));
    CHECK(reason == "relative vertex constants require CPU fallback");
}

TEST_CASE("bounded vertex lowering is selected only for bounded snapshots and bindings") {
    std::string reason;
    auto strict = rhi::VertexProgramSnapshot::create(source_program(), {}, reason);
    REQUIRE_MESSAGE(bool(strict), reason);
    CHECK(strict->bounded_lowering() == nullptr);
    float constants[192][4]{};
    constants[59][0] = 0x1p24f;
    auto data = rhi::VertexDrawData::create(strict, constants, 640, 480, 1, reason, true);
    REQUIRE(bool(data));
    CHECK(&data->lowering() == &strict->lowered()); // no bounded program to select
    xshader::VertexGlslLimits limits;
    limits.arithmetic = xshader::VertexArithmetic::Bounded;
    auto both = rhi::VertexProgramSnapshot::create(source_program(), limits, reason);
    REQUIRE_MESSAGE(bool(both), reason);
    // The strict lowering, and its program identity, are unchanged.
    CHECK(both->lowered().arithmetic == xshader::VertexArithmetic::Strict);
    CHECK(both->lowered().source == strict->lowered().source);
    REQUIRE(both->bounded_lowering() != nullptr);
    CHECK(both->bounded_lowering()->arithmetic == xshader::VertexArithmetic::Bounded);
    CHECK(both->bounded_lowering()->constants == both->lowered().constants);
    CHECK(both->bounded_lowering()->inputs == both->lowered().inputs);
    data = rhi::VertexDrawData::create(both, constants, 640, 480, 1, reason, true);
    REQUIRE(bool(data));
    CHECK(&data->lowering() == both->bounded_lowering());
    // Attributes the caller could not prove bounded select the strict program.
    data = rhi::VertexDrawData::create(both, constants, 640, 480, 1, reason, false);
    REQUIRE(bool(data));
    CHECK(&data->lowering() == &both->lowered());
    // So does any bound constant beyond 2^24, infinite or NaN; unbound slots do not matter.
    constants[97][0] = std::numeric_limits<float>::quiet_NaN();
    data = rhi::VertexDrawData::create(both, constants, 640, 480, 1, reason, true);
    CHECK(&data->lowering() == both->bounded_lowering());
    for (float value : {std::nextafter(0x1p24f, 1.0e30f), std::numeric_limits<float>::infinity(),
                        -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        CAPTURE(value);
        constants[59][3] = value;
        data = rhi::VertexDrawData::create(both, constants, 640, 480, 1, reason, true);
        REQUIRE(bool(data));
        CHECK(&data->lowering() == &both->lowered());
        CHECK(std::memcmp(data->constants()[0].data(), constants[59], 16) == 0); // bits still owned
    }
    // Microcode snapshots build the same pair.
    xshader_test::Fields fields;
    fields.mac = xshader_test::kMacMov; fields.a_mux = xshader_test::kMuxInput;
    fields.input = 3; fields.out_mask = 15; fields.out_address = 0; fields.final = 1;
    const auto words = xshader_test::program({xshader_test::encode(fields)});
    auto microcode = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(bool(microcode), reason);
    CHECK(microcode->bounded_lowering() != nullptr);
}

TEST_CASE("vertex attribute bounds read only float lanes at every offset") {
    // FLOAT3 at 0, normalized bytes at 12, FLOAT1 at 17 (unaligned), stride 21.
    rhi::VertexLayout layout;
    layout.stride = 21; layout.count = 3;
    layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float3, 0};
    layout.attributes[1] = {rhi::AttribSlot(1), rhi::AttribType::UByte4Norm, 12};
    layout.attributes[2] = {rhi::AttribSlot(2), rhi::AttribType::Float1, 17};
    std::vector<uint8_t> bytes(3 * 21, 0xFF); // normalized bytes 0xFF read as NaN if treated as floats
    const auto put = [&](size_t vertex, size_t offset, float value) {
        std::memcpy(bytes.data() + vertex * 21 + offset, &value, 4);
    };
    for (size_t vertex = 0; vertex < 3; ++vertex) {
        put(vertex, 0, 1); put(vertex, 4, -0x1p24f); put(vertex, 8, -0.0f); put(vertex, 17, 0x1p24f);
        bytes[vertex * 21 + 16] = 0xFF; // byte between the attributes: no attribute reads it
    }
    CHECK(rhi::vertex_attributes_bounded(bytes.data(), 3, layout));
    CHECK(rhi::vertex_attributes_bounded(bytes.data(), 0, layout));
    for (size_t offset : {size_t(0), size_t(4), size_t(8), size_t(17)})
        for (float value : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(),
                            -std::nextafter(0x1p24f, 1.0e30f)}) {
            CAPTURE(offset); CAPTURE(value);
            put(2, offset, value); // the last vertex: every vertex is read
            CHECK_FALSE(rhi::vertex_attributes_bounded(bytes.data(), 3, layout));
            CHECK(rhi::vertex_attributes_bounded(bytes.data(), 2, layout));
            put(2, offset, 0);
        }
    layout.attributes[0].type = rhi::AttribType::Float4; // now reads bytes 12-15 as a float lane
    CHECK_FALSE(rhi::vertex_attributes_bounded(bytes.data(), 3, layout));
}

TEST_CASE("vertex attribute bounds of a compacted draw read exactly the listed vertices") {
    // FLOAT2 at offset 4 of a 12-byte vertex; five vertices, of which the draw
    // uses 4, 1 and 3 in that order (xd3d8 IndexedVertices::order()).
    rhi::VertexLayout layout;
    layout.stride = 12; layout.count = 1;
    layout.attributes[0] = {rhi::AttribSlot(0), rhi::AttribType::Float2, 4};
    std::vector<uint8_t> bytes(5 * 12, 0xFF); // bytes no attribute reads are NaN as floats
    for (size_t vertex = 0; vertex < 5; ++vertex)
        for (size_t lane = 0; lane < 2; ++lane) {
            const float value = float(vertex) - 0x1p24f * float(lane); // y = -2^24 + vertex: within the bound
            std::memcpy(bytes.data() + vertex * 12 + 4 + lane * 4, &value, 4);
        }
    const uint16_t order[] = {4, 1, 3};
    CHECK(rhi::vertex_attributes_bounded(bytes.data(), order, 3, layout));
    CHECK(rhi::vertex_attributes_bounded(bytes.data(), order, 0, layout));
    // Vertices 0 and 2 are not listed: what they hold does not matter.
    for (size_t unused : {size_t(0), size_t(2)}) {
        const float nan = std::numeric_limits<float>::quiet_NaN();
        std::memcpy(bytes.data() + unused * 12 + 4, &nan, 4);
    }
    CHECK(rhi::vertex_attributes_bounded(bytes.data(), order, 3, layout));
    // Every listed vertex is read, the last one included, at both lanes.
    for (size_t listed : {size_t(4), size_t(1), size_t(3)})
        for (size_t lane = 0; lane < 2; ++lane)
            for (float value : {std::numeric_limits<float>::quiet_NaN(), -std::numeric_limits<float>::infinity(),
                                std::nextafter(0x1p24f, 1.0e30f)}) {
                CAPTURE(listed); CAPTURE(lane); CAPTURE(value);
                uint8_t* at = bytes.data() + listed * 12 + 4 + lane * 4;
                float saved;
                std::memcpy(&saved, at, 4);
                std::memcpy(at, &value, 4);
                CHECK_FALSE(rhi::vertex_attributes_bounded(bytes.data(), order, 3, layout));
                std::memcpy(at, &saved, 4);
            }
    CHECK(rhi::vertex_attributes_bounded(bytes.data(), order, 3, layout));
}

TEST_CASE("M22: gather_constant_rows copies the named rows and returns their largest sign-cleared lane word") {
    // Rows with every kind of lane: negative, infinite, NaN (quiet and signalling), subnormal, at the bounded limit.
    static float constants[192][4];
    uint32_t seed = 12345;
    for (auto& row : constants)
        for (float& lane : row) {
            seed = seed * 1664525u + 1013904223u;
            const uint32_t bits = ((seed >> 3) & 0x4A7FFFFFu) | ((seed & 1u) << 31);   // any sign, magnitude below the limit
            std::memcpy(&lane, &bits, 4);
        }
    const uint32_t special[] = {0x7F800000u, 0xFF800000u, 0x7FC00001u, 0x7F800001u /* signalling */, 0x00000001u,
                                xshader::kBoundedMagnitudeBits, xshader::kBoundedMagnitudeBits + 1u, 0x80000000u};
    for (size_t k = 0; k < 8; ++k) std::memcpy(&constants[100 + k][k % 4], &special[k], 4);
    // Slot lists: increasing, shuffled, repeated, one row, and none.
    std::vector<std::vector<uint8_t>> lists;
    lists.push_back({});
    lists.push_back({7});
    lists.push_back({3, 1, 2});
    std::vector<uint8_t> all(192), reversed(192), repeated(300);
    for (size_t i = 0; i < 192; ++i) { all[i] = uint8_t(i); reversed[i] = uint8_t(191 - i); }
    for (size_t i = 0; i < repeated.size(); ++i) repeated[i] = uint8_t((i * 37) % 192);
    lists.push_back(all);
    lists.push_back(reversed);
    lists.push_back(repeated);
    lists.push_back({100, 101, 102, 103, 104, 105, 106, 107});   // exactly the special rows
    lists.push_back({100});                                      // +inf: unbounded
    lists.push_back({105});                                      // the limit itself: bounded
    for (const auto& slots : lists) {
        std::vector<std::array<float, 4>> out(slots.size() + 2, std::array<float, 4>{9, 9, 9, 9});
        // The destination starts one row in: nothing before or after the rows is written.
        const uint32_t largest = rhi::gather_constant_rows(constants, slots.data(), slots.size(), out.data() + 1);
        uint32_t expected = 0;
        for (size_t i = 0; i < slots.size(); ++i) {
            CHECK(std::memcmp(out[i + 1].data(), constants[slots[i]], 16) == 0);
            for (int lane = 0; lane < 4; ++lane) {
                uint32_t bits;
                std::memcpy(&bits, &constants[slots[i]][lane], 4);
                expected = std::max(expected, bits & 0x7FFFFFFFu);
            }
        }
        CHECK(largest == expected);
        const std::array<float, 4> guard{9, 9, 9, 9};
        CHECK(out.front() == guard);
        CHECK(out.back() == guard);
    }
    // The verdict agrees with the single-row cases above: +inf is past the limit, the limit itself is within it.
    uint8_t just_inf = 100, just_limit = 105;
    std::array<float, 4> row{};
    CHECK(rhi::gather_constant_rows(constants, &just_inf, 1, &row) > xshader::kBoundedMagnitudeBits);
    CHECK(rhi::gather_constant_rows(constants, &just_limit, 1, &row) <= xshader::kBoundedMagnitudeBits);
}
