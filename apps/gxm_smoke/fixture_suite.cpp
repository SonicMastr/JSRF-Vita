#include "fixture_suite.h"

#include <cstddef>
#include <cstring>

#include "blend_checks.h"
#include "camera_plane_checks.h"
#include "combiner_checks.h"
#include "fixed_vertex_checks.h"
#include "line_checks.h"
#include "nv2a_vertex_checks.h"
#include "point_checks.h"
#include "pretransformed_vertex_checks.h"
#include "raster_offset_checks.h"
#include "resource_checks.h"
#include "sampler_checks.h"
#include "smoke_log.h"
#include "state_checks.h"
#include "streaming_frames.h"
#include "target_checks.h"
#include "texture_checks.h"

namespace {

rhi::FrameList frame(unsigned number) {
    rhi::FrameList f;
    f.begin_frame(number);
    f.begin_pass({}, {});
    float vertices[4][8] = {{-1,-1,.5f,1,0,0,0,1}, {1,-1,.5f,1,0,0,0,1},
        {-1,1,.5f,1,0,0,0,1}, {1,1,.5f,1,0,0,0,1}};
    for (auto& vertex : vertices) vertex[(number & 1) ? 4 : 5] = 1;
    rhi::DrawCall draw;
    draw.layout.stride = 32;
    draw.layout.count = 2;
    draw.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    draw.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    draw.vertices = f.append(vertices, sizeof vertices);
    if (number & 1) {
        draw.prim = rhi::Prim::TriangleStrip;
        draw.count = 4;
    } else {
        const uint16_t order[] = {3,0,1,2,2,1,3};
        draw.indices = f.append(order, sizeof order);
        draw.first = 1; // Exercises a nonzero index offset and a rebased stream.
        draw.count = 6;
    }
    f.draw(draw);
    f.end_pass();
    f.present();
    return f;
}

// The frame a check built is the renderer's to read only while execute runs: the device app ran a copy of it from a frame
// arena (smoke_renderer.h, which overwrites that copy itself once its arena fence passed, spec M17-D5a), and a frame run
// from the heap has its runs copied into the frame slots (M17-D5). Erase it as soon as execute returns, as a queue that
// recycles the frame would.
void erase(rhi::FrameList& f) {
    if (!f.arena().empty())
        std::memset(f.arena_bytes({0, static_cast<uint32_t>(f.arena().size())}), 0xA5, f.arena().size());
    f.reset();
}

}  // namespace

