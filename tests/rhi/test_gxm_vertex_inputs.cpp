#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <cstring>

#include "../xshader/microcode_builder.h"
#include "gxm/m17/fixed_vertex_cg.h"
#include "gxm/m17/vertex_inputs.h"

// M17-D9, D9a: how a draw's vertex bytes reach a program's attributes (plan Task 30).
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {
namespace xt = xshader_test;

// mov oPos, v0 ; mov oD0, v3 ; mov oT0, v15 (END): reads registers 0, 3 and 15.
std::shared_ptr<const VertexProgramSnapshot> snapshot_reading_0_3_15(uint16_t declared_mask) {
    auto mov = [](uint32_t input, uint32_t out_index, bool last) {
        xt::Fields f;
        f.mac = xt::kMacMov;
        f.a_mux = xt::kMuxInput;
        f.input = input;
        f.out_mask = 15;
        f.out_address = xt::output_address(out_index);
        f.final = last ? 1 : 0;
        return xt::encode(f);
    };
    const std::vector<uint32_t> words = xt::program({mov(0, 0, false), mov(3, 3, false), mov(15, 9, true)});
    xshader::VertexGlslLimits limits;
    limits.declared_inputs = declared_mask;
    std::string reason;
    auto shader = VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(bool(shader), reason);
    return shader;
}

VertexLayout layout_of(std::initializer_list<VertexAttribute> attributes, uint16_t stride) {
    VertexLayout layout;
    layout.stride = stride;
    for (const VertexAttribute& attribute : attributes) layout.attributes[layout.count++] = attribute;
    return layout;
}

}  // namespace

TEST_CASE("an NV2A register the layout declares reads the draw's bytes, any other reads the zero float4") {
    // v0 and v3 are declared; the program also reads v15, which the vertex declaration lacks.
    const auto shader = snapshot_reading_0_3_15(0x0009);
    REQUIRE(shader->lowered().inputs == std::vector<uint8_t>{0, 3});
    const VertexLayout layout = layout_of({{AttribSlot::Position, AttribType::Float3, 0},
                                           {AttribSlot::Normal, AttribType::UByte4Norm, 12}}, 16);
    VertexInputs inputs;
    std::string reason;
    REQUIRE_MESSAGE(nv2a_vertex_inputs(*shader, layout, inputs, reason), reason);
    CHECK(inputs.kind == InputKind::Nv2a);
    CHECK(inputs.stride == 16);
    REQUIRE(inputs.inputs.size() == 3);   // used_inputs, ascending
    CHECK(inputs.inputs[0] == VertexInput{0, 0, InputFormat::F32, 3, 0});
    CHECK(inputs.inputs[1] == VertexInput{3, 0, InputFormat::U8N, 4, 12});
    CHECK(inputs.inputs[2] == VertexInput{15, 1, InputFormat::F32, 4, kZeroInputOffset});
    CHECK(inputs.stream_count() == 2);
}

TEST_CASE("an NV2A draw whose registers are all declared uses one stream") {
    const auto shader = snapshot_reading_0_3_15(0x8009);
    const VertexLayout layout = layout_of({{AttribSlot::Position, AttribType::Float4, 0},
                                           {AttribSlot::Normal, AttribType::Float2, 16},
                                           {AttribSlot::Diffuse, AttribType::Float1, 24}}, 32);
    VertexInputs inputs;
    std::string reason;
    REQUIRE_MESSAGE(nv2a_vertex_inputs(*shader, layout, inputs, reason), reason);
    CHECK(inputs.stream_count() == 1);
    CHECK(inputs.inputs[1] == VertexInput{3, 0, InputFormat::F32, 2, 16});
    CHECK(inputs.inputs[2] == VertexInput{15, 0, InputFormat::F32, 1, 24});
}

