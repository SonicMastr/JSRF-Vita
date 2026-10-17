#include <doctest/doctest.h>

#include "gxm/m17/pass_plan.h"

// M17-D4a: passes, clears, depth and stencil. The test names are the plan's (task 10).
namespace m17 = rhi::gxm::m17;

namespace {

rhi::ClearOp clear_op(bool color, bool depth, bool stencil, float z = 1.0f, uint8_t s = 0) {
    rhi::ClearOp op;
    op.color = color;
    op.depth = depth;
    op.stencil = stencil;
    op.z = z;
    op.s = s;
    return op;
}

rhi::DrawCall draw_call(bool depth_test, bool stencil_test = false) {
    rhi::DrawCall call;
    call.pipeline.depth_enable = depth_test;
    call.pipeline.stencil.enable = stencil_test;
    call.count = 3;
    return call;
}

// A frame is recorded the way xd3d8 does: BeginFrame, passes with clears and draws, Present.
struct FrameBuilder {
    rhi::FrameList frame;
    explicit FrameBuilder(uint64_t number = 1) { frame.begin_frame(number); }
    void color_target(rhi::TextureId id, uint32_t w, uint32_t h) {
        frame.create_texture(id, rhi::TextureDesc{rhi::TextureFormat::RGBA8, w, h, 1, rhi::TextureUsage::ColorTarget});
    }
    void depth_target(rhi::TextureId id, uint32_t w, uint32_t h) {
        frame.create_texture(id, rhi::TextureDesc{rhi::TextureFormat::D24S8, w, h, 1, rhi::TextureUsage::DepthTarget});
    }
    void pass(rhi::Target target, const rhi::ClearOp& begin, std::initializer_list<rhi::DrawCall> draws = {}) {
        frame.begin_pass(target, begin);
        for (const auto& call : draws) frame.draw(call);
        frame.end_pass();
    }
    rhi::FrameList& done() {
        frame.present();
        return frame;
    }
};

const rhi::Target kBack = rhi::Target::Backbuffer;

// Frame 1 of most tests: a back buffer pass that clears everything and draws with the depth test, so it stores.
void prime_backbuffer(m17::SurfaceHistory& history) {
    FrameBuilder b(1);
    b.pass(kBack, clear_op(true, true, true), {draw_call(true)});
    m17::plan_passes(b.done(), history);
}

}  // namespace

TEST_CASE("gxm pass plan: to_byte rounds half up and clamps") {
    CHECK(m17::to_byte(0.0f) == 0);
    CHECK(m17::to_byte(1.0f) == 255);
    CHECK(m17::to_byte(0.5f) == 128);          // 127.5 + 0.5
    CHECK(m17::to_byte(1.0f / 255.0f) == 1);
    CHECK(m17::to_byte(-1.0f) == 0);
    CHECK(m17::to_byte(1.5f) == 255);
}

TEST_CASE("gxm pass plan: first-use colour clears to opaque black, depth 1, stencil 0") {
    m17::SurfaceHistory history;
    FrameBuilder b;
    b.pass(kBack, clear_op(false, false, false), {draw_call(true)});
    const auto plans = m17::plan_passes(b.done(), history);

    REQUIRE(plans.size() == 1);
    const m17::PassPlan& plan = plans[0];
    CHECK(plan.surface == m17::SurfaceKey{});
    CHECK(plan.color_first_use_black);
    REQUIRE(plan.clear_draws.size() == 1);   // colour only: depth and stencil are the background
    const m17::ClearDraw& clear = plan.clear_draws[0];
    CHECK(clear.clear_command == -1);
    CHECK(clear.color);
    CHECK_FALSE(clear.depth);
    CHECK_FALSE(clear.stencil);
    CHECK(clear.rgba[0] == 0);
    CHECK(clear.rgba[1] == 0);
    CHECK(clear.rgba[2] == 0);
    CHECK(clear.rgba[3] == 255);
    REQUIRE(plan.background_depth);
    CHECK(*plan.background_depth == 1.0f);
    REQUIRE(plan.background_stencil);
    CHECK(*plan.background_stencil == 0);
    CHECK_FALSE(plan.load_depth_stencil);

    // The second pass finds both attachments written: nothing is cleared, and nothing is first use.
    FrameBuilder second(2);
    second.pass(kBack, clear_op(false, false, false), {draw_call(false)});
    const auto next = m17::plan_passes(second.done(), history);
    REQUIRE(next.size() == 1);
    CHECK_FALSE(next[0].color_first_use_black);
    CHECK(next[0].clear_draws.empty());
    CHECK_FALSE(next[0].background_depth);
}

