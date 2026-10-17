// The GXM device fixtures (spec M17-D15.3; plan Task 31): synthetic FrameLists through the product's gxm renderer
// (rhi::create_gxm_renderer) on the device, read back through the renderer's test-only read-back (smoke_renderer.h). No
// game data and no vitaGL.
//
// The renderer needs a program bank holding every program these frames use, at ux0:data/jsrf/gxm-smoke-bank.bin (a bank of
// its own, so the game's is untouched). The bank is read in strict mode: the first missing key fails the fixture, and the
// keys that are missing are in ux0:data/jsrf/gxm-smoke-misses.txt. README, "The GXM device fixtures", says what is still
// to be done to make that bank.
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
#include "smoke_renderer.h"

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

// The frame's bytes are the renderer's to copy: erase them as soon as execute returns, as a queue that recycles the frame
// would (spec M17-D5: the frame slots hold the copies).
void erase(rhi::FrameList& f) {
    if (!f.arena().empty())
        std::memset(f.arena_bytes({0, static_cast<uint32_t>(f.arena().size())}), 0xA5, f.arena().size());
    f.reset();
}

bool run(std::string& err) {
    sceClibPrintf("GXM clocks: CPU %d, bus %d, GPU %d MHz\n", scePowerGetArmClockFrequency(),
        scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());
    rhi::GpuOptions options;
    options.log = [](const std::string& line) { sceClibPrintf("%s\n", line.c_str()); };
    options.gxm_bank_path = "ux0:data/jsrf/gxm-smoke-bank.bin";
    options.gxm_miss_path = "ux0:data/jsrf/gxm-smoke-misses.txt";
    options.gxm_strict_bank = true;
    // The read-back needs the probe buffer; listing a frame that is never reached creates it without probing anything.
    options.probe_frames = {~uint64_t(0)};
    auto created = rhi::create_gxm_renderer(nullptr, options, err);
    if (!created) return false;
    SmokeRenderer backend(std::move(created));
    if (!memory("after renderer", err)) return false;
    sceClibPrintf("GXM active clocks: CPU %d, bus %d, GPU %d MHz\n", scePowerGetArmClockFrequency(),
        scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());

    // First use: a pass that clears nothing shows opaque black (M17-D4a), never the CDRAM's old contents.
    rhi::FrameList initial;
    initial.begin_frame(0); initial.begin_pass({}, {}); initial.end_pass(); initial.present();
    if (!backend.execute(initial, err)) return false;
    uint8_t black[4]{};
    if (!backend.read_pixel(0, 0, black, err)) return false;
    if (black[0] || black[1] || black[2] || black[3] != 255) {
        err = "GXM initial back buffer is not opaque black"; return false;
    }
    const auto start = sceKernelGetProcessTimeWide();
    for (unsigned i = 1; i <= 120; ++i) {
        auto f = frame(i);
        if (!backend.execute(f, err)) return false;
        erase(f);
        if (i % 3 != 0) continue;
        uint8_t rgba[4]{};
        if (!backend.read_pixel(320, 240, rgba, err)) return false;
        if (rgba[0] != ((i & 1) ? 255 : 0) || rgba[1] != ((i & 1) ? 0 : 255) || rgba[2] != 0 || rgba[3] != 255) {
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
        if (std::memcmp(rgba, colors[q], 4) != 0) { err = "GXM quadrant differs"; return false; }
    }
    // About the measured title's geometry-upload volume, with every supplied
    // vertex referenced: 6 MiB of vertex runs in one pass, which has to fit a frame slot.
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
        if (!backend.execute(stress, err)) return false;
        erase(stress);
        uint8_t rgba[4]{};
        if (!backend.read_pixel(320, 240, rgba, err)) return false;
        if (rgba[0] || rgba[1] != 255 || rgba[2] || rgba[3] != 255) {
            err = "GXM streaming changed the final pixel"; return false;
        }
        sceClibPrintf("GXM streaming PASS: 6266880 vertex/index bytes, 184320 referenced vertices in one pass\n");
    }
    sceClibPrintf("GXM RHI PASS: 120 frames, indexed/non-indexed, 40 exact readbacks; %llu us (ownership check)\n",
        static_cast<unsigned long long>(sceKernelGetProcessTimeWide() - start));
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
    if (!memory("after checks", err)) return false;
    backend.report_statistics();
    return true;
}
}

int main() {
    std::string err;
    SceKernelFreeMemorySizeInfo before{}, after{};
    const bool measured = memory("start", err, &before);
    const bool passed = measured && run(err);   // the renderer is gone when run() returns
    if (passed) {
        // Teardown has to give back every byte the renderer took.
        if (!memory("after teardown", err, &after) || before.size_user != after.size_user ||
            before.size_cdram != after.size_cdram || before.size_phycont != after.size_phycont) {
            sceClibPrintf("GXM RHI FAIL: %s\n", err.empty() ? "teardown did not restore the initial memory budget" : err.c_str());
            sceKernelExitProcess(2);
            return 2;
        }
        sceClibPrintf("GXM RHI checks PASS: presentation, streaming, blend, texture, sampler, state, target, line, point, "
                      "resource, vertex and combiner references through the product renderer\n");
        sceKernelExitProcess(0);
        return 0;
    }
    sceClibPrintf("GXM RHI FAIL: %s\n", err.c_str());
    sceKernelExitProcess(2);
    return 2;
}
