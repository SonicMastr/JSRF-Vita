// M17 Task 6: the native GXM backend's frame walk and plan types (spec M17-D4). Portable code: no libgxm.
#include <doctest/doctest.h>
#include <rhi/rhi.h>

#include <string>
#include <utility>
#include <vector>

#include "gxm/m17/frame_walk.h"
#include "gxm/m17/plan_types.h"

namespace {
using namespace rhi;
namespace m17 = rhi::gxm::m17;

// Records each visitor call as text, so a test can compare the whole call sequence.
struct Recorder {
    std::vector<std::string> calls;
    void begin_frame(uint64_t number) { calls.push_back("frame " + std::to_string(number)); }
    void begin_pass(const m17::PassBegin& pass) {
        calls.push_back("begin_pass " + std::to_string(pass.index) + " color=" + std::to_string(pass.target.color) +
                        " depth=" + std::to_string(pass.target.depth) + " clear_depth=" +
                        std::to_string(pass.clear.depth ? 1 : 0));
    }
    void clear(const ClearOp& op) { calls.push_back(std::string("clear z=") + std::to_string(int(op.z * 10))); }
    void draw(const DrawCall& call) { calls.push_back("draw count=" + std::to_string(call.count)); }
    void end_pass() { calls.push_back("end_pass"); }
    void present() { calls.push_back("present"); }
    void create_texture(const TextureCreate& create) { calls.push_back("create " + std::to_string(create.id)); }
    void update_texture(const TextureUpdate& update) {
        calls.push_back("update " + std::to_string(update.id) + " mip " + std::to_string(update.mip));
    }
    void destroy_texture(TextureId id) { calls.push_back("destroy " + std::to_string(id)); }
};

DrawCall draw_with_count(uint32_t count) {
    DrawCall call;
    call.count = count;
    return call;
}

TextureDesc target_desc(TextureUsage usage) {
    TextureDesc desc;
    desc.width = 64;
    desc.height = 64;
    desc.usage = usage;
    return desc;
}
}  // namespace

TEST_CASE("walk_frame calls the visitor in command order with one counter per kind") {
    FrameList frame;
    frame.begin_frame(7);
    frame.create_texture(5, target_desc(TextureUsage::Sampled));
    const uint8_t texel[4] = {1, 2, 3, 4};
    frame.update_texture(5, 0, texel, sizeof texel);
    ClearOp leading;
    leading.depth = true;
    frame.begin_pass(Target::Backbuffer, leading);
    frame.draw(draw_with_count(3));
    ClearOp mid;
    mid.z = 0.5f;
    frame.clear(mid);
    frame.draw(draw_with_count(6));
    frame.end_pass();
    frame.begin_pass(Target{9, 10}, {});
    frame.draw(draw_with_count(9));
    frame.end_pass();
    frame.destroy_texture(5);
    frame.present();

    Recorder recorder;
    const m17::FrameCursor cursor = m17::walk_frame(frame, recorder);
    const std::vector<std::string> expected = {
        "frame 7",
        "create 5",
        "update 5 mip 0",
        "begin_pass 0 color=0 depth=0 clear_depth=1",
        "draw count=3",
        "clear z=5",
        "draw count=6",
        "end_pass",
        "begin_pass 1 color=9 depth=10 clear_depth=0",
        "draw count=9",
        "end_pass",
        "destroy 5",
        "present",
    };
    CHECK(recorder.calls == expected);
    CHECK(cursor.passes == 2);
    CHECK(cursor.clears == 1);
    CHECK(cursor.draws == 3);
    CHECK(cursor.creates == 1);
    CHECK(cursor.updates == 1);
    CHECK(cursor.destroys == 1);
    CHECK(cursor.commands == frame.commands().size());
    CHECK(m17::cursor_consumed_frame(frame, cursor));
}

