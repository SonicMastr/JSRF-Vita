#include <doctest/doctest.h>

#include "gxm/m17/state_shadow.h"
#include "../xshader/microcode_builder.h"

#include <rhi/diffuse_alpha.h>
#include <rhi/vertex_payload.h>

#include <string>
#include <vector>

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
    // This draw's program cannot discard (stages, no alpha test), so it also runs no fragment program (spec M18-D4.14).
    CHECK(delta.changed == (Field::FragmentProgram | Field::VertexDefault | Field::FragmentEnable));
    CHECK(delta.to.fragment_program == 21);
    CHECK_FALSE(delta.to.fragment_enabled);
    CHECK_FALSE(shadow.state().fragment_enabled);
}

TEST_CASE("gxm state shadow: a draw that can change no colour and discard nothing runs no fragment program") {
    // Spec M18-D4.14: the garage's stencil shadow volumes blend ZERO/ONE ADD with no texture and no alpha test. Their
    // fragment program can change neither the target nor (it never discards) the depth and stencil results, so the
    // ISP alone runs the draw. A program that may discard (an alpha test, or register combiners, whose texture modes
    // can kill) keeps running, as does any blend that changes the colour.
    const auto enabled = [](const rhi::DrawCall& call) {
        m17::BoundState state = sample_state();
        m17::set_raster_fields(state, call, call.viewport);
        return state.fragment_enabled;
    };
    rhi::DrawCall volume;
    volume.pipeline.blend_enable = true;
    volume.pipeline.src = rhi::BlendFactor::Zero;
    volume.pipeline.dst = rhi::BlendFactor::One;
    volume.pipeline.blend_op = rhi::BlendOp::Add;
    CHECK_FALSE(enabled(volume));

    rhi::DrawCall masked;   // no colour write at all, blending off
    masked.pipeline.color_write_mask = 0;
    CHECK_FALSE(enabled(masked));

    rhi::DrawCall tested = volume;
    tested.program.alpha_test = rhi::CompareFunc::Greater;
    CHECK(enabled(tested));
    rhi::DrawCall combined = volume;
    combined.program.combiners = true;
    CHECK(enabled(combined));
    rhi::DrawCall subtracted = volume;   // SUBTRACT gives 0 - dst: the colour changes
    subtracted.pipeline.blend_op = rhi::BlendOp::Subtract;
    CHECK(enabled(subtracted));
    rhi::DrawCall blended = volume;
    blended.pipeline.src = rhi::BlendFactor::SrcAlpha;
    blended.pipeline.dst = rhi::BlendFactor::OneMinusSrcAlpha;
    CHECK(enabled(blended));
    rhi::DrawCall opaque;               // blending off, every channel written
    CHECK(enabled(opaque));
    rhi::DrawCall partial = volume;     // ZERO/ONE on the written channels leaves them; unwritten ones are not touched
    partial.pipeline.color_write_mask = 0x7;
    CHECK_FALSE(enabled(partial));
}

TEST_CASE("gxm state shadow: a volume whose alpha test passes for every fragment runs no fragment program") {
    // Spec M18-D4.15: the volumes test alpha GREATER 0 on a diffuse alpha of 255 at every vertex (frame 1300 draws
    // 482-513), so their test discards nothing and the ISP alone runs them, as D4.14's rule does without a test.
    const auto enabled = [](const rhi::DrawCall& call) {
        m17::BoundState state = sample_state();
        m17::set_raster_fields(state, call, call.viewport);
        return state.fragment_enabled;
    };
    rhi::DrawCall volume;
    volume.pipeline.blend_enable = true;
    volume.pipeline.src = rhi::BlendFactor::Zero;
    volume.pipeline.dst = rhi::BlendFactor::One;
    volume.pipeline.blend_op = rhi::BlendOp::Add;
    volume.program.vertex = rhi::VertexMode::FixedFunction;
    volume.program.stages[0] = {rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current,
                                rhi::StageOp::SelectArg1, rhi::StageArg::Diffuse, rhi::StageArg::Current};
    volume.program.alpha_test = rhi::CompareFunc::Greater;
    volume.layout.stride = 16;
    volume.layout.count = 2;
    volume.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float3, 0};
    volume.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::UByte4Norm, 12};
    std::vector<uint8_t> bytes(3 * 16, 0);
    for (size_t v = 0; v < 3; ++v) bytes[v * 16 + 15] = 255;
    volume.vertices.size = uint32_t(bytes.size());

    CHECK(enabled(volume));   // unproved: the test may discard
    REQUIRE(rhi::prove_diffuse_alpha(volume, bytes.data()));
    CHECK_FALSE(enabled(volume));

    rhi::DrawCall drawn = volume;   // the same proof, but the colour changes: the program runs
    drawn.pipeline.src = rhi::BlendFactor::One;
    CHECK(enabled(drawn));
    rhi::DrawCall referenced = volume;   // GREATER 255 never passes alpha 255
    referenced.pixel_uniforms.alpha_ref = 1.0f;
    CHECK(enabled(referenced));
    rhi::DrawCall textured = volume;     // the alpha comes from a texture
    textured.program.stages[0].alpha_arg1 = rhi::StageArg::Texture;
    CHECK(enabled(textured));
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