TEST_CASE("an NV2A layout that disagrees with its program is refused") {
    const auto shader = snapshot_reading_0_3_15(0x0009);
    VertexInputs inputs;
    std::string reason;
    // Three attributes for two declared registers.
    CHECK_FALSE(nv2a_vertex_inputs(*shader, layout_of({{AttribSlot::Position, AttribType::Float4, 0},
                                                       {AttribSlot::Normal, AttribType::Float4, 16},
                                                       {AttribSlot::Diffuse, AttribType::Float4, 32}}, 48),
                                   inputs, reason));
    CHECK(reason.find("layout") != std::string::npos);
    // An attribute that runs past the stride.
    CHECK_FALSE(nv2a_vertex_inputs(*shader, layout_of({{AttribSlot::Position, AttribType::Float4, 0},
                                                       {AttribSlot::Normal, AttribType::Float4, 16}}, 24),
                                   inputs, reason));
    // A layout whose slots are not the compact 0, 1, ...
    CHECK_FALSE(nv2a_vertex_inputs(*shader, layout_of({{AttribSlot::Position, AttribType::Float4, 0},
                                                       {AttribSlot::Diffuse, AttribType::Float4, 16}}, 32),
                                   inputs, reason));
    // No stride.
    CHECK_FALSE(nv2a_vertex_inputs(*shader, layout_of({{AttribSlot::Position, AttribType::Float4, 0},
                                                       {AttribSlot::Normal, AttribType::Float4, 16}}, 0),
                                   inputs, reason));
}

TEST_CASE("fixed-function inputs are exactly fixed_vertex_attributes_read in ascending slot order") {
    FixedVertexKey key;   // FixedFunction, unlit, UV0 and UV1, no matrices, plain float colours
    const VertexLayout layout = layout_of({{AttribSlot::Position, AttribType::Float3, 0},
                                           {AttribSlot::Diffuse, AttribType::UByte4Norm, 12},
                                           {AttribSlot::Tex0, AttribType::Float2, 16}}, 24);
    VertexInputs inputs;
    std::string reason;
    REQUIRE_MESSAGE(fixed_vertex_inputs(key, layout, inputs, reason), reason);
    CHECK(inputs.kind == InputKind::Fixed);
    CHECK(inputs.stride == 24);

    uint32_t bound = 0;
    uint8_t previous = 0;
    for (size_t i = 0; i < inputs.inputs.size(); ++i) {
        if (i) CHECK(inputs.inputs[i].id > previous);
        previous = inputs.inputs[i].id;
        bound |= 1u << inputs.inputs[i].id;
    }
    CHECK(bound == fixed_vertex_attributes_read(key));

    const auto find = [&](AttribSlot slot) -> const VertexInput& {
        for (const VertexInput& input : inputs.inputs)
            if (input.id == uint8_t(slot)) return input;
        FAIL("slot not bound");
        return inputs.inputs.front();
    };
    CHECK(find(AttribSlot::Position) == VertexInput{uint8_t(AttribSlot::Position), 0, InputFormat::F32, 3, 0});
    CHECK(find(AttribSlot::Diffuse) == VertexInput{uint8_t(AttribSlot::Diffuse), 0, InputFormat::U8N, 4, 12});
    CHECK(find(AttribSlot::Tex0) == VertexInput{uint8_t(AttribSlot::Tex0), 0, InputFormat::F32, 2, 16});
    // Absent slots the program reads come from the defaults, one float4 record per slot.
    CHECK(find(AttribSlot::Specular) ==
          VertexInput{uint8_t(AttribSlot::Specular), 1, InputFormat::F32, 4, kFixedDefaultsOffset + 16 * 3});
    CHECK(find(AttribSlot::Tex2) ==
          VertexInput{uint8_t(AttribSlot::Tex2), 1, InputFormat::F32, 4, kFixedDefaultsOffset + 16 * 6});
    CHECK(find(AttribSlot::Tex3).stream == 1);
    CHECK(inputs.stream_count() == 2);
}

TEST_CASE("a fixed-function attribute the program does not read is not bound") {
    FixedVertexKey key;
    key.lighting = true;   // lit: the program computes the colours and reads no diffuse or specular attribute
    const VertexLayout layout = layout_of({{AttribSlot::Position, AttribType::Float3, 0},
                                           {AttribSlot::Normal, AttribType::Float3, 12},
                                           {AttribSlot::Diffuse, AttribType::UByte4Norm, 24},
                                           {AttribSlot::Tex0, AttribType::Float2, 28}}, 36);
    VertexInputs inputs;
    std::string reason;
    REQUIRE_MESSAGE(fixed_vertex_inputs(key, layout, inputs, reason), reason);
    for (const VertexInput& input : inputs.inputs) CHECK(input.id != uint8_t(AttribSlot::Diffuse));
    uint32_t bound = 0;
    for (const VertexInput& input : inputs.inputs) bound |= 1u << input.id;
    CHECK(bound == fixed_vertex_attributes_read(key));
}

