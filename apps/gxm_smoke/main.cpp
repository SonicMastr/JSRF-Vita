// The GXM device fixtures (spec M17-D15.3; plan Task 31): synthetic FrameLists through the product's gxm renderer
// (rhi::create_gxm_renderer) on the device, read back through the renderer's test-only read-back (smoke_renderer.h). No
// game data and no vitaGL.
//
// The frames run as the game's do, from frame arenas the renderer draws their vertex and index runs from in place (spec
// M17-D5a; frame_arenas.h): three 8 MiB uncached memblocks, allocated here as the Vita host allocates them.
//
// The renderer needs a program bank holding every program these frames use, at ux0:data/jsrf/gxm-smoke-bank.bin (a bank of
// its own, so the game's is untouched). The bank is read in strict mode: the first missing key fails the fixture, and the
// keys that are missing are in ux0:data/jsrf/gxm-smoke-misses.txt. The frames are fixture_suite.cpp's, which the PC key
// collector (collect_main.cpp, gxm_smoke_collect) runs as well; README, "The GXM device fixtures", says how the bank is built.
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>
#include <malloc.h>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <rhi/gxm_renderer.h>
#include "fixture_suite.h"
#include "frame_arena_plan.h"
#include "smoke_log.h"
#include "smoke_renderer.h"
#include "vita/budget.h"

// The checks allocate on the newlib heap what the game's frame queue would: the heavy streaming frame alone reserves a
// 5,898,240-byte FrameList arena (streaming_frames.cpp) while the cached 640x480 read-back image (1,228,800 bytes) is held
// and a second one is read (the copies the renderer draws are in the frame arenas, outside the heap). 8 MiB threw
// std::bad_alloc before the streaming check on the devkit (2026-10-17), so the app takes 32 MiB (the game's heap is 40
// MiB: host_native/vita/budget.h, kHeapBytes); the app starts with ~519 MB free user RAM.
unsigned int _newlib_heap_size_user = 32u << 20;
// VitaSDK's main-thread startup override, as used by host_native/vita/budget.cpp.
unsigned int sceUserMainThreadStackSize = 512u << 10;

