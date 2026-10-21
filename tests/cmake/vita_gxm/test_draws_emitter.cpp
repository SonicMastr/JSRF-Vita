// Shim tests of plan Task 30, the draw emitter (spec M17-D4 to D6, D9a, D20): what a draw makes libgxm do, and in what order.
// They drive libs/rhi/src/gxm/m17/vita/draw_vita.cpp through t30::Rig, which walks a frame the way the renderer will.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

#include "draw_fixture.h"
#include "gxm/m17/uniform_plan.h"
#include "gxm/m17/vita/draw_vita.h"
#include "gxm_shim.h"
#include "gxm_test.h"

using namespace rhi;
using namespace rhi::gxm::m17;
using namespace rhi::gxm::m17::vita;
using namespace t30;

namespace {

constexpr int kInjectedFailure = static_cast<int>(0x805B0001u);   // VitaSDK's SCE_GXM_ERROR_INVALID_VALUE

// The pointer a recorded call carried in argument `arg`.
const uint8_t* pointer_arg(const GxmCall& call, size_t arg) {
    return reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(call.args[arg]));
}

float float_blob(const GxmCall& call, size_t arg, size_t index) {
    const GxmBlob* blob = shim_blob(call, arg);
    require(blob != nullptr && blob->bytes.size() >= (index + 1) * sizeof(float), "the call recorded float data");
    float value;
    std::memcpy(&value, blob->bytes.data() + index * sizeof(float), sizeof value);
    return value;
}

uint32_t bits_of(float value) {
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

void start_rig(Rig& rig, const FrameList& frame) {
    rig.expect(frame);
    std::string err;
    require(rig.start(err), err);
}

void run_ok(Rig& rig, const FrameList& frame) {
    std::string err;
    require(rig.run(frame, err), "frame failed: " + err);
}

}  // namespace

GXM_TEST("data is written before the draw") {
    shim_reset();
    Rig rig;
    FrameList frame = make_frame([](FrameList& fr) {
        DrawCall draw = fixed_draw(fr, 6);
        draw.prim = Prim::LineStrip;   // generated indices as well as copied vertices
        draw.program.alpha_test = CompareFunc::Greater;
        draw.pixel_uniforms.alpha_ref = 0.25f;
        draw.vertex_uniforms.world_view_proj[0] = 2.0f;
        fr.draw(draw);
    });
    start_rig(rig, frame);
    std::string err;
    // The draw call fails when it is made, so the frame stops there: anything not in memory by then was written too late.
    shim_fail("sceGxmDraw", kInjectedFailure);
    const size_t start = shim_calls().size();
    require(!rig.run(frame, err), "the injected failure ends the frame");
    require(contains(err, "draw"), "the error names the call: " + err);

    const std::vector<GxmCall> draws = calls_named("sceGxmDraw", start);
    require(draws.size() == 1, "one draw call");
    require(draws[0].args[1] == SCE_GXM_PRIMITIVE_LINES, "a line strip draws as lines");
    require(draws[0].args[4] == 10, "five segments, two indices each");
    const uint8_t* indices = pointer_arg(draws[0], 3);
    for (uint16_t segment = 0; segment < 5; ++segment) {
        uint16_t pair[2];
        std::memcpy(pair, indices + 4 * segment, 4);
        require(pair[0] == segment && pair[1] == segment + 1, "generated index " + std::to_string(segment));
    }
    const uint8_t* stream = pointer_arg(calls_named("sceGxmSetVertexStream", start)[0], 2);
    for (size_t i = 0; i < 6 * 24; ++i) require(stream[i] == uint8_t(i * 7 + 1), "vertex byte " + std::to_string(i));
    const GxmCall vertex_buffer = calls_named("sceGxmSetVertexUniformBuffer", start)[0];
    float first;
    std::memcpy(&first, pointer_arg(vertex_buffer, 2), sizeof first);
    require(first == 2.0f, "the fixed-function block holds the draw's matrix");
    const GxmCall fragment_buffer = calls_named("sceGxmSetFragmentUniformBuffer", start)[0];
    float threshold;
    std::memcpy(&threshold, pointer_arg(fragment_buffer, 2), sizeof threshold);
    // Greater than ALPHAREF 0.25 (byte 64) keeps byte >= 65: the alpha threshold of 65 (uniform_plan.h).
    require(threshold == rhi::gxm::m17::alpha_byte_threshold(65), "the fragment block holds the alpha threshold");
    require_clean();
}