TEST_CASE("a point size input is a single float, from the layout or the default 1") {
    FixedVertexKey key;
    key.points = true;
    key.point_size_input = true;
    const VertexLayout with = layout_of({{AttribSlot::Position, AttribType::Float3, 0},
                                         {AttribSlot::PointSize, AttribType::Float1, 12}}, 16);
    VertexInputs inputs;
    std::string reason;
    REQUIRE_MESSAGE(fixed_vertex_inputs(key, with, inputs, reason), reason);
    const VertexInput& size = inputs.inputs.back();
    CHECK(size == VertexInput{uint8_t(AttribSlot::PointSize), 0, InputFormat::F32, 1, 12});

    // A point size that is not a Float1 is refused.
    const VertexLayout wrong = layout_of({{AttribSlot::Position, AttribType::Float3, 0},
                                          {AttribSlot::PointSize, AttribType::Float2, 12}}, 20);
    CHECK_FALSE(fixed_vertex_inputs(key, wrong, inputs, reason));
}

TEST_CASE("fixed-function layouts that cannot be bound are refused") {
    FixedVertexKey key;
    VertexInputs inputs;
    std::string reason;
    // A slot twice, an attribute past the stride, no stride.
    CHECK_FALSE(fixed_vertex_inputs(key, layout_of({{AttribSlot::Position, AttribType::Float3, 0},
                                                    {AttribSlot::Position, AttribType::Float3, 12}}, 24),
                                    inputs, reason));
    CHECK_FALSE(fixed_vertex_inputs(key, layout_of({{AttribSlot::Position, AttribType::Float4, 4}}, 16),
                                    inputs, reason));
    CHECK_FALSE(fixed_vertex_inputs(key, layout_of({{AttribSlot::Position, AttribType::Float3, 0}}, 0),
                                    inputs, reason));
}

TEST_CASE("the constant block holds the defaults of spec M17-D9a and the white texel") {
    std::vector<uint8_t> block(kConstantBlockBytes, 0xCD);
    write_constant_block(block.data());
    const auto float4_at = [&](uint32_t offset) {
        std::array<float, 4> value{};
        std::memcpy(value.data(), block.data() + offset, sizeof value);
        return value;
    };
    CHECK(float4_at(kZeroInputOffset) == std::array<float, 4>{0, 0, 0, 0});
    const auto slot = [&](AttribSlot s) { return float4_at(kFixedDefaultsOffset + 16 * uint32_t(s)); };
    CHECK(slot(AttribSlot::Position) == std::array<float, 4>{0, 0, 0, 1});
    CHECK(slot(AttribSlot::Normal) == std::array<float, 4>{0, 0, 0, 0});
    CHECK(slot(AttribSlot::Diffuse) == std::array<float, 4>{1, 1, 1, 1});
    CHECK(slot(AttribSlot::Specular) == std::array<float, 4>{0, 0, 0, 0});
    for (AttribSlot uv : {AttribSlot::Tex0, AttribSlot::Tex1, AttribSlot::Tex2, AttribSlot::Tex3})
        CHECK(slot(uv) == std::array<float, 4>{0, 0, 0, 1});
    CHECK(slot(AttribSlot::PointSize)[0] == 1.0f);
    for (unsigned i = 0; i < 4; ++i) CHECK(block[kWhiteTexelOffset + i] == 0xFF);
    // The regions do not overlap and the whole layout fits.
    CHECK(kFixedDefaultsOffset >= kZeroInputOffset + 16);
    CHECK(kWhiteTexelOffset >= kFixedDefaultsOffset + 9 * 16);
    CHECK(kWhiteTexelOffset % 16 == 0);
    CHECK(kWhiteTexelOffset + 16 <= kConstantBlockBytes);
}

