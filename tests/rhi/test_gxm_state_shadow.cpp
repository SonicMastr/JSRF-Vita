#include <doctest/doctest.h>

#include "gxm/m17/state_shadow.h"

// M17-D4: the shadow of libgxm's sticky state. Each test names the rule it checks.
namespace m17 = rhi::gxm::m17;
using m17::Field;

namespace {

// A draw that binds everything once: both programs, a stream, a texture, one buffer per stage.
m17::BoundState sample_state() {
    m17::BoundState state;
    state.vertex_program = 11;
    state.fragment_program = 21;
    state.stream_base[0] = 0x1000;
    state.vertex_buffer[0] = 0x2000;
    state.fragment_buffer[0] = 0x3000;
    state.texture[0] = 77;
    state.texture[3] = 78;
    state.viewport = rhi::Viewport{0, 0, 640, 480, 0, 1};
    state.vertex_default_values = 5;
    return state;
}

// Emits and records a draw, the way the execution core uses the shadow.
m17::Delta draw(m17::StateShadow& shadow, const m17::BoundState& wanted) {
    const m17::Delta delta = shadow.diff(wanted);
    shadow.apply(delta);
    return delta;
}

bool has(const m17::Delta& delta, Field field) { return m17::any(delta.changed & field); }

}  // namespace

TEST_CASE("gxm state shadow: the first draw emits what it needs, an unchanged draw emits no delta") {
    m17::StateShadow shadow;
    const m17::BoundState state = sample_state();

    const m17::Delta first = draw(shadow, state);
    CHECK(has(first, Field::VertexProgram));
    CHECK(has(first, Field::FragmentProgram));
    CHECK(has(first, Field::Stream0));
    CHECK(has(first, m17::texture_field(0)));
    CHECK(has(first, m17::texture_field(3)));
    CHECK(has(first, Field::Viewport));
    CHECK(has(first, Field::VertexDefault));
    // Unused bindings (identity 0) are not emitted.
    CHECK_FALSE(has(first, Field::Stream1));
    CHECK_FALSE(has(first, m17::texture_field(1)));
    CHECK_FALSE(has(first, Field::FragmentDefault));

    const m17::Delta second = draw(shadow, state);
    CHECK(second.empty());
}

TEST_CASE("gxm state shadow: only the changed fields are emitted") {
    m17::StateShadow shadow;
    m17::BoundState state = sample_state();
    draw(shadow, state);

    state.texture[3] = 99;   // the same unit, another texture (or another sampler)
    state.stream_base[0] = 0x1400;
    const m17::Delta delta = draw(shadow, state);
    CHECK(delta.changed == (m17::texture_field(3) | Field::Stream0));
    CHECK(delta.to.texture[3] == 99);
    CHECK(delta.to.stream_base[0] == 0x1400);

    // A draw that does not use unit 3 leaves it bound and does not emit it.
    state.texture[3] = m17::kUnused;
    CHECK(draw(shadow, state).empty());
    CHECK(shadow.state().texture[3] == 99);
}

TEST_CASE("gxm state shadow: a primitive change sets polygon mode LINE, POINT or FILL") {
    CHECK(m17::polygon_mode_for(rhi::Prim::TriangleList) == m17::PolygonMode::TriangleFill);
    CHECK(m17::polygon_mode_for(rhi::Prim::TriangleStrip) == m17::PolygonMode::TriangleFill);
    CHECK(m17::polygon_mode_for(rhi::Prim::LineList) == m17::PolygonMode::Line);
    CHECK(m17::polygon_mode_for(rhi::Prim::LineStrip) == m17::PolygonMode::Line);
    CHECK(m17::polygon_mode_for(rhi::Prim::PointList) == m17::PolygonMode::Point);

    m17::StateShadow shadow;
    rhi::DrawCall call;
    m17::BoundState state = sample_state();
    const auto run = [&](rhi::Prim prim) {
        call.prim = prim;
        m17::set_raster_fields(state, call, call.viewport);
        return draw(shadow, state);
    };

    CHECK(has(run(rhi::Prim::TriangleList), Field::PolygonMode));   // first use
    CHECK(run(rhi::Prim::TriangleStrip).empty());                   // FILL to FILL
    const m17::Delta to_line = run(rhi::Prim::LineStrip);
    CHECK(to_line.changed == Field::PolygonMode);
    CHECK(to_line.to.polygon == m17::PolygonMode::Line);
    CHECK(run(rhi::Prim::LineList).empty());                        // LINE to LINE
    const m17::Delta to_point = run(rhi::Prim::PointList);
    CHECK(to_point.changed == Field::PolygonMode);
    CHECK(to_point.to.polygon == m17::PolygonMode::Point);
    const m17::Delta to_fill = run(rhi::Prim::TriangleList);
    CHECK(to_fill.changed == Field::PolygonMode);
    CHECK(to_fill.to.polygon == m17::PolygonMode::TriangleFill);
}