TEST_CASE("gxm pass plan: colour clear stores to_byte(rgba)") {
    m17::SurfaceHistory history;
    prime_backbuffer(history);

    FrameBuilder b(2);
    rhi::ClearOp begin = clear_op(true, false, false);
    begin.rgba[0] = 0.5f;
    begin.rgba[1] = 1.0f / 3.0f;
    begin.rgba[2] = 1.5f;     // out of range: clamps
    begin.rgba[3] = 0.0f;
    b.pass(kBack, begin, {draw_call(false)});
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 1);
    REQUIRE(plans[0].clear_draws.size() == 1);
    const m17::ClearDraw& clear = plans[0].clear_draws[0];
    CHECK(clear.color);
    CHECK(clear.rgba[0] == 128);
    CHECK(clear.rgba[1] == 85);
    CHECK(clear.rgba[2] == 255);
    CHECK(clear.rgba[3] == 0);
    CHECK_FALSE(plans[0].color_first_use_black);   // the pass cleared colour itself
}

TEST_CASE("gxm pass plan: leading clear of both planes becomes background, no load") {
    m17::SurfaceHistory history;
    prime_backbuffer(history);   // stores the back buffer's depth and stencil

    FrameBuilder b(2);
    b.pass(kBack, clear_op(true, true, true, 0.25f, 7), {draw_call(true)});
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 1);
    const m17::PassPlan& plan = plans[0];
    CHECK_FALSE(plan.load_depth_stencil);
    REQUIRE(plan.background_depth);
    CHECK(*plan.background_depth == 0.25f);
    REQUIRE(plan.background_stencil);
    CHECK(*plan.background_stencil == 7);
    REQUIRE(plan.clear_draws.size() == 1);   // the colour clear stays geometry; depth and stencil are the background
    CHECK(plan.clear_draws[0].color);
    CHECK_FALSE(plan.clear_draws[0].depth);
    CHECK_FALSE(plan.clear_draws[0].stencil);
    CHECK(plan.store_depth_stencil);   // the last scene stores, so the next frame can load
}

TEST_CASE("gxm pass plan: depth-only leading clear with stored stencil must load") {
    m17::SurfaceHistory history;
    prime_backbuffer(history);

    FrameBuilder b(2);
    b.pass(kBack, clear_op(false, true, false, 0.5f), {draw_call(true, true)});
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 1);
    const m17::PassPlan& plan = plans[0];
    CHECK(plan.load_depth_stencil);          // the stencil plane must survive the depth clear
    CHECK_FALSE(plan.background_depth);
    CHECK_FALSE(plan.background_stencil);
    REQUIRE(plan.clear_draws.size() == 1);   // a clear of one plane is drawn in command order
    CHECK(plan.clear_draws[0].depth);
    CHECK_FALSE(plan.clear_draws[0].stencil);
    CHECK_FALSE(plan.clear_draws[0].color);
    CHECK(plan.clear_draws[0].z == 0.5f);
}

TEST_CASE("gxm pass plan: stencil-only leading clear with stored depth must load") {
    m17::SurfaceHistory history;
    prime_backbuffer(history);

    FrameBuilder b(2);
    b.pass(kBack, clear_op(false, false, true, 1.0f, 9), {draw_call(true, true)});
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 1);
    const m17::PassPlan& plan = plans[0];
    CHECK(plan.load_depth_stencil);
    REQUIRE(plan.clear_draws.size() == 1);
    CHECK(plan.clear_draws[0].stencil);
    CHECK_FALSE(plan.clear_draws[0].depth);
    CHECK(plan.clear_draws[0].stencil_ref == 9);
}