bool run_fixture_suite(SmokeRenderer& backend, std::string& err) {
    // First use: a pass that clears nothing shows opaque black (M17-D4a), never the CDRAM's old contents.
    rhi::FrameList initial;
    initial.begin_frame(0); initial.begin_pass({}, {}); initial.end_pass(); initial.present();
    if (!backend.execute(initial, err)) return false;
    uint8_t black[4]{};
    if (!backend.read_pixel(0, 0, black, err)) return false;
    if (backend.compares() && (black[0] || black[1] || black[2] || black[3] != 255)) {
        err = "GXM initial back buffer is not opaque black"; return false;
    }
    const auto start = smoke_time_us();
    for (unsigned i = 1; i <= 120; ++i) {
        auto f = frame(i);
        if (!backend.execute(f, err)) return false;
        erase(f);
        if (i % 3 != 0) continue;
        uint8_t rgba[4]{};
        if (!backend.read_pixel(320, 240, rgba, err)) return false;
        if (backend.compares() &&
            (rgba[0] != ((i & 1) ? 255 : 0) || rgba[1] != ((i & 1) ? 0 : 255) || rgba[2] != 0 || rgba[3] != 255)) {
            err = "GXM pixel differs after frame and geometry recycling"; return false;
        }
    }
    // Asymmetric colors expose a vertically flipped pass.
    rhi::FrameList quadrants;
    quadrants.begin_frame(121);
    quadrants.begin_pass({}, {});
    const uint8_t colors[4][4] = {{255,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,255,255}};
    for (unsigned q = 0; q < 4; ++q) {
        const float left = (q & 1) ? 0.0f : -1.0f, right = left + 1;
        const float bottom = (q & 2) ? -1.0f : 0.0f, top = bottom + 1;
        float vertices[4][8] = {{left,bottom,.5f,1,0,0,0,0}, {right,bottom,.5f,1,0,0,0,0},
            {left,top,.5f,1,0,0,0,0}, {right,top,.5f,1,0,0,0,0}};
        for (auto& vertex : vertices) for (unsigned c = 0; c < 4; ++c) vertex[c + 4] = float(colors[q][c]) / 255;
        auto draw = frame(1).draws()[0];
        draw.vertices = quadrants.append(vertices, sizeof vertices);
        quadrants.draw(draw);
    }
    quadrants.end_pass(); quadrants.present();
    if (!backend.execute(quadrants, err)) return false;
    erase(quadrants);
    for (unsigned q = 0; q < 4; ++q) {
        uint8_t rgba[4]{};
        if (!backend.read_pixel((q & 1) ? 480 : 160, (q & 2) ? 360 : 120, rgba, err)) return false;
        if (backend.compares() && std::memcmp(rgba, colors[q], 4) != 0) { err = "GXM quadrant differs"; return false; }
    }
    // The two streaming frames (streaming_frames.h): the title's heaviest geometry, drawn in place from a frame arena as
    // the game's frames are (spec M17-D5a), then a stream through the frame slots that crosses from one into the next
    // (M17-D5). Each ends green.
    const auto stream = [&](rhi::FrameList& streamed, bool from_heap, const char* passed) {
        if (!(from_heap ? backend.execute_from_heap(streamed, err) : backend.execute(streamed, err))) return false;
        const size_t bytes = streamed.arena().size();
        erase(streamed);
        uint8_t rgba[4]{};
        if (!backend.read_pixel(320, 240, rgba, err)) return false;
        if (backend.compares() && (rgba[0] || rgba[1] != 255 || rgba[2] || rgba[3] != 255)) {
            err = "GXM streaming changed the final pixel"; return false;
        }
        smoke_log("%s: %llu vertex bytes, %llu referenced vertices in one pass\n", passed,
            static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(bytes / 32));
        return true;
    };
    {
        auto heavy = gxm_smoke::streaming_frame(122, gxm_smoke::kArenaStreamingDraws);
        if (!stream(heavy, false, "GXM streaming PASS, in place from a frame arena")) return false;
    }
    {
        auto slots = gxm_smoke::streaming_frame(123, gxm_smoke::kSlotStreamingDraws);
        if (!stream(slots, true, "GXM slot streaming PASS, copied into two frame slots")) return false;
    }
    smoke_log("GXM RHI PASS: 120 frames, indexed/non-indexed, 40 exact readbacks; %llu us (ownership check)\n",
        static_cast<unsigned long long>(smoke_time_us() - start));
    unsigned blend_frames = 0;
    if (!check_blends(backend, blend_frames, err)) return false;
    unsigned texture_frames = 0;
    if (!check_textures(backend, texture_frames, err)) return false;
    unsigned sampler_frames = 0;
    if (!sampler_checks(backend, sampler_frames, err)) return false;
    unsigned combiner_frames = 0;
    if (!combiner_checks(backend, combiner_frames, err)) return false;
    unsigned state_frames = 0;
    if (!state_checks(backend, state_frames, err)) return false;
    unsigned target_frames = 0;
    if (!target_checks(backend, target_frames, err)) return false;
    unsigned line_frames = 0;
    if (!line_checks(backend, line_frames, err)) return false;
    unsigned point_frames = 0;
    if (!point_checks(backend, point_frames, err)) return false;
    unsigned resource_frames = 0;
    if (!resource_checks(backend, resource_frames, err)) return false;
    unsigned fixed_frames = 0;
    if (!fixed_vertex_checks(backend, fixed_frames, err)) return false;
    unsigned pretransformed_frames = 0;
    if (!pretransformed_vertex_checks(backend, pretransformed_frames, err)) return false;
    unsigned nv2a_frames = 0;
    if (!nv2a_vertex_checks(backend, nv2a_frames, err)) return false;
    unsigned raster_frames = 0;
    if (!raster_offset_checks(backend, raster_frames, err)) return false;
    unsigned camera_plane_frames = 0;
    if (!camera_plane_checks(backend, camera_plane_frames, err)) return false;
    return true;
}
