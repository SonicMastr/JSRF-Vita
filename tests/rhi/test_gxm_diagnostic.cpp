#include <doctest/doctest.h>
#include "gxm/diagnostic_support.h"
#include "gxm/raster_state.h"
#include <cstring>
#include <limits>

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

TEST_CASE("GXM admits line lists and strips with bounded expanded indices") {
    using namespace rhi;
    for (auto primitive : {Prim::LineList, Prim::LineStrip}) {
        FrameList frame; frame.begin_frame(1); frame.begin_pass({}, {});
        DrawCall draw; draw.layout = gxm::diagnostic_layout();
        draw.vertices = frame.allocate(6 * 32);
        draw.prim = primitive; draw.first = 2; draw.count = 4;
        frame.draw(draw); frame.end_pass(); frame.present();
        CHECK_MESSAGE(gxm::diagnostic_error(frame).empty(), gxm::diagnostic_error(frame));
        // 192 vertex bytes + 32 fetch guard + one aligned U16 index range.
        CHECK(gxm::diagnostic_draw_bytes(draw) == 240);
    }
    DrawCall large; large.vertices.size = 246752;
    large.prim = Prim::LineStrip; large.count = 7680;
    // Expansion needs 15,358 indices, exceeding the 256 KiB slot. Counting
    // only source vertices/indices would incorrectly admit this draw.
    CHECK(gxm::diagnostic_draw_bytes(large) == 277504);
    CHECK(gxm::diagnostic_draw_bytes(large) > gxm::kDiagnosticSlotBytes);
    FrameList oversized; oversized.begin_frame(2); oversized.begin_pass({}, {});
    large.layout = gxm::diagnostic_layout(); large.vertices = oversized.allocate(large.vertices.size);
    oversized.draw(large); oversized.end_pass(); oversized.present();
    CHECK(validate(oversized).empty());
    CHECK(gxm::diagnostic_error(oversized) == "GXM diagnostic draw exceeds a bounded geometry slot");
}

TEST_CASE("GXM streamed strip indices preserve offsets and degenerate segments") {
    using namespace rhi;
    for (bool indexed : {false, true}) {
        FrameList frame; frame.begin_frame(1); frame.begin_pass({}, {});
        DrawCall draw; draw.layout = gxm::diagnostic_layout();
        draw.vertices = frame.allocate(6 * 32); draw.prim = Prim::LineStrip;
        draw.first = 1; draw.count = 4;
        if (indexed) {
            const uint16_t source[] = {5,4,2,2,0,5};
            const auto range = frame.allocate(sizeof source + 1);
            draw.indices = {range.offset + 1, sizeof source};
            std::memcpy(frame.arena_bytes(draw.indices), source, sizeof source);
        }
        frame.draw(draw); frame.end_pass(); frame.present();
        REQUIRE(gxm::diagnostic_error(frame).empty());
        uint16_t output[8] = {99,99,99,99,99,99,99,99};
        gxm::diagnostic_write_indices(frame, draw, output + 1);
        const uint16_t generated[] = {1,2,2,3,3,4};
        const uint16_t supplied[] = {4,2,2,2,2,0};
        CHECK(gxm::diagnostic_index_count(draw) == 6);
        for (unsigned i = 0; i < 6; ++i) CHECK(output[i + 1] == (indexed ? supplied[i] : generated[i]));
        CHECK(output[0] == 99); CHECK(output[7] == 99);
        draw.prim = Prim::LineList;
        gxm::diagnostic_write_indices(frame, draw, output + 1);
        const uint16_t supplied_list[] = {4,2,2,0};
        for (unsigned i = 0; i < 4; ++i) CHECK(output[i + 1] == (indexed ? supplied_list[i] : i + 1));
        CHECK(gxm::diagnostic_index_count(draw) == 4);
    }
    DrawCall overflow; overflow.prim = Prim::LineStrip; overflow.count = UINT32_MAX;
    CHECK(gxm::diagnostic_index_count(overflow) == uint64_t(8589934588ULL));
    CHECK(gxm::diagnostic_draw_bytes(overflow) >= gxm::kDiagnosticSlotBytes);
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
    SUBCASE("target textures") { frame.begin_pass({0,2}, {}); }
    SUBCASE("cull") { draw.pipeline.cull = rhi::CullMode(255); frame.begin_pass({}, {}); }
    SUBCASE("depth") { draw.pipeline.depth_func = rhi::CompareFunc(255); frame.begin_pass({}, {}); }
    SUBCASE("stencil") { draw.pipeline.stencil.pass = rhi::StencilOp(255); frame.begin_pass({}, {}); }
    SUBCASE("combiners") { draw.program.combiners = true; frame.begin_pass({}, {}); }
    SUBCASE("NV2A") { draw.program.vertex = rhi::VertexMode::Nv2a; frame.begin_pass({}, {}); }
    SUBCASE("viewport") { draw.viewport.width = -64; frame.begin_pass({}, {}); }
    SUBCASE("layout") { draw.layout.attributes[1].offset = 12; frame.begin_pass({}, {}); }
    SUBCASE("texture commands") {
        frame.create_texture(1, {rhi::TextureFormat::RGBA8, 2, 2, 1, rhi::TextureUsage::DepthTarget});
        frame.begin_pass({}, {});
    }
    const float vertices[3][8]{};
    draw.vertices = frame.append(vertices, sizeof vertices);
    frame.draw(draw);
    frame.end_pass();
    frame.present();
    CHECK_FALSE(rhi::gxm::diagnostic_error(frame).empty());
}
TEST_CASE("GXM admits ordered clears and complete back-buffer raster state") {
    auto frame = diagnostic_frame();
    const auto recorded = frame.draws()[0];
    frame.reset(); frame.begin_frame(2);
    rhi::ClearOp clear; clear.color = clear.depth = clear.stencil = true;
    frame.begin_pass({}, clear);
    auto draw = recorded;
    draw.vertices = frame.allocate(3 * 32);
    draw.pipeline.depth_enable = draw.pipeline.stencil.enable = true;
    draw.pipeline.stencil.pass = rhi::StencilOp::IncrementWrap;
    draw.pipeline.cull = rhi::CullMode::Back;
    draw.viewport = {32, 24, 320, 240, .2f, .8f};
    frame.draw(draw); frame.clear(clear); frame.draw(draw);
    frame.end_pass(); frame.present();
    CHECK_MESSAGE(rhi::gxm::diagnostic_error(frame).empty(), rhi::gxm::diagnostic_error(frame));
}