GXM_TEST("an FVL draw's run is in the slot before its draw, and its lowering is decided from the bytes copied there") {
    // K1 (draw_vita.h): an NV2A draw whose bounded-or-strict lowering is undecided has its run copied into the frame
    // slot first, proved in the same pass, and then keyed; the program it binds is the bank's program for the lowering
    // those bytes prove. Two runs: one bounded, one with a value past 2^24, which must take the strict program.
    const auto snapshot = nv2a_snapshot(true);
    require(snapshot->bounded_lowering() != nullptr, "the snapshot has a bounded program");
    const auto fill = [&](bool wild) {
        return [=](FrameList& fr) {
            DrawCall draw;
            draw.program.vertex = VertexMode::Nv2a;
            draw.layout.stride = 32;
            draw.layout.count = 2;
            draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
            draw.layout.attributes[1] = {AttribSlot::Normal, AttribType::Float4, 16};
            float vertices[4][8];
            for (int v = 0; v < 4; ++v)
                for (int lane = 0; lane < 8; ++lane) vertices[v][lane] = float(v * 8 + lane) * 0.5f - 7.0f;
            if (wild) vertices[3][1] = 1.0e30f;   // the last vertex's position.y
            draw.vertices = fr.append(vertices, sizeof vertices);
            draw.count = 4;
            draw.prim = Prim::TriangleStrip;
            float constants[192][4] = {};
            std::string reason;
            draw.vertex_data = VertexDrawData::create_deferred(snapshot, constants, 640, 480, 1.0f, reason, 1);
            require(bool(draw.vertex_data), reason);
            fr.draw(draw);
        };
    };
    for (const bool wild : {false, true}) {
        shim_reset();
        Rig rig;
        // The bank comes from copies of the frames: collecting decides a deferred draw, and the run must find its
        // draw undecided.
        rig.expect(make_frame(fill(false)));
        rig.expect(make_frame(fill(true)));
        std::string err;
        require(rig.start(err), err);
        const FrameList frame = make_frame(fill(wild));
        const DrawCall& draw = frame.draws()[0];
        require(draw.vertex_data->lowering_pending(), "the draw arrives undecided");
        // The draw call fails when it is made, so the frame stops there: anything not in memory by then was written
        // too late.
        shim_fail("sceGxmDraw", kInjectedFailure);
        const size_t start = shim_calls().size();
        require(!rig.run(frame, err), "the injected failure ends the frame");
        require(count_calls("sceGxmDraw", start) == 1, "the draw was made");
        require(!draw.vertex_data->lowering_pending(), "the draw decided its lowering");

        // The run is in the slot at the stream base the draw read, byte for byte...
        const uint8_t* stream = pointer_arg(calls_named("sceGxmSetVertexStream", start)[0], 2);
        const uint8_t* run = frame.arena().data() + draw.vertices.offset;
        require(std::memcmp(stream, run, draw.vertices.size) == 0, "the vertex run is in the slot");
        // ...the lowering is what those slot bytes prove...
        const bool slot_bounded = VertexBoundsScan(draw.layout).bounded(stream, draw.vertices.size / draw.layout.stride);
        require(slot_bounded == !wild, "the slot bytes are bounded exactly when the run is");
        const bool chose_bounded = &draw.vertex_data->lowering() == snapshot->bounded_lowering();
        require(chose_bounded == slot_bounded, "the lowering follows the bytes in the slot");
        // ...and the vertex program registered for the draw is the bank's program for that lowering, not the other.
        VertexProgramKey chosen;
        chosen.family = Family::Nv2aVertex;
        chosen.xvs = snapshot->microcode();
        chosen.lowering = chose_bounded ? Lowering::Bounded : Lowering::Strict;
        VertexProgramKey other = chosen;
        other.lowering = chose_bounded ? Lowering::Strict : Lowering::Bounded;
        const uint8_t* chosen_gxp = rig.f.bank->lookup(chosen).gxp;
        const uint8_t* other_gxp = rig.f.bank->lookup(other).gxp;
        require(chosen_gxp && other_gxp, "the bank holds both lowerings");
        bool registered_chosen = false, registered_other = false;
        for (const GxmCall& call : calls_named("sceGxmShaderPatcherRegisterProgram", start)) {
            registered_chosen = registered_chosen || pointer_arg(call, 1) == chosen_gxp;
            registered_other = registered_other || pointer_arg(call, 1) == other_gxp;
        }
        require(registered_chosen && !registered_other, "the draw's vertex program is the chosen lowering's");
        require(rig.f.stats.bank_misses == 0, "no miss");
    }

    // The decision comes from the copy: a run that cannot be copied (more than two slots) leaves the draw undecided.
    shim_reset();
    Rig rig;
    rig.expect(make_frame(fill(false)));
    std::string err;
    require(rig.start(err), err);
    const FrameList huge = make_frame([&](FrameList& fr) {
        DrawCall draw;
        draw.program.vertex = VertexMode::Nv2a;
        draw.layout.stride = 32;
        draw.layout.count = 2;
        draw.layout.attributes[0] = {AttribSlot::Position, AttribType::Float4, 0};
        draw.layout.attributes[1] = {AttribSlot::Normal, AttribType::Float4, 16};
        const std::vector<uint8_t> vertices(size_t(70000) * 32, 0);
        draw.vertices = fr.append(vertices.data(), vertices.size());
        draw.count = 70000;
        draw.prim = Prim::TriangleStrip;
        float constants[192][4] = {};
        std::string reason;
        draw.vertex_data = VertexDrawData::create_deferred(snapshot, constants, 640, 480, 1.0f, reason, 1);
        require(bool(draw.vertex_data), reason);
        fr.draw(draw);
    });
    require(!rig.run(huge, err), "the run does not fit the slots");
    require(contains(err, "frame slots"), "the error names the slots: " + err);
    require(huge.draws()[0].vertex_data->lowering_pending(), "no copy, no decision");
}

