#include <doctest/doctest.h>
#include "gxm/diagnostic_support.h"

namespace {
rhi::FrameList diagnostic_frame() {
    rhi::FrameList frame;
    frame.begin_frame(1);
    frame.begin_pass(rhi::Target::Backbuffer, {});
    const float vertices[3][8] = {{-1,-1,.5f,1,1,0,0,1}, {1,-1,.5f,1,1,0,0,1}, {0,1,.5f,1,1,0,0,1}};
    rhi::DrawCall draw;
    draw.layout = rhi::gxm::diagnostic_layout();
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.count = 3;
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    return frame;
}
}

TEST_CASE("GXM diagnostic admits full combiner varyings and alpha testing") {
    rhi::FrameList frame;
    frame.begin_frame(1); frame.begin_pass({}, {});
    float vertices[3][28]{}; // Clip position, both colors, four float4 UVs.
    rhi::DrawCall draw;
    draw.layout.stride = 112; draw.layout.count = 7;
    const rhi::AttribSlot slots[] = {rhi::AttribSlot::Position,rhi::AttribSlot::Diffuse,
        rhi::AttribSlot::Specular,rhi::AttribSlot::Tex0,rhi::AttribSlot::Tex1,
        rhi::AttribSlot::Tex2,rhi::AttribSlot::Tex3};
    for (unsigned i=0;i<7;++i) draw.layout.attributes[i] = {slots[i],rhi::AttribType::Float4,uint16_t(i*16)};
    draw.vertices = frame.append(vertices,sizeof vertices); draw.count=3;
    draw.program.combiners = true; draw.program.alpha_test = rhi::CompareFunc::Greater;
    draw.combiner.stage_count = 8;
    frame.draw(draw); frame.end_pass(); frame.present();
    CHECK_MESSAGE(rhi::gxm::diagnostic_error(frame).empty(),rhi::gxm::diagnostic_error(frame));
}

TEST_CASE("GXM full pixel admission rejects unsupported modes and malformed state") {
    rhi::FrameList frame;
    frame.begin_frame(1); frame.begin_pass({}, {});
    rhi::DrawCall draw;
    draw.layout = rhi::gxm::diagnostic_combiner_layout();
    draw.vertices = frame.allocate(3 * draw.layout.stride); draw.count = 3;
    draw.program.combiners = true;
    SUBCASE("stage overflow") { draw.combiner.stage_count = 9; }
    SUBCASE("cube mode") { draw.combiner.texture_modes[2] = 3; }
    SUBCASE("clip plane mode") { draw.combiner.texture_modes[3] = 5; }
    SUBCASE("invalid alpha comparison") { draw.program.alpha_test = rhi::CompareFunc(255); }
    SUBCASE("invalid fixed stage argument") { draw.program.stages[1].alpha_arg1 = rhi::StageArg(255); }
    frame.draw(draw); frame.end_pass(); frame.present();
    CHECK_FALSE(rhi::gxm::diagnostic_error(frame).empty());
}

TEST_CASE("GXM diagnostic admission rejects unsupported frames before submission") {
    auto frame = diagnostic_frame();
    CHECK(rhi::gxm::diagnostic_error(frame).empty());
    auto draw = frame.draws()[0];
    frame.reset();
    frame.begin_frame(2);
    SUBCASE("target textures") { frame.begin_pass({1,2}, {}); }
    SUBCASE("clear") { rhi::ClearOp clear; clear.color = true; frame.begin_pass({}, clear); }
    SUBCASE("cull") { draw.pipeline.cull = rhi::CullMode::Back; frame.begin_pass({}, {}); }
    SUBCASE("depth") { draw.pipeline.depth_enable = true; frame.begin_pass({}, {}); }
    SUBCASE("stencil") { draw.pipeline.stencil.enable = true; frame.begin_pass({}, {}); }
    SUBCASE("combiners") { draw.program.combiners = true; frame.begin_pass({}, {}); }
    SUBCASE("NV2A") { draw.program.vertex = rhi::VertexMode::Nv2a; frame.begin_pass({}, {}); }
    SUBCASE("viewport") { draw.viewport.width = 64; frame.begin_pass({}, {}); }
    SUBCASE("layout") { draw.layout.attributes[1].offset = 12; frame.begin_pass({}, {}); }
    SUBCASE("texture commands") {
        frame.create_texture(1, {rhi::TextureFormat::RGBA8, 2, 2, 1, rhi::TextureUsage::ColorTarget});
        frame.begin_pass({}, {});
    }
    const float vertices[3][8]{};
    draw.vertices = frame.append(vertices, sizeof vertices);
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    CHECK_FALSE(rhi::gxm::diagnostic_error(frame).empty());
}