TEST_CASE("gxm pass plan: a depth and a stencil clear before the first draw are one leading clear") {
    m17::SurfaceHistory history;
    prime_backbuffer(history);

    FrameBuilder b(2);
    b.frame.begin_pass(kBack, clear_op(false, true, false, 0.75f));
    b.frame.clear(clear_op(false, false, true, 1.0f, 4));   // still before any draw
    b.frame.draw(draw_call(true, true));
    b.frame.end_pass();
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 1);
    CHECK_FALSE(plans[0].load_depth_stencil);
    REQUIRE(plans[0].background_depth);
    CHECK(*plans[0].background_depth == 0.75f);
    REQUIRE(plans[0].background_stencil);
    CHECK(*plans[0].background_stencil == 4);
    CHECK(plans[0].clear_draws.empty());
}

TEST_CASE("gxm pass plan: pass with no clear whose draws use only stencil loads and the earlier scene stores") {
    m17::SurfaceHistory history;
    FrameBuilder b;
    b.pass(kBack, clear_op(true, true, true), {draw_call(true)});          // scene 1 writes depth
    b.pass(kBack, clear_op(false, false, false), {draw_call(false, true)});  // scene 2: stencil only, no clear
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 2);
    CHECK(plans[0].depth_work);
    CHECK(plans[1].depth_work);
    CHECK(plans[0].store_depth_stencil);   // scene 2 needs its depth and stencil
    CHECK(plans[1].load_depth_stencil);
    CHECK(plans[1].store_depth_stencil);   // and it is the last scene
    CHECK_FALSE(plans[0].load_depth_stencil);   // nothing was stored before the frame
}

TEST_CASE("gxm pass plan: last scene of each written surface stores") {
    m17::SurfaceHistory history;
    FrameBuilder b;
    b.color_target(1, 256, 256);
    b.depth_target(2, 256, 256);
    // Back buffer: two scenes that each clear both planes first. Only the second stores.
    b.pass(kBack, clear_op(true, true, true), {draw_call(true)});
    b.pass(rhi::Target{1, 2}, clear_op(true, true, true), {draw_call(true)});
    b.pass(kBack, clear_op(false, true, true), {draw_call(true)});
    // A scene with no depth work does not store: it would overwrite the surface with its background.
    b.pass(kBack, clear_op(false, false, false), {draw_call(false)});
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 4);
    CHECK_FALSE(plans[0].store_depth_stencil);   // the pass after it on the surface clears both planes
    CHECK(plans[1].store_depth_stencil);         // the only scene on its surface
    CHECK(plans[1].surface.depth == 2);
    CHECK(plans[2].store_depth_stencil);         // the last scene with depth work on the back buffer
    CHECK_FALSE(plans[3].store_depth_stencil);
    CHECK_FALSE(plans[3].depth_work);
    CHECK_FALSE(plans[3].load_depth_stencil);
    CHECK(history.depth_stored(plans[1].surface));
    CHECK(history.depth_stored(plans[2].surface));
}

TEST_CASE("gxm pass plan: no frame loads depth that was not stored") {
    m17::SurfaceHistory history;
    {
        FrameBuilder b(1);
        b.pass(kBack, clear_op(true, false, false), {draw_call(false)});   // colour only: no depth work
        const auto plans = m17::plan_passes(b.done(), history);
        CHECK_FALSE(plans[0].depth_work);
        CHECK_FALSE(plans[0].store_depth_stencil);
    }
    FrameBuilder b(2);
    b.pass(kBack, clear_op(false, true, false), {draw_call(true)});   // would load if anything had been stored
    const auto plans = m17::plan_passes(b.done(), history);
    CHECK_FALSE(plans[0].load_depth_stencil);
}