GXM_TEST("a deleted NV2A program is let go by the draw path's caches once the frame is done") {
    // The key memo holds a program's snapshot so that its address cannot be reused while remembered, and lets go of it
    // when nothing else holds it (KeyDeriver::release_unused_programs, which the renderer calls each frame); the
    // emitter's inputs memo only watches it. So a shader the game deleted frees its program within a frame or two.
    shim_reset();
    Rig rig;
    std::weak_ptr<const VertexProgramSnapshot> watched;
    {
        const auto snapshot = nv2a_snapshot();
        watched = snapshot;
        const auto fill = [&](FrameList& fr) { fr.draw(nv2a_draw(fr, snapshot, 1)); };
        rig.expect(make_frame(fill));
        std::string err;
        require(rig.start(err), err);
        const FrameList frame = make_frame(fill);
        require(rig.run(frame, err), "frame failed: " + err);
        rig.deriver.release_unused_programs();
        require(!watched.expired(), "the frame and the test still hold the program");
    }
    require(!watched.expired(), "the key memo still holds it");
    rig.deriver.release_unused_programs();
    require(watched.expired(), "nothing holds it once the key memo lets go");
    require_clean();
}

GXM_TEST("a reservation comes before each draw that needs a default buffer, and only when the planner says so") {
    shim_reset();
    Rig rig;
    const auto snapshot = nv2a_snapshot();
    FrameList frame = make_frame([&](FrameList& fr) {
        fr.draw(nv2a_draw(fr, snapshot, 1));                        // 1: new program
        fr.draw(nv2a_draw(fr, snapshot, 1));                        // 2: same program and values: no reservation
        DrawCall changed = nv2a_draw(fr, snapshot, 1);
        changed.vertex_texture_scale[0][0] = 2.0f;                  // 3: a value changed
        fr.draw(changed);
        fr.draw(fixed_draw(fr));                                    // 4: a program without default uniforms
        fr.draw(nv2a_draw(fr, snapshot, 1));                        // 5: back to the first: the reservation was dropped
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);

    const std::vector<GxmCall>& calls = shim_calls();
    size_t reservations = 0, draws = 0;
    size_t last_program = SIZE_MAX;
    for (size_t i = start; i < calls.size(); ++i) {
        if (calls[i].name == "sceGxmSetVertexProgram") last_program = i;
        if (calls[i].name == "sceGxmReserveVertexDefaultUniformBuffer") {
            ++reservations;
            require(last_program != SIZE_MAX, "a program is set before the reservation");
            // The reservation precedes the four writes and the draw that reads them.
            size_t writes = 0;
            for (size_t j = i + 1; j < calls.size() && calls[j].name != "sceGxmDraw"; ++j)
                writes += calls[j].name == "sceGxmSetUniformDataF";
            require(writes == 4, "the four default uniforms are written before the draw");
        }
        draws += calls[i].name == "sceGxmDraw";
    }
    require(draws == 5, "five draws");
    require(reservations == 3, "reserved for draws 1, 3 and 5 only, not " + std::to_string(reservations));

    // What was written: nv_target = (width, height, depth scale, 0), the UV scales, and the special value.
    const std::vector<GxmCall> writes = calls_named("sceGxmSetUniformDataF", start);
    require(writes.size() == 12, "three reservations of four uniforms");
    require(float_blob(writes[0], 4, 0) == 640 && float_blob(writes[0], 4, 1) == 480 && float_blob(writes[0], 4, 2) == 1 &&
            float_blob(writes[0], 4, 3) == 0, "nv_target");
    require(float_blob(writes[1], 4, 0) == 1 && float_blob(writes[1], 4, 3) == 1, "nv_texture_scale01");
    require(std::isnan(float_blob(writes[3], 4, 0)), "nv_special.x is a NaN");
    require(bits_of(float_blob(writes[3], 4, 1)) == bits_of(INFINITY), "nv_special.y is +inf");
    require(bits_of(float_blob(writes[3], 4, 2)) == bits_of(-INFINITY), "nv_special.z is -inf");
    require(float_blob(writes[3], 4, 3) == std::numeric_limits<float>::max(), "nv_special.w is FLT_MAX");
    require(float_blob(writes[4 + 1], 4, 0) == 2.0f, "the third draw's changed scale");

    // A new scene drops every reservation: the first draw of the next frame reserves again even with equal values.
    const FrameList next = make_frame([&](FrameList& fr) { fr.draw(nv2a_draw(fr, snapshot, 1)); });
    const size_t before = count_calls("sceGxmReserveVertexDefaultUniformBuffer");
    run_ok(rig, next);
    require(count_calls("sceGxmReserveVertexDefaultUniformBuffer") == before + 1, "reserved again in the new scene");
    require_clean();
}

GXM_TEST("LINE mode for lines, POINT for points, FILL otherwise, said only when it changes") {
    shim_reset();
    Rig rig;
    FrameList frame = make_frame([](FrameList& fr) {
        fr.draw(fixed_draw(fr));                                         // triangles
        DrawCall lines = fixed_draw(fr, 4);
        lines.prim = Prim::LineList;
        fr.draw(lines);
        DrawCall strip = fixed_draw(fr, 4);
        strip.prim = Prim::LineStrip;
        fr.draw(strip);                                                  // still LINE: no new mode call
        DrawCall points = fixed_draw(fr, 4);
        points.prim = Prim::PointList;
        fr.draw(points);
        fr.draw(fixed_draw(fr));                                         // triangles again
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);

    const std::vector<GxmCall> modes = calls_named("sceGxmSetFrontPolygonMode", start);
    require(modes.size() == 4, "fill, line, point, fill");
    require(modes[0].args[1] == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL && modes[1].args[1] == SCE_GXM_POLYGON_MODE_LINE &&
            modes[2].args[1] == SCE_GXM_POLYGON_MODE_POINT && modes[3].args[1] == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL,
            "the modes follow the primitives");
    const std::vector<GxmCall> draws = calls_named("sceGxmDraw", start);
    require(draws.size() == 5, "five draws");
    const uint64_t expected[5] = {SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_PRIMITIVE_LINES, SCE_GXM_PRIMITIVE_LINES,
                                  SCE_GXM_PRIMITIVE_POINTS, SCE_GXM_PRIMITIVE_TRIANGLES};
    for (size_t i = 0; i < 5; ++i) require(draws[i].args[1] == expected[i], "primitive of draw " + std::to_string(i));
    require(draws[1].args[4] == 4 && draws[2].args[4] == 6, "4 line-list vertices, 3 strip segments");
    require_clean();
}

GXM_TEST("the stream base is the slot plus first times the stride, and a non-indexed draw reads the sequential indices") {
    shim_reset();
    Rig rig;
    FrameList frame = make_frame([](FrameList& fr) {
        DrawCall draw = fixed_draw(fr, 12);
        draw.first = 5;
        draw.count = 6;
        fr.draw(draw);
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);

    const uint8_t* slot = static_cast<const uint8_t*>(rig.f.device.frame_slots[0].base);
    const std::vector<GxmCall> streams = calls_named("sceGxmSetVertexStream", start);
    require(!streams.empty() && streams[0].args[1] == 0, "stream 0 is set");
    require(pointer_arg(streams[0], 2) == slot + 5 * 24, "stream base = slot + first x stride");
    require(streams.size() == 2 && streams[1].args[1] == 1 &&
            pointer_arg(streams[1], 2) == rig.f.device.constant_block, "stream 1 is the constant block");
    const GxmCall draw = calls_named("sceGxmDraw", start)[0];
    require(pointer_arg(draw, 3) == rig.f.device.sequential_indices.base, "indices come from the static sequential buffer");
    require(draw.args[4] == 6, "six indices");
    // Vertices [0, first + count) were copied: the draw reads from `first` on.
    for (size_t i = 0; i < 11 * 24; ++i) require(slot[i] == uint8_t(i * 7 + 1), "vertex byte " + std::to_string(i));
    const uint16_t* sequential = static_cast<const uint16_t*>(rig.f.device.sequential_indices.base);
    require(sequential[0] == 0 && sequential[1] == 1 && sequential[63999] == 63999, "the buffer counts 0..63,999");
    require_clean();
}

GXM_TEST("a point-size check failure leaves resources untouched") {
    shim_reset();
    Rig rig;
    const FrameList good = make_frame([](FrameList& fr) { fr.draw(fixed_draw(fr)); });
    start_rig(rig, good);

    FrameList bad;
    bad.begin_frame(77);
    bad.create_texture(9, TextureDesc{TextureFormat::RGBA8, 4, 4, 1, TextureUsage::Sampled});
    bad.begin_pass(Target::Backbuffer, ClearOp{});
    DrawCall points = fixed_draw(bad, 2);
    points.prim = Prim::PointList;
    points.layout.stride = 16;
    points.layout.count = 2;
    points.layout.attributes[0] = {AttribSlot::Position, AttribType::Float3, 0};
    points.layout.attributes[1] = {AttribSlot::PointSize, AttribType::Float1, 12};
    const float vertices[2][4] = {{0, 0, 0, -2.0f}, {1, 1, 1, 1.0f}};   // a negative size
    points.vertices = bad.append(vertices, sizeof vertices);
    points.count = 2;
    bad.draw(points);
    bad.end_pass();
    bad.present();

    const size_t start = shim_calls().size();
    std::string err;
    // The renderer runs this check before it touches a texture or a program (spec M17-D1, D4).
    require(!check_point_sizes(bad, err), "a negative point size is refused");
    require(err == "point size must be finite and nonnegative", err);
    require(shim_calls().size() == start, "no libgxm call was made");
    require(rig.arena->stats().creates == 0 && rig.arena->stats().images == 0, "the texture arena is untouched");
    require(rig.cache->vertex_program_count() == 0, "no program was patched for it");
    require_clean();
}

GXM_TEST("uniform reuse skips the buffer bind, and a reused block is bound again after another kind took the slot") {
    shim_reset();
    Rig rig;
    const auto snapshot = nv2a_snapshot();
    FrameList frame = make_frame([&](FrameList& fr) {
        fr.draw(fixed_draw(fr));                                          // 1: block A
        fr.draw(fixed_draw(fr));                                          // 2: equal bytes: reuse, no bind
        DrawCall other = fixed_draw(fr);
        other.vertex_uniforms.world_view_proj[0] = 3.0f;
        fr.draw(other);                                                   // 3: block B
        fr.draw(nv2a_draw(fr, snapshot, 7));                              // 4: NV2A block C
        fr.draw(nv2a_draw(fr, snapshot, 7));                              // 5: same generation: reuse, no bind
        fr.draw(other);                                                   // 6: reuses B, which must be bound again
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);

    const std::vector<GxmCall> binds = calls_named("sceGxmSetVertexUniformBuffer", start);
    require(binds.size() == 4, "binds for draws 1, 3, 4 and 6 only, not " + std::to_string(binds.size()));
    require(pointer_arg(binds[0], 2) != pointer_arg(binds[1], 2) && pointer_arg(binds[1], 2) != pointer_arg(binds[2], 2),
            "three different blocks");
    require(pointer_arg(binds[3], 2) == pointer_arg(binds[1], 2), "draw 6 binds draw 3's block again");
    require(rig.f.stats.uniforms_reused == 3 && rig.f.stats.uniforms_total == 6,
            "GXM uniforms: reused 3 of 6, not " + std::to_string(rig.f.stats.uniforms_reused) + " of " +
                std::to_string(rig.f.stats.uniforms_total));
    // A constant generation of 0 means unknown and never reuses.
    const FrameList unknown = make_frame([&](FrameList& fr) {
        fr.draw(nv2a_draw(fr, snapshot, 0));
        fr.draw(nv2a_draw(fr, snapshot, 0));
    });
    const size_t before = count_calls("sceGxmSetVertexUniformBuffer");
    run_ok(rig, unknown);
    require(count_calls("sceGxmSetVertexUniformBuffer") == before + 2, "an unknown generation writes and binds each block");
    require_clean();
}

GXM_TEST("a patch failure fails the draw naming the pool") {
    shim_reset();
    Rig rig;
    const FrameList frame = make_frame([](FrameList& fr) { fr.draw(fixed_draw(fr)); });
    start_rig(rig, frame);
    shim_fail("sceGxmShaderPatcherCreateVertexProgram", kShimErrorOutOfVertexUsseMemory);
    std::string err;
    require(!rig.run(frame, err), "execute() fails");
    require(contains(err, "vertex USSE"), "the error names the pool: " + err);
    require(rig.f.stats.patcher_failures == 1, "counted");
    require(count_calls("sceGxmDraw") == 0, "nothing was drawn");
}

GXM_TEST("raster state is emitted when it changes, the viewport follows the draw and the NV2A target") {
    shim_reset();
    Rig rig;
    const auto snapshot = nv2a_snapshot();
    FrameList frame = make_frame([&](FrameList& fr) {
        DrawCall first = fixed_draw(fr);
        first.viewport = Viewport{10, 20, 100, 200, 0.25f, 0.75f};
        first.pipeline.depth_enable = true;
        first.pipeline.depth_func = CompareFunc::LessEqual;
        first.pipeline.depth_write = true;
        first.pipeline.cull = rhi::CullMode::Back;
        first.pipeline.front_face = FrontFace::Clockwise;
        first.pipeline.stencil.enable = true;
        first.pipeline.stencil.func = CompareFunc::Equal;
        first.pipeline.stencil.ref = 5;
        fr.draw(first);
        fr.draw(first);                                   // identical: no state call at all
        fr.draw(nv2a_draw(fr, snapshot, 1));              // NV2A: the full target
        DrawCall masked = fixed_draw(fr);
        masked.pipeline.color_write_mask = 0;             // no discard: the ISP alone runs it (spec M18-D4.14)
        fr.draw(masked);
        DrawCall tested = masked;                         // the zero-mask trap: an alpha test keeps the program
        tested.program.alpha_test = CompareFunc::Greater;
        fr.draw(tested);
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);

    const std::vector<GxmCall> viewports = calls_named("sceGxmSetViewport", start);
    // Draw 4 (a default 640x480 viewport) equals draw 3's full NV2A target, so it says nothing.
    require(viewports.size() == 2, "draw 1 and draw 3 (NV2A) only");
    require(shim_arg_float(viewports[0], 1) == 60 && shim_arg_float(viewports[0], 2) == 50 &&
            shim_arg_float(viewports[0], 3) == 120 && shim_arg_float(viewports[0], 4) == -100 &&
            shim_arg_float(viewports[0], 5) == 0.5f && shim_arg_float(viewports[0], 6) == 0.25f,
            "(x + w/2, w/2, y + h/2, -h/2, (max + min)/2, (max - min)/2)");
    require(shim_arg_float(viewports[1], 1) == 320 && shim_arg_float(viewports[1], 2) == 320 &&
            shim_arg_float(viewports[1], 3) == 240 && shim_arg_float(viewports[1], 4) == -240 &&
            shim_arg_float(viewports[1], 5) == 0.5f && shim_arg_float(viewports[1], 6) == 0.5f,
            "an NV2A draw uses the full target (0, 0, w, h, 0, 1)");
    require(count_calls("sceGxmSetFrontDepthFunc", start) == 2, "depth: draw 1, then back to ALWAYS for draw 3");
    require(calls_named("sceGxmSetFrontDepthFunc", start)[0].args[1] == SCE_GXM_DEPTH_FUNC_LESS_EQUAL, "less-equal");
    require(count_calls("sceGxmSetCullMode", start) == 2, "cull: draw 1, then none for draw 3");
    require(calls_named("sceGxmSetCullMode", start)[0].args[1] == SCE_GXM_CULL_CCW,
            "back faces of a clockwise-front mesh are the counter-clockwise ones");
    const GxmCall stencil = calls_named("sceGxmSetFrontStencilFunc", start)[0];
    require(stencil.args[1] == SCE_GXM_STENCIL_FUNC_EQUAL, "stencil compare");
    require(calls_named("sceGxmSetFrontStencilRef", start)[0].args[1] == 5, "stencil reference");
    // The fragment program is enabled, then disabled for the zero-mask draw that cannot discard (spec M18-D4.14), and
    // enabled again for the alpha-tested one, which M17's zero-mask trap keeps (patched ZERO/ONE).
    const std::vector<GxmCall> enables = calls_named("sceGxmSetFrontFragmentProgramEnable", start);
    require(enables.size() == 3 && enables[0].args[1] == SCE_GXM_FRAGMENT_PROGRAM_ENABLED &&
                enables[1].args[1] == SCE_GXM_FRAGMENT_PROGRAM_DISABLED &&
                enables[2].args[1] == SCE_GXM_FRAGMENT_PROGRAM_ENABLED,
            "enabled, disabled for the masked draw, enabled for the alpha-tested one");

    // A new scene resets the viewport but not the rest.
    const FrameList next = make_frame([&](FrameList& fr) { fr.draw(fixed_draw(fr)); });
    const size_t before = shim_calls().size();
    run_ok(rig, next);
    require(count_calls("sceGxmSetViewport", before) == 1, "the viewport is set again in the new scene");
    require(count_calls("sceGxmSetFrontDepthFunc", before) == 0 && count_calls("sceGxmSetCullMode", before) == 0,
            "depth and cull survive scenes");
    require(count_calls("sceGxmSetTwoSidedEnable", before) == 1 && count_calls("sceGxmSetWClampEnable", before) == 1,
            "the per-scene state is set once per scene");
    require_clean();
}

GXM_TEST("a draw run without a fragment program binds the magenta program, which has no discard (spec M18-D4.15)") {
    // The GPU takes a draw's pass type from its bound fragment program. Bound with an alpha-test program (one that holds
    // a discard), a disabled program lost every fragment of the shadow volumes on the device, stencil updates included
    // (2026-10-20: the shadows vanished). So such a draw binds the magenta miss program, which never discards and reads
    // nothing, and it is not a bank miss.
    shim_reset();
    Rig rig;
    FrameList frame = make_frame([&](FrameList& fr) {
        fr.draw(fixed_draw(fr));
        DrawCall masked = fixed_draw(fr);
        masked.pipeline.color_write_mask = 0;   // no colour reaches the target: the ISP alone runs it (D4.14)
        fr.draw(masked);
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);
    const std::vector<GxmCall> binds = calls_named("sceGxmSetFragmentProgram", start);
    require(binds.size() == 2, "each draw binds its own fragment program");
    const auto* magenta = reinterpret_cast<const SceGxmProgram*>(rig.f.bank->synthetic(SyntheticProgram::MagentaFragment));
    const auto bound = [](const GxmCall& call) {
        return sceGxmFragmentProgramGetProgram(reinterpret_cast<const SceGxmFragmentProgram*>(uintptr_t(call.args[1])));
    };
    require(bound(binds[0]) != magenta, "the first draw binds its stage program");
    require(bound(binds[1]) == magenta, "the fragment-free draw binds the magenta program");
    const std::vector<GxmCall> enables = calls_named("sceGxmSetFrontFragmentProgramEnable", start);
    require(!enables.empty() && enables.back().args[1] == SCE_GXM_FRAGMENT_PROGRAM_DISABLED, "and disables it");
    require(rig.f.stats.magenta_draws == 0 && rig.f.stats.bank_misses == 0, "no bank miss is counted");
    require(rig.f.stats.fragment_free_draws == 1, "one fragment-free draw");
    require_clean();
}

GXM_TEST("a fixed-function draw whose resident run lies wholly beyond a side of the screen is not drawn (spec M18-D4.19)") {
    shim_reset();
    Rig rig;
    // A resident block, as the native host maps the guest block (spec M18-D4.11).
    constexpr uint32_t kBlock = 64u << 10;
    // Uncached: the shim maps only memory types libgxm takes (M17-D3); in_resident looks only at the mapping.
    rig.f.device.resident.block = rig.f.allocate("t resident", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, kBlock, true);
    rig.f.device.resident.arena_bytes = kBlock - 4096;
    uint8_t* guest = static_cast<uint8_t*>(rig.f.device.resident.block.base);
    // Three vertices of fixed_draw's layout (stride 24, the position first), x from `x0`.
    const auto place = [guest](size_t at, float x0) {
        for (int v = 0; v < 3; ++v) {
            const float p[3] = {x0 + float(v), 0.1f * float(v), 0.5f};
            std::memcpy(guest + at + size_t(v) * 24, p, sizeof p);
            std::memset(guest + at + size_t(v) * 24 + 12, 0, 12);
        }
    };
    place(0, 5.0f);      // x from 5 to 7 with w = 1: right of the screen
    place(256, -0.5f);   // x from -0.5 to 1.5: crosses the screen, drawn
    FrameList frame = make_frame([&](FrameList& fr) {
        for (size_t at : {size_t(0), size_t(256)}) {
            DrawCall draw = fixed_draw(fr, 3);
            for (int i = 0; i < 4; ++i) draw.vertex_uniforms.world_view_proj[i * 5] = 1.0f;   // identity
            draw.vertices = rhi::resident_range(guest + at, 3 * 24);
            fr.draw(draw);
        }
    });
    start_rig(rig, frame);
    const size_t start = shim_calls().size();
    run_ok(rig, frame);
    require(count_calls("sceGxmDraw", start) == 1, "only the draw that reaches the screen is drawn");
    require(rig.f.stats.culled_draws == 1, "the other is culled and counted");
    // The same frame again: the box comes from the cache, with the same verdict.
    const size_t again = shim_calls().size();
    run_ok(rig, frame);
    require(count_calls("sceGxmDraw", again) == 1 && rig.f.stats.culled_draws == 2, "the cached box culls it again");
    require_clean();
}

GXM_TEST("an indexed draw naming an index of 64,000 or more fails before any data is written") {
    shim_reset();
    Rig rig;
    const FrameList good = make_frame([](FrameList& fr) { fr.draw(fixed_draw(fr)); });
    start_rig(rig, good);

    FrameList bad = make_frame([](FrameList& fr) {
        DrawCall draw = fixed_draw(fr, 3);
        // 70,000 vertices of the layout's stride, so index 64000 is still inside the run (rhi::validate accepts it).
        std::vector<uint8_t> bytes(size_t(70000) * draw.layout.stride, 0x11);
        draw.vertices = fr.append(bytes.data(), bytes.size());
        const uint16_t indices[3] = {0, 64000, 1};
        draw.indices = fr.append(indices, sizeof indices);
        draw.count = 3;
        fr.draw(draw);
    });
    std::string err;
    const size_t start = shim_calls().size();
    require(!rig.run(bad, err), "the draw is refused");
    require(err.find("64000") != std::string::npos, "the message names the limit: " + err);
    require(count_calls("sceGxmDraw", start) == 0, "nothing is drawn");
    require(count_calls("sceGxmSetVertexStream", start) == 0, "no state was set for it");
}

// ---- one owner of the static memory (M17 integration): create_device writes it, the emitter only checks it ----------------

namespace {
// A rig that has derived its bank and not yet started the emitter, so a test can damage the static memory first.
void prepare_rig(Rig& rig) {
    const FrameList frame = make_frame([](FrameList& fr) { fr.draw(fixed_draw(fr)); });
    rig.expect(frame);
}
}  // namespace

GXM_TEST("the emitter's initialize writes none of the static memory") {
    shim_reset();
    Rig rig;
    prepare_rig(rig);
    // Poison nothing: take a copy of every byte create_device wrote, start the emitter, compare.
    const vita::Device& device = rig.f.device;
    const uint8_t* prefix = static_cast<const uint8_t*>(device.constant_block);
    const std::vector<uint8_t> prefix_before(prefix, prefix + kArenaPrefixBytes);
    const uint8_t* indices = static_cast<const uint8_t*>(device.sequential_indices.base);
    const std::vector<uint8_t> indices_before(indices, indices + 2 * kMaxIndexedVertices);
    std::string err;
    require(rig.start(err), err);
    require(std::equal(prefix_before.begin(), prefix_before.end(), prefix), "the constant prefix is untouched");
    require(std::equal(indices_before.begin(), indices_before.end(), indices), "the index buffer is untouched");
    require_clean();
}

GXM_TEST("the emitter refuses a device whose static memory was not written by create_device") {
    for (int damage = 0; damage < 3; ++damage) {
        shim_reset();
        Rig rig;
        prepare_rig(rig);
        vita::Device& device = rig.f.device;
        if (damage == 0) {
            // The old second writer zeroed the whole block and erased the present quad.
            std::memset(device.constant_block, 0, 1024);
        } else if (damage == 1) {
            static_cast<uint16_t*>(device.sequential_indices.base)[12345] = 7;
        } else {
            static_cast<uint8_t*>(device.frame_slots[1].base)[device.frame_slots[1].bytes - 1] = 1;
        }
        std::string err;
        require(!rig.start(err), "initialize must fail when the static memory is damaged");
        const char* wanted[] = {"constant block", "entry 12345", "guard that ends frame slot 1"};
        require(err.find(wanted[damage]) != std::string::npos, "the message names what is wrong: " + err);
    }
}

GXM_TEST("--gxm-gles2-compat truncates a fixed draw's viewport origin; libgxm's W clamp stays on in both modes") {
    // M17-D1's documented difference: GLES2's glViewport takes integers (a fixed-function viewport's 0.53125 screen-space
    // offset is lost); without compat the viewport keeps its fraction. The W clamp is no longer a difference (M17-D4,
    // amended 2026-10-18): libgxm divides by w before its back-face and off-screen culls, so with the clamp off a vertex
    // behind the camera lands mirrored and whole near-camera triangles of the ground and walls were culled. Every scene
    // enables it, in both modes, as vitaGL leaves it.
    for (const bool compat : {false, true}) {
        shim_reset();
        Rig rig;
        rig.emitter_config.compat = compat;
        const FrameList frame = make_frame([](FrameList& fr) {
            DrawCall draw = fixed_draw(fr);
            draw.viewport = Viewport{0.53125f, 0.53125f, 640, 480, 0, 1};
            fr.draw(draw);
        });
        start_rig(rig, frame);
        const size_t start = shim_calls().size();
        run_ok(rig, frame);
        const std::vector<GxmCall> viewports = calls_named("sceGxmSetViewport", start);
        require(viewports.size() == 1, "one viewport for the scene's one draw");
        const float origin = compat ? 0.0f : 0.53125f;
        require(shim_arg_float(viewports[0], 1) == origin + 320 && shim_arg_float(viewports[0], 3) == origin + 240,
                compat ? "compat: the origin truncated to (0, 0)" : "the origin kept at (0.53125, 0.53125)");
        const std::vector<GxmCall> clamps = calls_named("sceGxmSetWClampEnable", start);
        require(clamps.size() == 1, "the W clamp is set once a scene");
        require(clamps[0].args[1] == uint64_t(SCE_GXM_WCLAMP_MODE_ENABLED),
                compat ? "compat: libgxm's default clamp, enabled" : "normal mode: libgxm's default clamp, enabled");
        require(count_calls("sceGxmSetWClampValue", start) == 0, "the clamp value stays libgxm's default, 1e-5");
        require_clean();
    }
}