TEST_CASE("gxm state shadow: a scene begin forgets viewport, region clip and default reservation, not programs or textures") {
    m17::StateShadow shadow;
    m17::BoundState state = sample_state();
    state.region_clip = m17::RegionClip{true, 0, 0, 639, 479};
    draw(shadow, state);
    REQUIRE(draw(shadow, state).empty());

    shadow.scene_began();
    const m17::Delta delta = shadow.diff(state);
    CHECK(delta.changed == (Field::Viewport | Field::RegionClip | Field::VertexDefault));
    CHECK_FALSE(has(delta, Field::VertexProgram));
    CHECK_FALSE(has(delta, Field::FragmentProgram));
    CHECK_FALSE(has(delta, m17::texture_field(0)));
    CHECK_FALSE(has(delta, Field::Stream0));
    CHECK_FALSE(has(delta, Field::Cull));
    CHECK_FALSE(has(delta, Field::PolygonMode));
    shadow.apply(delta);
    CHECK(draw(shadow, state).empty());
}

TEST_CASE("gxm state shadow: default buffer values are written again only when they change or a program is set") {
    m17::StateShadow shadow;
    m17::BoundState state = sample_state();
    draw(shadow, state);

    state.vertex_default_values = 6;   // new values: write them again
    CHECK(draw(shadow, state).changed == Field::VertexDefault);

    state.vertex_default_values = 6;
    CHECK(draw(shadow, state).empty());

    // Another program drops the reservation, so the same values are reserved and written again.
    state.vertex_program = 12;
    CHECK(draw(shadow, state).changed == (Field::VertexProgram | Field::VertexDefault));

    // A draw whose new program has no default values reserves nothing, but the shadow forgets the old reservation.
    state.vertex_program = 13;
    state.vertex_default_values = 0;
    CHECK(draw(shadow, state).changed == Field::VertexProgram);
    state.vertex_default_values = 6;
    CHECK(draw(shadow, state).changed == Field::VertexDefault);

    // A fragment program drops the vertex reservation as well (conservative: the SDK does not say which stage).
    state.fragment_program = 22;
    CHECK(draw(shadow, state).changed == (Field::FragmentProgram | Field::VertexDefault));
}

TEST_CASE("gxm state shadow: a zero colour mask keeps the program and selects ZERO/ONE ADD blend") {
    rhi::DrawCall call;
    call.pipeline.blend_enable = true;
    call.pipeline.src = rhi::BlendFactor::SrcAlpha;
    call.pipeline.dst = rhi::BlendFactor::OneMinusSrcAlpha;

    const rhi::gxm::BlendKey normal = m17::effective_blend(call.pipeline);
    CHECK(normal.enabled);
    CHECK(normal.mask == 0xF);
    CHECK(normal.src == rhi::BlendFactor::SrcAlpha);

    call.pipeline.color_write_mask = 0;
    const rhi::gxm::BlendKey masked = m17::effective_blend(call.pipeline);
    CHECK(masked.enabled);
    CHECK(masked.mask == 0xF);      // never a zero mask: that would disable the fragment program
    CHECK(masked.op == rhi::BlendOp::Add);
    CHECK(masked.src == rhi::BlendFactor::Zero);
    CHECK(masked.dst == rhi::BlendFactor::One);
    CHECK(masked.alpha_src == rhi::BlendFactor::Zero);
    CHECK(masked.alpha_dst == rhi::BlendFactor::One);

    // The base program stays the same; only the patched variant changes. Binding a program drops the default buffer
    // reservation, so the vertex stage's values are written again with it.
    m17::StateShadow shadow;
    m17::BoundState state = sample_state();
    call.pipeline.color_write_mask = 0xF;
    m17::set_raster_fields(state, call, call.viewport);
    draw(shadow, state);
    call.pipeline.color_write_mask = 0;
    m17::set_raster_fields(state, call, call.viewport);
    const m17::Delta delta = draw(shadow, state);
    CHECK(delta.changed == (Field::FragmentProgram | Field::VertexDefault));
    CHECK(delta.to.fragment_program == 21);
    CHECK(delta.to.fragment_enabled);   // the fragment program still runs
    CHECK(shadow.state().fragment_enabled);
}