TEST_CASE("GXM admits target passes followed by direct back-buffer sampling") {
    rhi::FrameList frame; frame.begin_frame(1);
    frame.create_texture(1, {rhi::TextureFormat::RGBA8, 17, 13, 1, rhi::TextureUsage::ColorTarget});
    frame.create_texture(2, {rhi::TextureFormat::D24S8, 17, 13, 1, rhi::TextureUsage::DepthTarget});
    rhi::ClearOp clear; clear.color = clear.depth = clear.stencil = true;
    frame.begin_pass({1,2}, clear);
    auto draw = diagnostic_frame().draws()[0];
    draw.vertices = frame.allocate(3 * 32); draw.viewport = {0,0,17,13,0,1};
    draw.pipeline.depth_enable = true; frame.draw(draw); frame.end_pass();
    frame.begin_pass({}, clear);
    draw.layout = rhi::gxm::diagnostic_textured_layout();
    draw.vertices = frame.allocate(3 * 48); draw.viewport = {};
    draw.textures[0].texture = 1;
    draw.program.stages[0].color_op = rhi::StageOp::SelectArg1;
    draw.program.stages[0].color_arg1 = rhi::StageArg::Texture;
    frame.draw(draw); frame.end_pass(); frame.present();
    CHECK_MESSAGE(rhi::gxm::diagnostic_error(frame).empty(), rhi::gxm::diagnostic_error(frame));
}
TEST_CASE("GXM clear and viewport admission rejects nonfinite values before submission") {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    rhi::ClearOp clear; clear.z = nan; clear.rgba[0] = nan;
    CHECK(rhi::gxm::valid_clear(clear)); // Unused fields do not create commands.
    clear.depth = true; CHECK_FALSE(rhi::gxm::valid_clear(clear));
    clear.z = .5f; CHECK(rhi::gxm::valid_clear(clear));
    clear.color = true; CHECK_FALSE(rhi::gxm::valid_clear(clear));
    rhi::Viewport viewport;
    CHECK(rhi::gxm::valid_viewport(viewport));
    viewport.max_z = nan; CHECK_FALSE(rhi::gxm::valid_viewport(viewport));
    viewport.max_z = .5f; viewport.min_z = .75f;
    CHECK_FALSE(rhi::gxm::valid_viewport(viewport));
    rhi::PipelineState pipeline;
    pipeline.depth_write = true; pipeline.depth_func = rhi::CompareFunc::Never;
    const auto disabled = rhi::gxm::raster_state(pipeline);
    CHECK_FALSE(disabled.depth_write);
    CHECK(disabled.depth == rhi::CompareFunc::Always);
}