TEST_CASE("gxm pass plan: depth-less target uses per-size scratch with its own first-use flag") {
    m17::SurfaceHistory history;
    FrameBuilder b;
    b.color_target(1, 256, 256);
    b.color_target(2, 256, 256);
    b.color_target(3, 256, 128);
    // Colour-only begin clears, depth test on, no depth texture anywhere.
    b.pass(rhi::Target{1, 0}, clear_op(true, false, false), {draw_call(true)});
    b.pass(rhi::Target{2, 0}, clear_op(false, false, false), {draw_call(true)});
    b.pass(rhi::Target{3, 0}, clear_op(true, false, false), {draw_call(true)});
    b.pass(rhi::Target{1, 0}, clear_op(false, false, false), {draw_call(true)});
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 4);

    for (const auto& plan : plans) {
        CHECK(plan.surface.scratch);
        CHECK(plan.surface.depth == 0);
        CHECK_FALSE(plan.load_depth_stencil);    // nothing leaks from one target to another
        CHECK_FALSE(plan.store_depth_stencil);
        CHECK(plan.depth_work);
    }
    CHECK(plans[0].surface == m17::SurfaceKey{1, 0, 256, 256, true});
    CHECK(plans[2].surface == m17::SurfaceKey{3, 0, 256, 128, true});

    // The scratch of 256x256 is first used by target 1, which sets background depth 1 and stencil 0.
    CHECK(plans[0].background_depth);
    CHECK(plans[0].background_stencil);
    // Target 2 has the same size: the scratch's flag is already set, so no first-use clear of depth. Its colour is new.
    CHECK_FALSE(plans[1].background_depth);
    CHECK(plans[1].color_first_use_black);
    // 256x128 is another scratch with its own flag.
    CHECK(plans[2].background_depth);
    // Target 1 again: its colour and the scratch are written.
    CHECK_FALSE(plans[3].background_depth);
    CHECK_FALSE(plans[3].color_first_use_black);
}

TEST_CASE("gxm pass plan: non-leading clear becomes geometry in command order with full-target viewport") {
    m17::SurfaceHistory history;
    FrameBuilder b;
    b.color_target(1, 256, 128);
    b.depth_target(2, 256, 128);
    b.frame.begin_pass(rhi::Target{1, 2}, clear_op(true, true, true, 1.0f, 0));
    b.frame.draw(draw_call(true));                                   // draw 0
    b.frame.clear(clear_op(false, true, true, 0.5f, 3));             // clear 0: both planes, but not leading
    b.frame.draw(draw_call(true));                                   // draw 1
    rhi::ClearOp colour = clear_op(true, false, false);
    colour.rgba[0] = 1.0f;
    colour.rgba[1] = 0.0f;
    colour.rgba[2] = 0.0f;
    colour.rgba[3] = 1.0f;
    b.frame.clear(colour);                                           // clear 1
    b.frame.end_pass();
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 1);
    const m17::PassPlan& plan = plans[0];
    CHECK(plan.first_draw == 0);
    CHECK(plan.draw_count == 2);
    CHECK(*plan.background_depth == 1.0f);   // the begin clear covered both planes before any draw

    REQUIRE(plan.clear_draws.size() == 3);
    // The begin clear's colour, then the two Clear commands, each in front of the draw that follows it.
    CHECK(plan.clear_draws[0].clear_command == -1);
    CHECK(plan.clear_draws[0].before_draw == 0);
    CHECK(plan.clear_draws[0].color);
    CHECK_FALSE(plan.clear_draws[0].depth);

    CHECK(plan.clear_draws[1].clear_command == 0);
    CHECK(plan.clear_draws[1].before_draw == 1);
    CHECK(plan.clear_draws[1].depth);
    CHECK(plan.clear_draws[1].stencil);   // not leading: it stays geometry for both planes
    CHECK_FALSE(plan.clear_draws[1].color);
    CHECK(plan.clear_draws[1].z == 0.5f);
    CHECK(plan.clear_draws[1].stencil_ref == 3);

    CHECK(plan.clear_draws[2].clear_command == 1);
    CHECK(plan.clear_draws[2].before_draw == 2);   // after the last draw: the pass's end
    CHECK(plan.clear_draws[2].color);
    CHECK(plan.clear_draws[2].rgba[0] == 255);
    CHECK(plan.clear_draws[2].rgba[1] == 0);

    for (const auto& clear : plan.clear_draws) {
        CHECK(clear.viewport.x == 0);
        CHECK(clear.viewport.y == 0);
        CHECK(clear.viewport.width == 256);
        CHECK(clear.viewport.height == 128);
        CHECK(clear.viewport.min_z == 0);
        CHECK(clear.viewport.max_z == 1);
        CHECK(clear.region_clip.enabled);
        CHECK(clear.region_clip.x_min == 0);
        CHECK(clear.region_clip.y_min == 0);
        CHECK(clear.region_clip.x_max == 255);
        CHECK(clear.region_clip.y_max == 127);
    }
}

