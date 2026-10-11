#include "line_checks.h"
#include "gxm/diagnostic_support.h"
#include <psp2/kernel/clib.h>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
using namespace rhi;
constexpr TextureId kTexture = 920000; // Separate from earlier sampler/combiner fixture ids.
DrawCall lines(FrameList& frame, unsigned family, Prim primitive, bool indexed) {
    DrawCall draw;
    draw.layout = family == 2 ? gxm::diagnostic_combiner_layout() :
        family == 1 ? gxm::diagnostic_textured_layout() : gxm::diagnostic_layout();
    draw.prim = primitive;
    // Horizontal then vertical segments through pixel centers. The ignored
    // prefix and duplicate joining vertex distinguish first/count from bytes.
    const float positions[][2] = {{20.5f,20.5f},{300.5f,240.5f},{340.5f,240.5f},{340.5f,260.5f}};
    const unsigned strip[] = {0,1,2,3}, list[] = {0,1,2,2,3};
    const auto* order = primitive == Prim::LineStrip ? strip : list;
    const unsigned count = primitive == Prim::LineStrip ? 4 : 5;
    std::vector<float> vertices(size_t(count) * draw.layout.stride / 4);
    for (unsigned i = 0; i < count; ++i) {
        auto* value = vertices.data() + size_t(i) * draw.layout.stride / 4;
        const unsigned position = indexed ? (i == 4 ? 0 : i) : order[i];
        const auto& xy = positions[position];
        value[0] = 2 * xy[0] / 640 - 1; value[1] = 1 - 2 * xy[1] / 480;
        value[2] = .25f; value[3] = 1; value[5] = value[7] = 1;
        if (family == 1) value[8] = value[9] = .5f;
        if (family == 2) for (unsigned stage = 0; stage < 4; ++stage) value[15 + stage * 4] = 1;
    }
    draw.vertices = frame.append(vertices.data(), vertices.size() * sizeof(float));
    draw.first = 1; draw.count = count - 1;
    if (indexed) {
        const uint16_t indices[] = {0,1,2,2,3};
        const uint16_t strip_indices[] = {0,1,2,3};
        draw.indices = frame.append(primitive == Prim::LineStrip ? strip_indices : indices, count * 2);
    }
    if (family == 1) {
        draw.textures[0].texture = kTexture;
        draw.textures[0].sampler.min = draw.textures[0].sampler.mag = Filter::Point;
        draw.program.stages[0].color_op = StageOp::Modulate;
        draw.program.stages[0].color_arg2 = StageArg::Diffuse;
        draw.program.stages[0].alpha_op = StageOp::SelectArg1;
        draw.program.stages[0].alpha_arg1 = StageArg::Diffuse;
    }
    if (family == 2) {
        draw.program.combiners = true;
        // M5 section 2.1: final D=V0 and G=V0.a. A zero final definition
        // would preserve R0 (black here), rather than selecting diffuse.
        draw.combiner.final_abcd = 0x00000004;
        draw.combiner.final_efg = 0x00001400;
    }
    return draw;
}

bool pixel(GxmDiagnosticBackend& backend, unsigned x, unsigned y, unsigned green, std::string& err, unsigned alpha = 255) {
    uint8_t rgba[4]{};
    if (!backend.read_pixel(x,y,rgba,err)) return false;
    if (rgba[0] || std::abs(int(rgba[1])-int(green)) > 2 || rgba[2] || std::abs(int(rgba[3])-int(alpha)) > 2) {
        err = "GXM line pixel at " + std::to_string(x) + "," + std::to_string(y) +
            " expected green " + std::to_string(green) + " got " + std::to_string(rgba[0]) + "," +
            std::to_string(rgba[1]) + "," + std::to_string(rgba[2]) + "," + std::to_string(rgba[3]);
        return false;
    }
    return true;
}
}

