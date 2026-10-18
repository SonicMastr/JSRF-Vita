// The GXM device fixtures (spec M17-D15.3; plan Task 31): synthetic FrameLists through the product's gxm renderer
// (rhi::create_gxm_renderer) on the device, read back through the renderer's test-only read-back (smoke_renderer.h). No
// game data and no vitaGL.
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
#include <string>
#include <rhi/gxm_renderer.h>
#include "fixture_suite.h"
#include "smoke_log.h"
#include "smoke_renderer.h"

// The checks allocate on the newlib heap what the game's frame queue would: the streaming frame alone reserves a
// 5,898,240-byte FrameList arena (fixture_suite.cpp) while the cached 640x480 read-back image (1,228,800 bytes) is held
// and a second one is read. 8 MiB threw std::bad_alloc before the streaming check on the devkit (2026-10-17), so the app
// takes 32 MiB, half the game's heap (host_native/vita/budget.h, kHeapBytes); the app starts with ~519 MB free user RAM.
unsigned int _newlib_heap_size_user = 32u << 20;
// VitaSDK's main-thread startup override, as used by host_native/vita/budget.cpp.
unsigned int sceUserMainThreadStackSize = 512u << 10;

namespace {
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
    auto created = rhi::create_gxm_renderer(nullptr, options, err);
    if (!created) return false;
    SmokeRenderer backend(std::move(created));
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
                      "resource, fixed, pre-transformed and NV2A vertex and combiner references through the product "
                      "renderer\n");
        sceKernelExitProcess(0);
        return 0;
    }
    sceClibPrintf("GXM RHI FAIL: %s\n", err.c_str());
    sceKernelExitProcess(2);
    return 2;
}