TEST_CASE("walk_frame walks a frame that absorbed a dropped frame's resources and target passes") {
    // Plan ruling R4 and spec M8-D3: the dropped frame's texture commands and target passes move to the front of the
    // next frame, in order. The walk must see them as ordinary commands, each kind's counter continuing across them.
    FrameList dropped;
    dropped.begin_frame(1);
    dropped.create_texture(20, target_desc(TextureUsage::ColorTarget));
    dropped.begin_pass(Target{20, 0}, {});
    dropped.draw(draw_with_count(4));
    dropped.end_pass();
    dropped.begin_pass(Target::Backbuffer, {});     // a back buffer pass of the dropped frame is discarded
    dropped.draw(draw_with_count(99));
    dropped.end_pass();
    dropped.destroy_texture(21);
    dropped.present();

    FrameList frame;
    frame.begin_frame(2);
    frame.create_texture(30, target_desc(TextureUsage::Sampled));
    frame.begin_pass(Target::Backbuffer, {});
    frame.draw(draw_with_count(5));
    frame.end_pass();
    frame.present();
    frame.absorb_resources(std::move(dropped));

    Recorder recorder;
    const m17::FrameCursor cursor = m17::walk_frame(frame, recorder);
    const std::vector<std::string> expected = {
        "frame 2",
        "create 20",
        "begin_pass 0 color=20 depth=0 clear_depth=0",
        "draw count=4",
        "end_pass",
        "destroy 21",
        "create 30",
        "begin_pass 1 color=0 depth=0 clear_depth=0",
        "draw count=5",
        "end_pass",
        "present",
    };
    CHECK(recorder.calls == expected);
    CHECK(cursor.passes == 2);
    CHECK(cursor.draws == 2);
    CHECK(m17::cursor_consumed_frame(frame, cursor));
}

TEST_CASE("walk_frame handles a resource-only frame with no pass") {
    FrameList frame;
    frame.begin_frame(3);
    frame.create_texture(8, target_desc(TextureUsage::Sampled));
    const uint8_t texel[4] = {9, 9, 9, 9};
    frame.update_texture(8, 0, texel, sizeof texel);
    frame.present();

    Recorder recorder;
    const m17::FrameCursor cursor = m17::walk_frame(frame, recorder);
    const std::vector<std::string> expected = {"frame 3", "create 8", "update 8 mip 0", "present"};
    CHECK(recorder.calls == expected);
    CHECK(cursor.passes == 0);
    CHECK(cursor.draws == 0);
    CHECK(m17::cursor_consumed_frame(frame, cursor));
}

TEST_CASE("cursor_consumed_frame fails when a counter stopped short") {
    FrameList frame;
    frame.begin_frame(1);
    frame.begin_pass(Target::Backbuffer, {});
    frame.draw(draw_with_count(3));
    frame.end_pass();
    frame.present();
    m17::FrameCursor cursor;
    cursor.commands = frame.commands().size();
    cursor.passes = 1;
    cursor.draws = 0;
    CHECK_FALSE(m17::cursor_consumed_frame(frame, cursor));
}

TEST_CASE("GXM plan enums carry the SDK's numeric values (SDK gxm.h)") {
    // The Vita translation unit static_asserts each of these against the SCE_GXM_* constants. Here the values are
    // pinned so a desktop edit cannot drift from the SDK.
    CHECK(uint32_t(m17::GxmPrimitive::Triangles) == 0x00000000u);
    CHECK(uint32_t(m17::GxmPrimitive::Lines) == 0x04000000u);
    CHECK(uint32_t(m17::GxmPrimitive::Points) == 0x08000000u);
    CHECK(uint32_t(m17::GxmPrimitive::TriangleStrip) == 0x0C000000u);
    CHECK(uint32_t(m17::PolygonMode::TriangleFill) == 0x00000000u);
    CHECK(uint32_t(m17::PolygonMode::Line) == 0x00008000u);
    CHECK(uint32_t(m17::PolygonMode::Point) == 0x00018000u);
    CHECK(uint32_t(m17::CullMode::None) == 0u);
    CHECK(uint32_t(m17::CullMode::Clockwise) == 1u);
    CHECK(uint32_t(m17::CullMode::CounterClockwise) == 2u);
    CHECK(uint32_t(m17::DepthFunc::Never) == 0x00000000u);
    CHECK(uint32_t(m17::DepthFunc::LessEqual) == 0x00C00000u);
    CHECK(uint32_t(m17::DepthFunc::Always) == 0x01C00000u);
    CHECK(uint32_t(m17::StencilOp::Keep) == 0u);
    CHECK(uint32_t(m17::StencilOp::DecrementWrap) == 7u);
    CHECK(uint32_t(m17::TextureFilter::Point) == 0u);
    CHECK(uint32_t(m17::TextureFilter::Linear) == 1u);
    CHECK(uint32_t(m17::AddressMode::Repeat) == 0u);
    CHECK(uint32_t(m17::AddressMode::Mirror) == 1u);
    CHECK(uint32_t(m17::AddressMode::Clamp) == 2u);
}

