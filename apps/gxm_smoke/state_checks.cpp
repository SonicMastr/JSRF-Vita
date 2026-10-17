#include "state_checks.h"
#include "gxm/diagnostic_support.h"
#include "smoke_log.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
using namespace rhi;
ClearOp clear(bool depth = true, bool stencil = true) {
    ClearOp op; op.color = true; op.depth = depth; op.stencil = stencil;
    op.z = .5f; op.s = 0x55; return op;
}
DrawCall draw(FrameList& frame, float z, const PipelineState& state = {},
              float red = 0, float green = 1, bool reverse = false) {
    // Same winding convention as the desktop culling reference scene.
    float values[3][8] = {{-.025f,-.025f,z,1,red,green,0,1},
        {-.025f,.025f,z,1,red,green,0,1}, {.025f,-.025f,z,1,red,green,0,1}};
    if (reverse) for (unsigned i = 0; i < 8; ++i) std::swap(values[1][i], values[2][i]);
    DrawCall call; call.layout = gxm::diagnostic_layout(); call.pipeline = state;
    call.vertices = frame.append(values, sizeof values); call.count = 3;
    // Pixel (316,244) lies strictly inside this small central triangle.
    frame.draw(call); return call;
}
bool finish(SmokeRenderer& backend, FrameList& frame, unsigned& frames,
            bool green, std::string& err, unsigned x = 316, unsigned y = 244) {
    frame.end_pass(); frame.present();
    if (!backend.execute(frame, err)) return false;
    frame.reset(); ++frames;
    uint8_t pixel[4]{};
    if (!backend.read_pixel(x, y, pixel, err)) return false;
    if (!backend.compares()) return true;   // collecting: nothing was drawn (smoke_renderer.h)
    if (pixel[0] != 0 || pixel[1] != (green ? 255 : 0) || pixel[2] != 0 || pixel[3] != 255) {
        err = "GXM state case " + std::to_string(frames) + " pixel " + std::to_string(pixel[0]) + "," + std::to_string(pixel[1]);
        return false;
    }
    return true;
}
bool compare(CompareFunc function, unsigned value, unsigned reference) {
    switch (function) {
    case CompareFunc::Never: return false;
    case CompareFunc::Less: return value < reference;
    case CompareFunc::Equal: return value == reference;
    case CompareFunc::LessEqual: return value <= reference;
    case CompareFunc::Greater: return value > reference;
    case CompareFunc::NotEqual: return value != reference;
    case CompareFunc::GreaterEqual: return value >= reference;
    case CompareFunc::Always: return true;
    }
    return false;
}
unsigned stencil(StencilOp operation, unsigned value, unsigned reference) {
    switch (operation) {
    case StencilOp::Keep: return value;
    case StencilOp::Zero: return 0;
    case StencilOp::Replace: return reference;
    case StencilOp::IncrementClamp: return std::min(255u, value + 1);
    case StencilOp::DecrementClamp: return value ? value - 1 : 0;
    case StencilOp::Invert: return value ^ 255;
    case StencilOp::IncrementWrap: return (value + 1) & 255;
    case StencilOp::DecrementWrap: return (value - 1) & 255;
    }
    return value;
}
void alpha_draw(FrameList& frame, const PipelineState& state, float alpha) {
    float values[3][28]{};
    const float xy[3][2] = {{-.025f,-.025f},{-.025f,.025f},{.025f,-.025f}};
    for (unsigned i = 0; i < 3; ++i) {
        values[i][0] = xy[i][0]; values[i][1] = xy[i][1];
        values[i][2] = .25f; values[i][3] = 1;
        values[i][5] = 1; values[i][7] = alpha;
    }
    DrawCall call; call.layout = gxm::diagnostic_combiner_layout(); call.pipeline = state;
    call.program.alpha_test = CompareFunc::Greater; call.pixel_uniforms.alpha_ref = .5f;
    call.vertices = frame.append(values, sizeof values); call.count = 3; frame.draw(call);
}
} // namespace