TEST_CASE("gxm draw viewport: NV2A draws take the full target, compat truncates the origin as glViewport does") {
    // A fixed-function draw's viewport starts at the NV2A screen-space offset (xd3d8 draw_state.cpp viewport: 0.53125).
    // GXM keeps it; GLES2's glViewport takes integers and drops it (gles2_backend.cpp), so --gxm-gles2-compat truncates
    // the origin toward zero, as the float-to-GLint conversion does. Size and depth range are kept in both modes.
    rhi::DrawCall fixed;
    fixed.program.vertex = rhi::VertexMode::FixedFunction;
    fixed.viewport = rhi::Viewport{0.53125f, 0.53125f, 640, 480, 0.25f, 0.75f};
    const rhi::Viewport kept = m17::draw_viewport(fixed, false);
    CHECK(kept.x == 0.53125f);
    CHECK(kept.y == 0.53125f);
    const rhi::Viewport truncated = m17::draw_viewport(fixed, true);
    CHECK(truncated.x == 0.0f);
    CHECK(truncated.y == 0.0f);
    CHECK(truncated.width == 640.0f);
    CHECK(truncated.height == 480.0f);
    CHECK(truncated.min_z == 0.25f);
    CHECK(truncated.max_z == 0.75f);
    fixed.viewport.x = 100.75f;
    fixed.viewport.y = -3.5f;
    CHECK(m17::draw_viewport(fixed, true).x == 100.0f);
    CHECK(m17::draw_viewport(fixed, true).y == -3.0f);   // toward zero, as GLint(-3.5f) is -3

    // An NV2A draw is drawn over the whole target its tail computed for, whatever its own viewport says, in both modes.
    rhi::DrawCall nv2a;
    nv2a.program.vertex = rhi::VertexMode::Nv2a;
    nv2a.viewport = rhi::Viewport{0.53125f, 0.53125f, 100, 100, 0.25f, 0.75f};
    std::string reason;
    namespace xt = xshader_test;
    xt::Fields position;   // mov oPos, v0 (END)
    position.mac = xt::kMacMov;
    position.a_mux = xt::kMuxInput;
    position.out_mask = 15;
    position.out_address = xt::output_address(0);
    position.final = 1;
    const std::vector<uint32_t> words = xt::program({xt::encode(position)});
    xshader::VertexGlslLimits limits;
    auto snapshot = rhi::VertexProgramSnapshot::create_microcode(words.data(), words.size(), limits, reason);
    REQUIRE_MESSAGE(bool(snapshot), reason);
    float constants[192][4] = {};
    nv2a.vertex_data = rhi::VertexDrawData::create(snapshot, constants, 512, 256, 1.0f, reason);
    REQUIRE_MESSAGE(bool(nv2a.vertex_data), reason);
    for (bool compat : {false, true}) {
        const rhi::Viewport full = m17::draw_viewport(nv2a, compat);
        CHECK(full.x == 0.0f);
        CHECK(full.y == 0.0f);
        CHECK(full.width == 512.0f);
        CHECK(full.height == 256.0f);
        CHECK(full.min_z == 0.0f);
        CHECK(full.max_z == 1.0f);
    }
}