namespace {
// The game's frame arenas under --renderer gxm (host_native/boot.cpp, vita/frame_arenas.cpp; spec M17-D5a item 1): one
// USER_RW_UNCACHE memblock of vita::kRecordingArenaMib MiB for each of the queue's three recordings, the last 4 KiB page
// of each the GPU's overfetch guard, zeroed once. The game never frees them; the app does, after the renderer that
// mapped them is gone, so that teardown gives back every byte.
struct FrameArenas {
    std::vector<SceUID> uids;
    std::vector<rhi::ArenaBlock> blocks;
    FrameArenas() = default;
    FrameArenas(const FrameArenas&) = delete;
    FrameArenas& operator=(const FrameArenas&) = delete;
    ~FrameArenas() {
        for (const SceUID uid : uids) sceKernelFreeMemBlock(uid);
    }
};

bool allocate_frame_arenas(FrameArenas& arenas, std::string& err) {
    host::FrameArenaRequest request;
    request.vita = true;
    request.renderer = host::FrameArenaRenderer::Gxm;
    request.recording_budget = 3;   // host_native/boot.cpp's kDefaultRecordingBudget on the Vita
    request.arena_mib = host::native_host::vita::kRecordingArenaMib;
    const host::FrameArenaPlan plan = host::plan_frame_arenas(request);
    if (plan.blocks == 0 || !plan.uncached) {
        err = "GXM smoke: the frame arena plan has no uncached blocks";
        return false;
    }
    for (uint32_t i = 0; i < plan.blocks; ++i) {
        const SceUID uid =
            sceKernelAllocMemBlock("jsrf-smoke-frame-arena", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, plan.block_bytes,
                                   nullptr);
        if (uid < 0) {
            err = "GXM smoke: cannot allocate frame arena " + std::to_string(i);
            return false;
        }
        arenas.uids.push_back(uid);
        void* base = nullptr;
        if (sceKernelGetMemBlockBase(uid, &base) < 0) {
            err = "GXM smoke: no base for frame arena " + std::to_string(i);
            return false;
        }
        uint8_t* data = static_cast<uint8_t*>(base);
        std::memset(data + plan.arena_bytes(), 0, plan.guard_bytes);   // the GPU may read into it, never a recording
        arenas.blocks.push_back(rhi::ArenaBlock{data, plan.arena_bytes(), plan.guard_bytes});
    }
    sceClibPrintf("GXM frame arenas: %u x %u bytes USER_RW_UNCACHE (arena %u, guard %u), drawn in place\n",
        unsigned(plan.blocks), unsigned(plan.block_bytes), unsigned(plan.arena_bytes()), unsigned(plan.guard_bytes));
    return true;
}

bool memory(const char* phase, std::string& err, SceKernelFreeMemorySizeInfo* snapshot = nullptr) {
    SceKernelFreeMemorySizeInfo info{}; info.size = sizeof info;
    const int status = sceKernelGetFreeMemorySize(&info);
    if (status < 0) { err = "GXM smoke memory query failed"; return false; }
    // SDK sysmem.h uses signed counters; pressure can report a negative user
    // balance, which must not wrap into apparent gigabytes of free memory.
    // newlib's own view of the heap above (mallinfo: arena = bytes taken from the heap block, uordblks = in use), so a
    // run shows how close the checks come to _newlib_heap_size_user.
    const struct mallinfo heap = mallinfo();
    sceClibPrintf("GXM memory %s: free user %d, CDRAM %d, contiguous %d bytes; heap arena %u, in use %u\n",
        phase, info.size_user, info.size_cdram, info.size_phycont, unsigned(heap.arena), unsigned(heap.uordblks));
    if (snapshot) *snapshot = info;
    return true;
}

// VitaSDK's newlib reads no C99 length modifier: before xplat wrapped its formatters (libs/xplat/src/vita/printf_wrap.cpp)
// "%zu" printed "zu" and took no argument, so a later conversion read the one before it ("GXM frame slots: a frame needs
// zu bytes" on the devkit). The renderer's messages and every log line format through those wrappers.
bool printf_check(std::string& err) {
    char text[64];
    std::snprintf(text, sizeof text, "%zu %jd %td %s", size_t(5898240), intmax_t(-1), ptrdiff_t(-2), "ok");
    if (std::strcmp(text, "5898240 -1 -2 ok") != 0) {
        err = std::string("newlib printed '") + text + "' for \"%zu %jd %td %s\" (5898240, -1, -2, ok): the C99 "
              "formatter wrappers are not linked";
        return false;
    }
    smoke_log("GXM printf PASS: \"%%zu %%jd %%td %%s\" prints \"%s\"\n", text);
    return true;
}

bool run(std::string& err) {
    sceClibPrintf("GXM clocks: CPU %d, bus %d, GPU %d MHz\n", scePowerGetArmClockFrequency(),
        scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());
    rhi::GpuOptions options;
    options.log = [](const std::string& line) { sceClibPrintf("%s\n", line.c_str()); };
    options.gxm_bank_path = "ux0:data/jsrf/gxm-smoke-bank.bin";
    options.gxm_miss_path = "ux0:data/jsrf/gxm-smoke-misses.txt";
    options.gxm_strict_bank = true;
    // The fixtures' own census: they patch every combiner case (155 bank keys) and blend they check, far past the game's
    // 25 fragment programs a route (the default budget of 64 failed at the second combiner case on the devkit). The whole
    // suite patched 43 vertex and 222 fragment programs on the devkit (2026-10-17), 59,144 bytes of the 4 MiB fragment
    // USSE pool (M17-D3); the budgets add about 45% for fixtures to come. The NV2A family (nv2a_vertex_checks.cpp)
    // brought the vertex programs past 64 on the devkit (2026-10-18: the 65th failed the run, with 48 patched before the
    // family), so the vertex budget is the game's 96.
    options.gxm_patched_vertex_programs = 96;
    options.gxm_patched_fragment_programs = 320;
    // The read-back needs the probe buffer; listing a frame that is never reached creates it without probing anything.
    options.probe_frames = {~uint64_t(0)};
    // Declared before the renderer, so that they outlive it: it maps them when it creates its device.
    FrameArenas arenas;
    if (!allocate_frame_arenas(arenas, err)) return false;
    options.frame_arenas = arenas.blocks;
    auto created = rhi::create_gxm_renderer(nullptr, options, err);
    if (!created) return false;
    SmokeRenderer backend(std::move(created), SmokeRenderer::Mode::Device, arenas.blocks);
    if (!memory("after renderer", err)) return false;
    sceClibPrintf("GXM active clocks: CPU %d, bus %d, GPU %d MHz\n", scePowerGetArmClockFrequency(),
        scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());

    // Every frame of every check family, on the product's renderer (fixture_suite.cpp is shared with the key collector).
    if (!run_fixture_suite(backend, err)) return false;
    if (!memory("after checks", err)) return false;
    backend.report_statistics();
    return true;
}
}

int main() {
    set_smoke_log_sink([](const char* line) { sceClibPrintf("%s", line); });
    std::string err;
    SceKernelFreeMemorySizeInfo before{}, after{};
    const bool measured = printf_check(err) && memory("start", err, &before);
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
                      "resource, fixed, pre-transformed and NV2A vertex and combiner references through the product "
                      "renderer\n");
        sceKernelExitProcess(0);
        return 0;
    }
    sceClibPrintf("GXM RHI FAIL: %s\n", err.c_str());
    sceKernelExitProcess(2);
    return 2;
}