TEST_CASE("make_draw_plan maps primitives to GXM primitive and polygon mode") {
    struct Row { Prim prim; m17::GxmPrimitive gxm; m17::PolygonMode mode; };
    const Row rows[] = {
        {Prim::TriangleList, m17::GxmPrimitive::Triangles, m17::PolygonMode::TriangleFill},
        {Prim::TriangleStrip, m17::GxmPrimitive::TriangleStrip, m17::PolygonMode::TriangleFill},
        {Prim::LineList, m17::GxmPrimitive::Lines, m17::PolygonMode::Line},
        {Prim::LineStrip, m17::GxmPrimitive::Lines, m17::PolygonMode::Line},   // GXM has no line strip (M17-D5)
        {Prim::PointList, m17::GxmPrimitive::Points, m17::PolygonMode::Point},
    };
    for (const Row& row : rows) {
        DrawCall call;
        call.prim = row.prim;
        const m17::DrawPlan plan = m17::make_draw_plan(call, true);
        CHECK(plan.primitive == row.gxm);
        CHECK(plan.polygon_mode == row.mode);
    }
}

TEST_CASE("make_draw_plan maps depth and cull state like the GXM raster state") {
    DrawCall call;
    call.pipeline.depth_enable = true;
    call.pipeline.depth_func = CompareFunc::Less;
    call.pipeline.depth_write = true;
    call.pipeline.cull = rhi::CullMode::Back;
    call.pipeline.front_face = FrontFace::Clockwise;
    m17::DrawPlan plan = m17::make_draw_plan(call, true);
    CHECK(plan.depth_func == m17::DepthFunc::Less);
    CHECK(plan.depth_write);
    // Culling the back faces of a clockwise-front mesh culls counter-clockwise triangles.
    CHECK(plan.cull == m17::CullMode::CounterClockwise);

    call.pipeline.cull = rhi::CullMode::Front;
    CHECK(m17::make_draw_plan(call, true).cull == m17::CullMode::Clockwise);
    call.pipeline.front_face = FrontFace::CounterClockwise;
    CHECK(m17::make_draw_plan(call, true).cull == m17::CullMode::CounterClockwise);
    call.pipeline.cull = rhi::CullMode::None;
    CHECK(m17::make_draw_plan(call, true).cull == m17::CullMode::None);

    // Without a depth attachment the depth test always passes and never writes.
    call.pipeline.depth_enable = true;
    plan = m17::make_draw_plan(call, false);
    CHECK(plan.depth_func == m17::DepthFunc::Always);
    CHECK_FALSE(plan.depth_write);

    // Depth test off: always pass and no write, whatever the draw's function says.
    call.pipeline.depth_enable = false;
    plan = m17::make_draw_plan(call, true);
    CHECK(plan.depth_func == m17::DepthFunc::Always);
    CHECK_FALSE(plan.depth_write);
}

TEST_CASE("to_gxm maps every RHI compare function, stencil op, filter and address mode") {
    const CompareFunc funcs[] = {CompareFunc::Never, CompareFunc::Less, CompareFunc::Equal, CompareFunc::LessEqual,
                                 CompareFunc::Greater, CompareFunc::NotEqual, CompareFunc::GreaterEqual,
                                 CompareFunc::Always};
    // SDK order: NEVER, LESS, EQUAL, LESS_EQUAL, GREATER, NOT_EQUAL, GREATER_EQUAL, ALWAYS, 0x00400000 apart.
    for (unsigned i = 0; i < 8; ++i) CHECK(uint32_t(m17::to_gxm(funcs[i])) == i * 0x00400000u);
    const rhi::StencilOp ops[] = {rhi::StencilOp::Keep, rhi::StencilOp::Zero, rhi::StencilOp::Replace,
                                  rhi::StencilOp::IncrementClamp, rhi::StencilOp::DecrementClamp,
                                  rhi::StencilOp::Invert, rhi::StencilOp::IncrementWrap,
                                  rhi::StencilOp::DecrementWrap};
    for (unsigned i = 0; i < 8; ++i) CHECK(uint32_t(m17::to_gxm(ops[i])) == i);
    CHECK(m17::to_gxm(Filter::Point) == m17::TextureFilter::Point);
    CHECK(m17::to_gxm(Filter::Linear) == m17::TextureFilter::Linear);
    CHECK(m17::to_gxm(rhi::AddressMode::Wrap) == m17::AddressMode::Repeat);
    CHECK(m17::to_gxm(rhi::AddressMode::Mirror) == m17::AddressMode::Mirror);
    CHECK(m17::to_gxm(rhi::AddressMode::Clamp) == m17::AddressMode::Clamp);
}