TEST_CASE("the synthetic programs' layouts are the structs the present and the clears write") {
    // One definition each (M17 integration): PresentVertex in present_plan.h, ClearVertex in vertex_inputs.h. The patched
    // programs' strides and attribute offsets are those structs', so the arena's present quad and the clear triangle the
    // scenes write cannot disagree with the program that reads them.
    static_assert(sizeof(PresentVertex) == 32, "the present stream's stride");
    static_assert(kPresentVertexStride == sizeof(PresentVertex), "one present stride");
    static_assert(kClearVertexStride == sizeof(ClearVertex), "one clear stride");
    const VertexInputs present = present_vertex_inputs();
    CHECK(present.kind == InputKind::Present);
    CHECK(present.stride == sizeof(PresentVertex));
    REQUIRE(present.inputs.size() == 2);
    CHECK(present.inputs[0] == VertexInput{0, 0, InputFormat::F32, 4, uint16_t(offsetof(PresentVertex, position))});
    CHECK(present.inputs[1] == VertexInput{1, 0, InputFormat::F32, 2, uint16_t(offsetof(PresentVertex, uv))});
    CHECK(present.stream_count() == 1);
    const VertexInputs clear = clear_vertex_inputs();
    CHECK(clear.kind == InputKind::Clear);
    CHECK(clear.stride == sizeof(ClearVertex));
    REQUIRE(clear.inputs.size() == 2);
    CHECK(clear.inputs[0] == VertexInput{0, 0, InputFormat::F32, 4, uint16_t(offsetof(ClearVertex, position))});
    CHECK(clear.inputs[1] == VertexInput{1, 0, InputFormat::F32, 4, uint16_t(offsetof(ClearVertex, colour))});
    // Names: the Cg's own.
    CHECK(input_parameter_name(InputKind::Present, 0) == "position");
    CHECK(input_parameter_name(InputKind::Present, 1) == "uv");
    CHECK(input_parameter_name(InputKind::Clear, 1) == "colour");
    CHECK(input_parameter_name(InputKind::Nv2a, 15) == "nv_input_15");
    CHECK(input_parameter_name(InputKind::Fixed, uint8_t(AttribSlot::Tex2)) == "in_uv2");
}

TEST_CASE("encoded inputs differ when any binding differs") {
    const auto shader = snapshot_reading_0_3_15(0x0009);
    VertexInputs a, b;
    std::string reason;
    const VertexLayout one = layout_of({{AttribSlot::Position, AttribType::Float3, 0},
                                        {AttribSlot::Normal, AttribType::Float3, 12}}, 24);
    const VertexLayout other = layout_of({{AttribSlot::Position, AttribType::Float3, 0},
                                          {AttribSlot::Normal, AttribType::Float3, 16}}, 28);
    REQUIRE(nv2a_vertex_inputs(*shader, one, a, reason));
    REQUIRE(nv2a_vertex_inputs(*shader, one, b, reason));
    CHECK(a == b);
    CHECK(a.encode() == b.encode());
    REQUIRE(nv2a_vertex_inputs(*shader, other, b, reason));
    CHECK(a != b);
    CHECK(a.encode() != b.encode());
}

TEST_CASE("check_point_sizes refuses a bad point size before anything else happens") {
    const auto frame_with = [](Prim prim, AttribType type, float size) {
        FrameList frame;
        frame.begin_frame(1);
        frame.begin_pass(Target::Backbuffer, ClearOp{});
        float vertices[2][4] = {{0, 0, 0, size}, {1, 1, 1, size}};
        DrawCall draw;
        draw.prim = prim;
        draw.layout = layout_of({{AttribSlot::Position, AttribType::Float3, 0},
                                 {AttribSlot::PointSize, type, 12}}, 16);
        draw.vertices = frame.append(vertices, sizeof vertices);
        draw.count = 2;
        frame.draw(draw);
        frame.end_pass();
        frame.present();
        return frame;
    };
    std::string err;
    CHECK(check_point_sizes(frame_with(Prim::PointList, AttribType::Float1, 3.0f), err));
    CHECK(check_point_sizes(frame_with(Prim::PointList, AttribType::Float1, -0.0f), err));
    CHECK_FALSE(check_point_sizes(frame_with(Prim::PointList, AttribType::Float1, -1.0f), err));
    CHECK(err == "point size must be finite and nonnegative");
    CHECK_FALSE(check_point_sizes(frame_with(Prim::PointList, AttribType::Float1, INFINITY), err));
    CHECK_FALSE(check_point_sizes(frame_with(Prim::PointList, AttribType::Float1, NAN), err));
    CHECK_FALSE(check_point_sizes(frame_with(Prim::TriangleList, AttribType::Float1, 1.0f), err));
    CHECK(err == "point size requires a float point-list attribute");
    CHECK_FALSE(check_point_sizes(frame_with(Prim::PointList, AttribType::Float2, 1.0f), err));
    // A frame with no point size attribute passes.
    FrameList plain;
    CHECK(check_point_sizes(plain, err));
}