TEST_CASE("gxm state shadow: depth, stencil and cull come from the pipeline") {
    rhi::DrawCall call;
    call.pipeline.depth_enable = true;
    call.pipeline.depth_func = rhi::CompareFunc::Greater;
    call.pipeline.depth_write = false;
    call.pipeline.stencil.enable = true;
    call.pipeline.stencil.func = rhi::CompareFunc::Equal;
    call.pipeline.stencil.ref = 3;
    call.pipeline.stencil.pass = rhi::StencilOp::IncrementWrap;
    call.pipeline.cull = rhi::CullMode::Back;
    call.pipeline.front_face = rhi::FrontFace::Clockwise;

    m17::BoundState state;
    m17::set_raster_fields(state, call, call.viewport);
    CHECK(state.depth.func == m17::DepthFunc::Greater);
    CHECK_FALSE(state.depth.write);
    CHECK(state.stencil.func == m17::DepthFunc::Equal);
    CHECK(state.stencil.ref == 3);
    CHECK(state.stencil.pass == m17::StencilOp::IncrementWrap);
    CHECK(state.cull == m17::CullMode::CounterClockwise);   // clockwise front, back culled: the CCW faces go

    // Without a depth attachment depth and stencil state is ignored (raster_state()).
    m17::BoundState flat;
    m17::set_raster_fields(flat, call, call.viewport, false);
    CHECK(flat.depth.func == m17::DepthFunc::Always);
    CHECK_FALSE(flat.depth.write);
    CHECK(flat.stencil == m17::StencilBound{});
}

TEST_CASE("gxm state shadow: clear invalidation marks exactly the touched fields") {
    m17::StateShadow shadow;
    m17::BoundState state = sample_state();
    state.stream_base[1] = 0x5000;
    state.vertex_buffer[1] = 0x6000;
    state.region_clip = m17::RegionClip{true, 0, 0, 639, 479};
    state.fragment_default_values = 9;
    draw(shadow, state);
    const Field before = shadow.known();

    const Field touched = m17::clear_touched_fields();
    shadow.invalidate(touched);
    CHECK(shadow.known() == (before & ~touched));

    // What a clear draw does not touch stays known: the second stream, textures and the user buffer bases.
    const m17::Delta after = shadow.diff(state);
    CHECK_FALSE(has(after, Field::Stream1));
    CHECK_FALSE(has(after, m17::texture_field(0)));
    CHECK_FALSE(has(after, m17::texture_field(3)));
    CHECK_FALSE(has(after, Field::VertexBuffer0));
    CHECK_FALSE(has(after, Field::VertexBuffer1));
    CHECK_FALSE(has(after, Field::FragmentBuffer0));
    // What it touches is emitted again, though the old values equal the wanted ones.
    CHECK(has(after, Field::VertexProgram));
    CHECK(has(after, Field::FragmentProgram));
    CHECK(has(after, Field::Stream0));
    CHECK(has(after, Field::Depth));
    CHECK(has(after, Field::Stencil));
    CHECK(has(after, Field::Viewport));
    CHECK(has(after, Field::RegionClip));
    CHECK(has(after, Field::VertexDefault));
    CHECK(has(after, Field::FragmentDefault));
}
