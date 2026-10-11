// Synthetic RHI geometry ownership checks; no game data or vitaGL calls.
#include <rhi/gxm_diagnostic.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>
#include <cstring>
#include <vector>
#include "blend_checks.h"
#include "texture_checks.h"
#include "combiner_checks.h"
#include "sampler_checks.h"
#include "state_checks.h"
#include "target_checks.h"
#include "line_checks.h"
#include "point_checks.h"
#include "resource_checks.h"
#include "fixed_vertex_checks.h"
#include "pretransformed_vertex_checks.h"

unsigned int _newlib_heap_size_user = 8u << 20;
// VitaSDK's main-thread startup override, as used by host_native/vita/budget.cpp.
unsigned int sceUserMainThreadStackSize = 512u << 10;

namespace {
bool memory(const char* phase, std::string& err, SceKernelFreeMemorySizeInfo* snapshot = nullptr) {
    SceKernelFreeMemorySizeInfo info{}; info.size = sizeof info;
    const int status = sceKernelGetFreeMemorySize(&info);
    if (status < 0) { err = "GXM smoke memory query failed"; return false; }
    // SDK sysmem.h uses signed counters; pressure can report a negative user
    // balance, which must not wrap into apparent gigabytes of free memory.
    sceClibPrintf("GXM memory %s: free user %d, CDRAM %d, contiguous %d bytes\n",
        phase, info.size_user, info.size_cdram, info.size_phycont);
    if (snapshot) *snapshot = info;
    return true;
}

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

bool run(rhi::GxmStreamPool pool, std::string& err) {
    SceKernelFreeMemorySizeInfo before{}, after{};
    if (!memory("before context", err, &before)) return false;
    sceClibPrintf("GXM clocks: CPU %d, bus %d, GPU %d MHz\n", scePowerGetArmClockFrequency(),
        scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());
    rhi::GpuOptions options;
    options.log = [](const std::string& line) { sceClibPrintf("%s\n", line.c_str()); };
    auto backend = rhi::create_gxm_diagnostic_backend(pool, options, err);
    if (!backend) return false;
    SceKernelFreeMemorySizeInfo active{};
    if (!memory("after context", err, &active)) return false;
    const auto contiguous_bytes = before.size_phycont - active.size_phycont;
    // Contiguous main backs 3 MiB fragment code, the existing 2 MiB vertex
    // ring, and DF32/S8 rounded to a kernel-accepted 2 MiB block.
    if (contiguous_bytes != 7 << 20) {
        err = "GXM shader/depth/vertex-ring contiguous-main reservation differs";
        return false;
    }
    sceClibPrintf("GXM active clocks: CPU %d, bus %d, GPU %d MHz\n", scePowerGetArmClockFrequency(),
        scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());
    rhi::FrameList initial;
    initial.begin_frame(0); initial.begin_pass({}, {}); initial.end_pass(); initial.present();
    if (!backend->execute(initial, err)) return false;
    uint8_t black[4]{};
    if (!backend->read_pixel(0, 0, black, err) || !backend->read_display_pixel(480, 272, black, err)) return false;
    if (black[0] || black[1] || black[2] || black[3] != 255) {
        err = "GXM initial back buffer is not opaque black"; return false;
    }
    const auto start = sceKernelGetProcessTimeWide();
    for (unsigned i = 1; i <= 120; ++i) {
        auto f = frame(i);
        if (!backend->execute(f, err)) return false;
        // The queue may immediately recycle the frame after execute returns.
        // Only the backend's mapped geometry can still be a GPU input.
        auto bytes = f.arena_bytes({0, static_cast<uint32_t>(f.arena().size())});
        std::memset(bytes, 0xA5, f.arena().size());
        f.reset();
        if (i % 3 != 0) continue;
        if (!backend->poison_completed_geometry(err)) return false;
        uint8_t rgba[4]{};
        if (!backend->read_pixel(320, 240, rgba, err)) return false;
        if (rgba[0] != ((i & 1) ? 255 : 0) || rgba[1] != ((i & 1) ? 0 : 255) || rgba[2] != 0 || rgba[3] != 255) {
            err = "GXM RHI pixel differs after frame and geometry recycling"; return false;
        }
        uint8_t display[4]{};
        if (!backend->read_display_pixel(480, 272, display, err)) return false;
        if (std::memcmp(rgba, display, 4) != 0) {
            err = "GXM display center differs from its source target"; return false;
        }
        if (!backend->read_display_pixel(0, 272, display, err)) return false;
        if (display[0] || display[1] || display[2] || display[3] != 255) {
            err = "GXM display pillarbox is not opaque black"; return false;
        }
    }
    // Asymmetric colors expose a vertically flipped render-to-texture pass.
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
    if (!backend->execute(quadrants, err)) return false;
    quadrants.reset();
    for (unsigned q = 0; q < 4; ++q) {
        uint8_t rgba[4]{};
        if (!backend->read_pixel((q & 1) ? 480 : 160, (q & 2) ? 360 : 120, rgba, err)) return false;
        if (std::memcmp(rgba, colors[q], 4) != 0) { err = "GXM target quadrant differs"; return false; }
        if (!backend->read_display_pixel((q & 1) ? 661 : 298, (q & 2) ? 408 : 136, rgba, err)) return false;
        if (std::memcmp(rgba, colors[q], 4) != 0) { err = "GXM displayed quadrant differs"; return false; }
    }
    // About the measured title's geometry-upload volume, with every supplied
    // vertex referenced. This checks streaming lifetimes, not game FPS or a
    // representative NV2A shader workload. One RHI pass remains one scene.
    {
        constexpr unsigned vertex_count = 7680, draw_count = 24;
        std::vector<float> vertices(vertex_count * 8);
        const float xy[4][2] = {{-1,-1},{1,-1},{-1,1},{1,1}};
        for (unsigned i = 0; i < vertex_count; ++i) {
            vertices[i * 8] = xy[i % 4][0]; vertices[i * 8 + 1] = xy[i % 4][1];
            vertices[i * 8 + 2] = .5f; vertices[i * 8 + 3] = 1;
            vertices[i * 8 + 7] = 1;
        }
        rhi::FrameList stress;
        stress.reserve(size_t(vertex_count) * 32 * draw_count, draw_count);
        stress.begin_frame(122); stress.begin_pass({}, {});
        auto draw = frame(1).draws()[0];
        draw.count = vertex_count;
        for (unsigned d = 0; d < draw_count; ++d) {
            for (unsigned i = 0; i < vertex_count; ++i) {
                vertices[i * 8 + 4] = (d & 1) ? 0.0f : 1.0f;
                vertices[i * 8 + 5] = (d & 1) ? 1.0f : 0.0f;
            }
            draw.vertices = stress.append(vertices.data(), vertices.size() * sizeof(float));
            stress.draw(draw);
        }
        stress.end_pass(); stress.present();
        if (!backend->execute(stress, err)) return false;
        std::memset(stress.arena_bytes({0, static_cast<uint32_t>(stress.arena().size())}), 0xA5, stress.arena().size());
        stress.reset();
        if (!backend->poison_completed_geometry(err)) return false;
        uint8_t rgba[4]{};
        if (!backend->read_pixel(320, 240, rgba, err) || !backend->read_display_pixel(480, 272, rgba, err)) return false;
        if (rgba[0] || rgba[1] != 255 || rgba[2] || rgba[3] != 255) {
            err = "GXM mid-scene stream recycling changed the final pixel"; return false;
        }
        sceClibPrintf("GXM streaming PASS: 6266880 vertex/index bytes, 184320 referenced vertices in one pass\n");
    }
    sceClibPrintf("GXM RHI %s PASS: 120 frames, indexed/non-indexed, 40 exact readbacks; %llu us (ownership check)\n",
        pool == rhi::GxmStreamPool::UncachedMain ? "UNCACHED_MAIN" : "CDRAM",
        static_cast<unsigned long long>(sceKernelGetProcessTimeWide() - start));
    sceClibPrintf("GXM display PASS: source/scan-out owners, black bars and four exact asymmetric quadrants\n");
    unsigned blend_frames = 0;
    if (!check_blends(*backend, blend_frames, err)) return false;
    unsigned texture_frames = 0;
    if (!check_textures(*backend, texture_frames, err)) return false;
    unsigned sampler_frames=0;
    if (!sampler_checks(*backend,sampler_frames,err)) return false;
    unsigned combiner_frames = 0;
    if (!combiner_checks(*backend, combiner_frames, err)) return false;
    unsigned state_frames = 0;
    if (!state_checks(*backend, state_frames, err)) return false;
    unsigned target_frames = 0;
    if (!target_checks(*backend, target_frames, err)) return false;
    unsigned line_frames = 0;
    if (!line_checks(*backend, line_frames, err)) return false;
    unsigned point_frames = 0;
    if (!point_checks(*backend, point_frames, err)) return false;
    unsigned resource_frames = 0;
    if (!resource_checks(*backend, resource_frames, err)) return false;
    unsigned fixed_frames = 0;
    if (!fixed_vertex_checks(*backend, fixed_frames, err)) return false;
    unsigned pretransformed_frames=0;
    if (!pretransformed_vertex_checks(*backend,pretransformed_frames,err)) return false;
    if (!memory("after textures", err)) return false;
    backend->report_statistics();
    backend.reset(); // Exercises context/program/memory/driver teardown twice.
    if (!memory("after teardown", err, &after)) return false;
    if (before.size_user != after.size_user || before.size_cdram != after.size_cdram ||
        before.size_phycont != after.size_phycont) {
        err = "GXM teardown did not restore the initial memory budget"; return false;
    }
    return true;
}
}

int main() {
    std::string err;
    const bool passed = run(rhi::GxmStreamPool::UncachedMain, err) && run(rhi::GxmStreamPool::Cdram, err) &&
        specialized_combiner_checks(rhi::GxmStreamPool::UncachedMain, err) &&
        specialized_combiner_checks(rhi::GxmStreamPool::Cdram, err);
    if (passed) sceClibPrintf("GXM RHI checks PASS: both pools, presentation, streaming, blend, texture and combiner references\n");
    if (!passed) sceClibPrintf("GXM RHI FAIL: %s\n", err.c_str());
    sceKernelExitProcess(passed ? 0 : 2);
    return passed ? 0 : 2;
}