bool line_checks(rhi::GxmDiagnosticBackend& backend, unsigned& frames, std::string& err) {
    using namespace rhi;
    frames = 0;
    for (unsigned family = 0; family < 3; ++family)
    for (auto primitive : {Prim::LineList, Prim::LineStrip})
    for (bool indexed : {false,true})
    for (unsigned state = 0; state < 9; ++state) {
        FrameList frame; frame.begin_frame(frames + 1);
        if (!frames) {
            frame.create_texture(kTexture,{TextureFormat::RGBA8,1,1,1});
            const uint8_t white[] = {255,255,255,255}; frame.update_texture(kTexture,0,white,sizeof white);
        }
        ClearOp clear; clear.color = clear.depth = clear.stencil = true; clear.z = .5f; clear.s = 0x55;
        frame.begin_pass({},clear);
        auto draw = lines(frame,family,primitive,indexed);
        auto& pipeline = draw.pipeline;
        unsigned expected = 255;
        if (state == 1) pipeline.cull = CullMode::Front;
        if (state == 2) pipeline.cull = CullMode::Back;
        if (state == 3 || state == 4) {
            pipeline.depth_enable = true; pipeline.depth_func = state == 3 ? CompareFunc::Less : CompareFunc::Never;
            if (state == 4) expected = 0;
        }
        if (state == 5 || state == 6) {
            pipeline.stencil.enable = true; pipeline.stencil.ref = 0x55;
            pipeline.stencil.func = state == 5 ? CompareFunc::Equal : CompareFunc::Never;
            if (state == 6) expected = 0;
        }
        if (state == 7) pipeline.color_write_mask = 2; // Green only; clear alpha stays one.
        unsigned alpha = 255;
        if (state == 8) {
            // Reuse a factor pair already qualified by the preceding blend
            // suite, which intentionally fills its bounded 32-program cache.
            pipeline.blend_enable = true; pipeline.src = pipeline.dst = BlendFactor::SrcAlpha;
            auto* values = reinterpret_cast<float*>(frame.arena_bytes(draw.vertices));
            for (unsigned i = 0; i < draw.vertices.size / draw.layout.stride; ++i) values[size_t(i) * draw.layout.stride / 4 + 7] = .5f;
            expected = 128; alpha = 191; // M3b: the same factors apply to color and alpha.
        }
        frame.draw(draw); frame.end_pass(); frame.present();
        if (!backend.execute(frame,err)) return false;
        std::memset(frame.arena_bytes({0,uint32_t(frame.arena().size())}),0xA5,frame.arena().size());
        frame.reset(); ++frames;
        if (!backend.poison_completed_geometry(err) || !pixel(backend,320,240,expected,err,alpha) ||
            !pixel(backend,340,250,expected,err,alpha) || !pixel(backend,320,242,0,err)) {
            err += " case " + std::to_string(frames); return false;
        }
    }
    // Three almost-full strip slots require mid-scene flushes. A final small
    // strip changes color after recycled geometry; no supplied vertex is idle.
    FrameList stress; stress.begin_frame(++frames);
    ClearOp clear; clear.color = true; stress.begin_pass({},clear);
    constexpr unsigned count = 7000;
    std::vector<float> vertices(count * 8);
    for (unsigned i = 0; i < count; ++i) {
        auto* value = vertices.data() + i * 8;
        value[0] = 2 * ((i & 1) ? 340.5f : 300.5f) / 640 - 1;
        value[1] = 1 - 2 * 240.5f / 480; value[2] = .25f; value[3] = value[4] = value[7] = 1;
    }
    DrawCall large; large.layout = gxm::diagnostic_layout(); large.prim = Prim::LineStrip; large.count = count;
    for (unsigned i = 0; i < 4; ++i) {
        large.vertices = stress.append(vertices.data(),vertices.size() * sizeof(float)); stress.draw(large);
    }
    stress.clear(clear); // A line must not leave the triangle clear in line mode.
    auto final = lines(stress,0,Prim::LineStrip,false);
    auto* final_vertices = reinterpret_cast<float*>(stress.arena_bytes(final.vertices));
    for (unsigned i = 0; i < final.vertices.size / 32; ++i) final_vertices[i * 8 + 1] -= 20.0f / 480;
    stress.draw(final);
    stress.end_pass(); stress.present();
    if (!backend.execute(stress,err)) return false;
    stress.reset();
    if (!backend.poison_completed_geometry(err) || !pixel(backend,320,240,0,err) || !pixel(backend,320,250,255,err)) return false;
    FrameList cleanup; cleanup.begin_frame(++frames); cleanup.destroy_texture(kTexture);
    cleanup.begin_pass({},{}); cleanup.end_pass(); cleanup.present();
    if (!backend.execute(cleanup,err)) return false;
    sceClibPrintf("GXM lines PASS: 108 fixed/texture/full indexed/generated raster/blend cases, strip flush/ordered clear/recycling, %u frames\n",frames);
    return true;
}