TEST_CASE("gxm pass plan: destroying a texture forgets its size and history") {
    m17::SurfaceHistory history;
    FrameBuilder b;
    b.color_target(1, 64, 64);
    b.depth_target(2, 64, 64);
    b.pass(rhi::Target{1, 2}, clear_op(true, true, true), {draw_call(true)});
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 1);
    CHECK(history.known_texture(1));
    CHECK(history.depth_stored(plans[0].surface));

    FrameBuilder second(2);
    second.frame.destroy_texture(1);
    second.frame.destroy_texture(2);
    m17::plan_passes(second.done(), history);
    CHECK_FALSE(history.known_texture(1));
    CHECK_FALSE(history.known_texture(2));
    CHECK_FALSE(history.depth_stored(plans[0].surface));
}

TEST_CASE("gxm pass plan: a clear draw's raster state") {
    m17::SurfaceHistory history;
    prime_backbuffer(history);
    FrameBuilder b(2);
    b.pass(kBack, clear_op(false, true, true, 0.5f, 3), {draw_call(true)});
    // Make the clear a draw: clear after the first draw.
    b.frame.begin_pass(kBack, clear_op(false, false, false));
    b.frame.draw(draw_call(true));
    b.frame.clear(clear_op(true, true, true, 0.25f, 5));
    b.frame.draw(draw_call(true));
    b.frame.end_pass();
    const auto plans = m17::plan_passes(b.done(), history);
    REQUIRE(plans.size() == 2);
    REQUIRE(plans[1].clear_draws.size() == 1);

    const m17::BoundState color_clear = m17::clear_raster_state(plans[1].clear_draws[0]);
    CHECK(color_clear.depth.func == m17::DepthFunc::Always);
    CHECK(color_clear.depth.write);
    CHECK(color_clear.stencil.func == m17::DepthFunc::Always);
    CHECK(color_clear.stencil.pass == m17::StencilOp::Replace);
    CHECK(color_clear.stencil.ref == 5);
    CHECK(color_clear.stencil.write_mask == 0xFF);
    CHECK(color_clear.cull == m17::CullMode::None);
    CHECK(color_clear.polygon == m17::PolygonMode::TriangleFill);
    CHECK(color_clear.fragment_enabled);
    CHECK_FALSE(color_clear.blend.enabled);
    CHECK(color_clear.blend.mask == 0xF);
    CHECK(color_clear.viewport.width == 640);

    // Only depth cleared: the fragment program is disabled, stencil does nothing.
    m17::ClearDraw depth_only;
    depth_only.depth = true;
    depth_only.z = 0.5f;
    depth_only.viewport = rhi::Viewport{0, 0, 640, 480, 0, 1};
    const m17::BoundState depth_state = m17::clear_raster_state(depth_only);
    CHECK_FALSE(depth_state.fragment_enabled);
    CHECK(depth_state.depth.write);
    CHECK(depth_state.stencil == m17::StencilBound{});

    // Only colour cleared: depth is not written.
    m17::ClearDraw colour_only;
    colour_only.color = true;
    const m17::BoundState colour_state = m17::clear_raster_state(colour_only);
    CHECK(colour_state.fragment_enabled);
    CHECK_FALSE(colour_state.depth.write);
}