bool state_checks(SmokeRenderer& backend, unsigned& frames, std::string& err) {
    using namespace rhi;
    for (unsigned function = 0; function < 8; ++function)
        for (unsigned value : {1u, 2u, 3u}) {
            FrameList frame; frame.begin_frame(7000 + frames); frame.begin_pass({}, clear());
            PipelineState state; state.depth_enable = true; state.depth_func = CompareFunc(function);
            draw(frame, float(value) * .25f, state);
            if (!finish(backend, frame, frames, compare(state.depth_func, value, 2), err)) return false;
        }
    for (unsigned function = 0; function < 8; ++function)
      for (unsigned mask : {0u, 0x0Fu, 0xF0u, 0xFFu})
        for (unsigned value : {0x35u, 0x55u, 0x75u}) {
            FrameList frame; frame.begin_frame(7000 + frames); frame.begin_pass({}, clear());
            PipelineState state; state.stencil.enable = true; state.stencil.func = CompareFunc(function);
            state.stencil.ref = uint8_t(value);
            state.stencil.read_mask = uint8_t(mask);
            draw(frame, .5f, state);
            // Stencil compares reference (left operand) against stored value.
            if (!finish(backend, frame, frames, compare(state.stencil.func, value & mask, 0x55 & mask), err)) return false;
        }
    for (unsigned operation = 0; operation < 8; ++operation)
        for (unsigned branch = 0; branch < 3; ++branch)
            for (unsigned initial : {0u, 0x55u, 255u})
                for (unsigned mask : {0u, 0xFFu, 0x0Fu}) {
                    auto op = clear(); op.s = uint8_t(initial);
                    FrameList frame; frame.begin_frame(7000 + frames); frame.begin_pass({}, op);
                    PipelineState update; update.color_write_mask = 0;
                    update.depth_enable = true; update.depth_write = false;
                    update.depth_func = branch == 1 ? CompareFunc::Never : CompareFunc::Always;
                    update.stencil.enable = true; update.stencil.ref = 0xA6;
                    update.stencil.write_mask = uint8_t(mask);
                    update.stencil.func = branch == 0 ? CompareFunc::Never : CompareFunc::Always;
                    if (branch == 0) update.stencil.fail = StencilOp(operation);
                    if (branch == 1) update.stencil.depth_fail = StencilOp(operation);
                    if (branch == 2) update.stencil.pass = StencilOp(operation);
                    draw(frame, .25f, update, 1, 0);
                    const auto expected = (initial & ~mask) | (stencil(StencilOp(operation), initial, 0xA6) & mask);
                    PipelineState check; check.stencil.enable = true; check.stencil.func = CompareFunc::Equal;
                    check.stencil.ref = uint8_t(expected);
                    draw(frame, .5f, check);
                    if (!finish(backend, frame, frames, true, err)) return false;
                }
    for (bool reverse : {false, true})
        for (auto face : {FrontFace::Clockwise, FrontFace::CounterClockwise})
            for (auto cull : {CullMode::None, CullMode::Front, CullMode::Back}) {
                FrameList frame; frame.begin_frame(7000 + frames); frame.begin_pass({}, clear());
                PipelineState state; state.front_face = face; state.cull = cull;
                draw(frame, .5f, state, 0, 1, reverse);
                const bool front = (face == FrontFace::Clockwise) != reverse;
                const bool visible = cull == CullMode::None || (cull == CullMode::Back ? front : !front);
                if (!finish(backend, frame, frames, visible, err)) return false;
            }
    // An ordered depth-only clear must preserve color and restore depth writes
    // even after a disabled-write draw. Later geometry observes the new depth.
    {
        FrameList frame; frame.begin_frame(7000 + frames); frame.begin_pass({}, clear());
        PipelineState no_write; no_write.depth_enable = true; no_write.depth_write = false;
        draw(frame, .25f, no_write, 1, 0);
        ClearOp depth; depth.depth = true; depth.z = .75f; frame.clear(depth);
        PipelineState state; state.depth_enable = true; state.depth_func = CompareFunc::Less;
        draw(frame, .5f, state);
        if (!finish(backend, frame, frames, true, err)) return false;
    }
    for (bool passes : {false, true})
        for (unsigned observer = 0; observer < 3; ++observer) {
            FrameList frame; frame.begin_frame(7000 + frames); frame.begin_pass({}, clear());
            PipelineState update; update.color_write_mask = 0;
            update.depth_enable = true; update.depth_func = CompareFunc::Always;
            update.stencil.enable = true; update.stencil.ref = 0xA5;
            update.stencil.pass = StencilOp::Replace;
            alpha_draw(frame, update, passes ? 1.0f : 0.0f);
            if (observer) {
                PipelineState state;
                if (observer == 1) { state.depth_enable = true; state.depth_func = CompareFunc::Equal; }
                else { state.stencil.enable = true; state.stencil.func = CompareFunc::Equal; state.stencil.ref = 0xA5; }
                draw(frame, .25f, state);
            }
            if (!finish(backend, frame, frames, observer && passes, err)) return false;
        }
    // Viewport depth and offset, independent of a clear's full-target coverage.
    {
        auto op = clear(); op.z = .25f;
        FrameList frame; frame.begin_frame(7000 + frames); frame.begin_pass({}, op);
        const float values[3][8] = {{-1,1,0,1,0,1,0,1},{3,1,0,1,0,1,0,1},{-1,-3,0,1,0,1,0,1}};
        DrawCall call; call.layout = gxm::diagnostic_layout(); call.count = 3;
        call.vertices = frame.append(values, sizeof values);
        call.viewport = {64, 32, 320, 240, .25f, .75f};
        call.pipeline.depth_enable = true; call.pipeline.depth_func = CompareFunc::Equal;
        frame.draw(call);
        if (!finish(backend, frame, frames, true, err, 224, 152)) return false;
        uint8_t outside[4]{};
        if (!backend.read_pixel(32, 16, outside, err)) return false;
        if (backend.compares() && (outside[0] || outside[1] || outside[2] || outside[3] != 255)) {
            err = "GXM draw escaped its viewport"; return false;
        }
    }
    // Depth/stencil survive a no-depth frame, including presentation state.
    {
        FrameList seed; seed.begin_frame(7000 + frames); seed.begin_pass({}, clear());
        PipelineState state; state.depth_enable = true; state.depth_func = CompareFunc::Always;
        state.stencil.enable = true; state.stencil.ref = 0xA5; state.stencil.pass = StencilOp::Replace;
        draw(seed, .25f, state);
        if (!finish(backend, seed, frames, true, err)) return false;
        FrameList gap; gap.begin_frame(7000 + frames); gap.begin_pass({}, clear(false, false));
        draw(gap, .5f);
        if (!finish(backend, gap, frames, true, err)) return false;
        FrameList check; check.begin_frame(7000 + frames); check.begin_pass({}, clear(false, false));
        state.stencil.func = CompareFunc::Equal; state.stencil.pass = StencilOp::Keep;
        state.depth_func = CompareFunc::Equal;
        draw(check, .25f, state);
        if (!finish(backend, check, frames, true, err)) return false;
    }
    // Independent clear planes: a depth-only clear preserves green color,
    // then a color-only clear retains the depth and stencil for a later draw.
    {
        FrameList seed; seed.begin_frame(7000 + frames); seed.begin_pass({}, clear());
        draw(seed, .5f);
        ClearOp depth; depth.depth = true; depth.z = .75f; seed.clear(depth);
        if (!finish(backend, seed, frames, true, err)) return false;
        FrameList check; check.begin_frame(7000 + frames); check.begin_pass({}, clear(false, false));
        PipelineState state; state.depth_enable = true; state.depth_func = CompareFunc::Equal;
        state.stencil.enable = true; state.stencil.func = CompareFunc::Equal; state.stencil.ref = 0x55;
        draw(check, .75f, state);
        if (!finish(backend, check, frames, true, err)) return false;
        FrameList stencil_frame; stencil_frame.begin_frame(7000 + frames); stencil_frame.begin_pass({}, clear());
        ClearOp stencil_clear; stencil_clear.stencil = true; stencil_clear.s = 0xA5; stencil_frame.clear(stencil_clear);
        state.stencil.ref = 0xA5;
        draw(stencil_frame, .5f, state);
        if (!finish(backend, stencil_frame, frames, true, err)) return false;
    }
    smoke_log("GXM raster state PASS: %u reference frames, comparisons, stencil ops/masks, culling, ordered clears and history\n", frames);
    return true;
}