TEST_CASE("GXM target bounds use planned persistent dimensions before GPU submission") {
    rhi::gxm::TextureHeap heap; rhi::gxm::TexturePlan plan; std::string err;
    rhi::FrameList create; create.begin_frame(1);
    create.create_texture(1, {rhi::TextureFormat::RGBA8, 17, 13, 1, rhi::TextureUsage::ColorTarget});
    create.begin_pass({1,0}, {}); create.end_pass(); create.present();
    REQUIRE(heap.prepare(create,1,0,plan,err));
    rhi::FrameList frame; frame.begin_frame(2); frame.begin_pass({1,0}, {});
    auto exact = diagnostic_frame().draws()[0];
    exact.vertices = frame.allocate(3 * 32); exact.viewport = {0,0,17,13,0,1};
    frame.draw(exact); frame.end_pass(); frame.present();
    REQUIRE(heap.prepare(frame,2,1,plan,err));
    CHECK(rhi::gxm::diagnostic_target_error(frame,plan).empty());
    rhi::FrameList oversized; oversized.begin_frame(3); oversized.begin_pass({1,0}, {});
    auto draw = diagnostic_frame().draws()[0];
    draw.vertices = oversized.allocate(3 * 32); draw.viewport = {0,0,18,13,0,1};
    oversized.draw(draw); oversized.end_pass(); oversized.present();
    REQUIRE(heap.prepare(oversized,3,2,plan,err));
    CHECK_FALSE(rhi::gxm::diagnostic_target_error(oversized,plan).empty());
}

TEST_CASE("GXM per-pass depth work and absent attachments cannot inherit another target state") {
    rhi::FrameList frame; frame.begin_frame(1);
    rhi::ClearOp color; color.color = true;
    frame.begin_pass({},color); frame.end_pass();
    rhi::ClearOp depth; depth.depth = true;
    frame.begin_pass({},depth); frame.end_pass(); frame.present();
    const auto work = rhi::gxm::depth_stencil_work_by_pass(frame);
    REQUIRE(work.size() == 2); CHECK_FALSE(work[0]); CHECK(work[1]);
    CHECK_FALSE(rhi::gxm::needs_depth_history(frame,true,0));
    CHECK(rhi::gxm::needs_depth_history(frame,true,1));
    rhi::PipelineState pipeline; pipeline.depth_enable = true;
    pipeline.depth_func = rhi::CompareFunc::Never; pipeline.stencil.enable = true;
    pipeline.stencil.func = rhi::CompareFunc::Never;
    const auto missing = rhi::gxm::raster_state(pipeline,false);
    CHECK(missing.depth == rhi::CompareFunc::Always); CHECK_FALSE(missing.depth_write);
    CHECK_FALSE(missing.stencil.enable);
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
        if (invalid == 0) draw.textures[0].sampler.u = static_cast<AddressMode>(99);
        if (invalid == 1) draw.textures[0].sampler.min = static_cast<Filter>(99);
        if (invalid == 2) draw.textures[0].sampler.lod_bias = std::numeric_limits<float>::infinity();
        if (invalid == 3) draw.program.stages[1].color_op = StageOp::SelectArg1;
        rejected.draw(draw); rejected.end_pass(); rejected.present();
        CHECK_FALSE(gxm::diagnostic_error(rejected).empty());
    }
}

TEST_CASE("GXM discards depth history only when both planes clear before any draw") {
    for (unsigned planes = 0; planes < 4; ++planes) {
        rhi::FrameList frame; frame.begin_frame(1);
        rhi::ClearOp clear; clear.depth = (planes & 1) != 0; clear.stencil = (planes & 2) != 0;
        frame.begin_pass({}, clear);
        auto draw = diagnostic_frame().draws()[0];
        draw.vertices = frame.allocate(3 * 32);
        draw.pipeline.depth_enable = draw.pipeline.stencil.enable = true;
        frame.draw(draw);
        // A later full clear cannot discard history observed by this draw.
        clear.depth = clear.stencil = true; frame.clear(clear);
        frame.end_pass(); frame.present();
        CHECK_FALSE(rhi::gxm::needs_depth_history(frame, false));
        CHECK(rhi::gxm::needs_depth_history(frame, true) == (planes != 3));
    }
    auto color_only = diagnostic_frame();
    CHECK_FALSE(rhi::gxm::needs_depth_history(color_only, true));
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