TEST_CASE("GXM diagnostic admits native stage zero texture programs with explicit unsupported sampler rejection") {
    using namespace rhi;
    FrameList frame;
    frame.begin_frame(1);
    frame.create_texture(1, {TextureFormat::RGBA8, 3, 2, 1});
    const uint8_t texels[24]{};
    frame.update_texture(1, 0, texels, sizeof texels);
    frame.begin_pass({}, {});
    auto draw = diagnostic_frame().draws()[0];
    draw.layout = gxm::diagnostic_textured_layout();
    draw.vertices = frame.allocate(3 * 48);
    draw.textures[0].texture = 1;
    for (auto operation : {StageOp::Modulate, StageOp::SelectArg1, StageOp::SelectArg2, StageOp::BlendTextureAlpha}) {
        draw.program.stages[0] = {operation, StageArg::Texture, StageArg::Diffuse,
                                 operation, StageArg::Texture, StageArg::Current};
        frame.draw(draw);
    }
    frame.end_pass(); frame.present();
    CHECK(gxm::diagnostic_error(frame).empty());
    for (unsigned invalid = 0; invalid < 4; ++invalid) {
        FrameList rejected;
        rejected.begin_frame(2); rejected.begin_pass({}, {});
        draw.vertices = rejected.allocate(3 * 48);
        draw.textures[0].sampler = {};
        if (invalid == 0) draw.textures[0].sampler.u = AddressMode::Mirror;
        if (invalid == 1) draw.textures[0].sampler.min = static_cast<Filter>(99);
        if (invalid == 2) draw.textures[0].sampler.lod_bias = 1;
        if (invalid == 3) draw.program.stages[1].color_op = StageOp::SelectArg1;
        rejected.draw(draw); rejected.end_pass(); rejected.present();
        CHECK_FALSE(gxm::diagnostic_error(rejected).empty());
    }
}

TEST_CASE("GXM diagnostic admits complete blend and mask states") {
    auto source = diagnostic_frame();
    auto draw = source.draws()[0];
    rhi::FrameList frame;
    frame.begin_frame(2); frame.begin_pass({}, {});
    const float vertices[3][8]{};
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.pipeline.blend_enable = true;
    for (unsigned op = 0; op <= unsigned(rhi::BlendOp::Max); ++op) {
        draw.pipeline.blend_op = static_cast<rhi::BlendOp>(op);
        for (unsigned factor = 0; factor <= unsigned(rhi::BlendFactor::SrcAlphaSaturate); ++factor) {
            draw.pipeline.src = draw.pipeline.dst = static_cast<rhi::BlendFactor>(factor);
            draw.pipeline.color_write_mask = static_cast<uint8_t>(factor);
            frame.draw(draw);
        }
    }
    frame.end_pass(); frame.present();
    CHECK(rhi::gxm::diagnostic_error(frame).empty());
    for (unsigned invalid = 0; invalid < 4; ++invalid) {
        frame.reset(); frame.begin_frame(3); frame.begin_pass({}, {});
        draw.vertices = frame.append(vertices, sizeof vertices);
        draw.pipeline = {};
        draw.pipeline.blend_enable = true;
        if (invalid == 0) draw.pipeline.color_write_mask = 16;
        if (invalid == 1) draw.pipeline.src = static_cast<rhi::BlendFactor>(255);
        if (invalid == 2) draw.pipeline.dst = static_cast<rhi::BlendFactor>(255);
        if (invalid == 3) draw.pipeline.blend_op = static_cast<rhi::BlendOp>(255);
        frame.draw(draw); frame.end_pass(); frame.present();
        CHECK_FALSE(rhi::gxm::diagnostic_error(frame).empty());
    }
}

TEST_CASE("GXM diagnostic input ownership includes generated and guest indices") {
    auto frame = diagnostic_frame();
    CHECK(rhi::gxm::diagnostic_geometry_bytes(frame) == 144); // 96 vertices, 32-byte fetch guard, aligned indices.
    auto draw = frame.draws()[0];
    frame.reset();
    frame.begin_frame(2);
    frame.begin_pass({}, {});
    const float vertices[3][8]{};
    const uint16_t indices[3] = {2,0,1};
    draw.vertices = frame.append(vertices, sizeof vertices);
    draw.indices = frame.append(indices, sizeof indices);
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    CHECK(rhi::gxm::diagnostic_error(frame).empty());
    CHECK(rhi::gxm::diagnostic_geometry_bytes(frame) == 144);
}

TEST_CASE("GXM stream admission bounds each draw rather than the entire pass") {
    auto first = diagnostic_frame();
    auto draw = first.draws()[0];
    rhi::FrameList frame;
    frame.begin_frame(1); frame.begin_pass({}, {});
    draw.vertices = frame.allocate(128u << 10);
    for (unsigned i = 0; i < 24; ++i) frame.draw(draw);
    frame.end_pass(); frame.present();
    CHECK(rhi::gxm::diagnostic_error(frame).empty());
    CHECK(rhi::gxm::diagnostic_geometry_bytes(frame) > (768u << 10));
    frame.reset(); frame.begin_frame(2); frame.begin_pass({}, {});
    draw.vertices = frame.allocate(256u << 10); // No room remains for indices or fetch guard.
    frame.draw(draw); frame.end_pass(); frame.present();
    CHECK_FALSE(rhi::gxm::diagnostic_error(frame).empty());
}
