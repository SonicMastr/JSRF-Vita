#include "blend_checks.h"
#include <psp2/kernel/clib.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>

namespace {
constexpr uint8_t kSource[4] = {208,96,64,128}, kDestination[4] = {32,128,224,192};

void draw(rhi::FrameList& frame, const uint8_t (&color)[4], const rhi::PipelineState& pipeline) {
    float vertices[4][8] = {{-1,-1,.5f,1,0,0,0,0}, {1,-1,.5f,1,0,0,0,0},
        {-1,1,.5f,1,0,0,0,0}, {1,1,.5f,1,0,0,0,0}};
    for (auto& vertex : vertices) for (unsigned c = 0; c < 4; ++c) vertex[c + 4] = float(color[c]) / 255;
    rhi::DrawCall call;
    call.layout.stride = 32; call.layout.count = 2;
    call.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    call.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    call.pipeline = pipeline; call.count = 4; call.prim = rhi::Prim::TriangleStrip;
    call.vertices = frame.append(vertices, sizeof vertices);
    frame.draw(call);
}
float factor(rhi::BlendFactor factor, unsigned c) {
    const float source = float(kSource[c]) / 255, destination = float(kDestination[c]) / 255;
    const float source_alpha = float(kSource[3]) / 255, destination_alpha = float(kDestination[3]) / 255;
    switch (factor) {
    case rhi::BlendFactor::Zero: return 0;
    case rhi::BlendFactor::One: return 1;
    case rhi::BlendFactor::SrcColor: return source;
    case rhi::BlendFactor::OneMinusSrcColor: return 1 - source;
    case rhi::BlendFactor::SrcAlpha: return source_alpha;
    case rhi::BlendFactor::OneMinusSrcAlpha: return 1 - source_alpha;
    case rhi::BlendFactor::DstAlpha: return destination_alpha;
    case rhi::BlendFactor::OneMinusDstAlpha: return 1 - destination_alpha;
    case rhi::BlendFactor::DstColor: return destination;
    case rhi::BlendFactor::OneMinusDstColor: return 1 - destination;
    case rhi::BlendFactor::SrcAlphaSaturate: return c == 3 ? 1 : std::min(source_alpha, 1 - destination_alpha);
    }
    return 0;
}
void reference(const rhi::PipelineState& state, uint8_t (&rgba)[4]) {
    for (unsigned c = 0; c < 4; ++c) {
        if (!(state.color_write_mask & (1u << c))) { rgba[c] = kDestination[c]; continue; }
        float result = float(kSource[c]) / 255;
        if (state.blend_enable) {
            const float destination = float(kDestination[c]) / 255;
            const float a = result * factor(state.src, c), b = destination * factor(state.dst, c);
            switch (state.blend_op) {
            case rhi::BlendOp::Add: result = a + b; break;
            case rhi::BlendOp::Subtract: result = a - b; break;
            case rhi::BlendOp::ReverseSubtract: result = b - a; break;
            case rhi::BlendOp::Min: result = std::min(result, destination); break;
            case rhi::BlendOp::Max: result = std::max(result, destination); break;
            }
        }
        rgba[c] = static_cast<uint8_t>(std::lround(std::clamp(result, 0.0f, 1.0f) * 255));
    }
}
bool check(rhi::GxmDiagnosticBackend& backend, const rhi::PipelineState& state, unsigned& frames, std::string& err) {
    rhi::FrameList frame;
    frame.begin_frame(123 + frames); frame.begin_pass({}, {});
    draw(frame, kDestination, {}); draw(frame, kSource, state);
    frame.end_pass(); frame.present();
    if (!backend.execute(frame, err)) return false;
    std::memset(frame.arena_bytes({0, static_cast<uint32_t>(frame.arena().size())}), 0xA5, frame.arena().size());
    frame.reset();
    if (!backend.poison_completed_geometry(err)) return false;
    uint8_t expected[4]{}, actual[4]{};
    reference(state, expected);
    if (!backend.read_pixel(320, 240, actual, err)) return false;
    for (unsigned c = 0; c < 4; ++c) {
        // Same 2/255 image tolerance as M5 GPU/reference scenes. Unwritten
        // channels must be exact; masking cannot introduce rounding.
        const int delta = std::abs(int(actual[c]) - int(expected[c]));
        if (delta > ((state.color_write_mask & (1u << c)) ? 2 : 0)) {
            char message[200];
            std::snprintf(message, sizeof message, "GXM blend mismatch: op %u src %u dst %u mask %u lane %u: %u vs %u",
                unsigned(state.blend_op), unsigned(state.src), unsigned(state.dst), unsigned(state.color_write_mask),
                c, unsigned(actual[c]), unsigned(expected[c]));
            err = message; return false;
        }
    }
    if (!backend.read_display_pixel(480, 272, actual, err)) return false;
    for (unsigned c = 0; c < 4; ++c) if (std::abs(int(actual[c]) - int(expected[c])) > 2) {
        err = "GXM displayed blend differs from reference"; return false;
    }
    ++frames;
    return true;
}
}

bool check_blends(rhi::GxmDiagnosticBackend& backend, unsigned& frames, std::string& err) {
    rhi::PipelineState state;
    state.blend_enable = true;
    for (unsigned f = 0; f <= unsigned(rhi::BlendFactor::SrcAlphaSaturate); ++f) {
        state.src = state.dst = static_cast<rhi::BlendFactor>(f);
        if (!check(backend, state, frames, err)) return false;
    }
    state.src = state.dst = rhi::BlendFactor::One;
    for (unsigned op = 0; op <= unsigned(rhi::BlendOp::Max); ++op) {
        state.blend_op = static_cast<rhi::BlendOp>(op);
        if (!check(backend, state, frames, err)) return false;
    }
    state = {};
    for (unsigned mask = 0; mask < 16; ++mask) {
        state.color_write_mask = static_cast<uint8_t>(mask);
        if (!check(backend, state, frames, err)) return false;
    }
    // The checks above retain 31 distinct patched programs. Fill the final
    // slot, reject a new key atomically, then reuse a live key without reset.
    state = {};
    state.blend_enable = true; state.blend_op = rhi::BlendOp::Subtract;
    state.src = rhi::BlendFactor::SrcAlpha; state.dst = rhi::BlendFactor::One;
    if (!check(backend, state, frames, err)) return false;
    uint8_t before[4]{}, after[4]{};
    if (!backend.read_pixel(320, 240, before, err)) return false;
    rhi::FrameList rejected;
    rejected.begin_frame(123 + frames); rejected.begin_pass({}, {});
    draw(rejected, kDestination, {});
    auto overflow = state; overflow.blend_op = rhi::BlendOp::ReverseSubtract;
    draw(rejected, kSource, overflow);
    rejected.end_pass(); rejected.present();
    if (backend.execute(rejected, err) || err != "GXM diagnostic fragment program budget exhausted") {
        err = "GXM fragment budget did not reject before submission"; return false;
    }
    if (!backend.read_pixel(320, 240, after, err)) return false;
    if (std::memcmp(before, after, 4) != 0) {
        err = "GXM fragment budget rejection changed the target"; return false;
    }
    if (!check(backend, state, frames, err)) return false;
    sceClibPrintf("GXM blends PASS: all 11 factors, 5 operations, 16 channel masks and 32-program bound/recovery; %u reference frames\n", frames);
    return true;
}
