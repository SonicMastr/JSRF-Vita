#pragma once
// M17 device initialization and teardown (spec M17-D2, D3, D4, D13, D14; plan Task 26). Vita only.
//
// create_device() brings libgxm up in the SDK's order and holds every GPU pool the renderer will ever use before the
// guest block's threads start; destroy_device() takes it down in the SDK's reverse order. The pools and their sizes are
// budget.h's; this file allocates them, maps each exactly once, and builds the objects on top (context, shader patcher,
// render targets, display buffers and their sync objects, surfaces).
//
// Nothing else allocates GPU memory: scenes (Task 29), draws (Task 30) and the display (Task 27) take a Device&.
#include <functional>
#include <string>
#include <vector>

#include <rhi/rhi.h>

#include "gxm/m17/budget.h"
#include "gxm/m17/vita/device.h"

namespace rhi::gxm::m17::vita {

#if defined(JSRF_ENABLE_RAZOR)
constexpr bool kRazorBuild = true;    // xplat built with JSRF_VITA_RAZOR (libs/xplat/CMakeLists.txt)
#else
constexpr bool kRazorBuild = false;
#endif
// What this build captures under Razor (razor_vita.h): GPU timings with JSRF_VITA_RAZOR_GPU_TRACE, which xplat passes
// on as JSRF_RAZOR_GPU_TRACE, else CPU traces in a Razor build.
#if defined(JSRF_ENABLE_RAZOR) && defined(JSRF_RAZOR_GPU_TRACE)
constexpr RazorCapture kRazorCapture = RazorCapture::gpu_timing;
#elif defined(JSRF_ENABLE_RAZOR)
constexpr RazorCapture kRazorCapture = RazorCapture::cpu;
#else
constexpr RazorCapture kRazorCapture = RazorCapture::none;
#endif

struct DeviceOptions {
    BudgetOptions budget;
    // The host's frame arenas (spec M17-D5a; GpuOptions::frame_arenas), mapped READ once, after every pool the device
    // allocates: "gxm memory: frame-arena-<i> uncached-main read <bytes>". The budget lists them from here (its own
    // frame_arena_bytes is filled from these).
    std::vector<ArenaBlock> frame_arenas;
    // The guest block resident vertex runs lie in (spec M18-D4.11; GpuOptions::resident_memory), mapped READ after the
    // frame arenas: "gxm memory: resident guest memory read <bytes>". Not a pool of the budget: the host owns it and
    // the GPU only reads it. data null: none.
    ArenaBlock resident_memory;
    // displayQueueMaxPendingCount: 3 until the depth trial, then 3 or 4 (--gxm-display-queue, spec M17-D13, D22).
    uint32_t display_queue_depth = 3;
    // The Razor contract (M17-D2). A test can force it either way; the default follows the build.
    bool razor = kRazorBuild;
    // libperf's start and stop (xplat::profile_initialize / profile_shutdown). Left null in a CPU-capture Razor build
    // they default to xplat's; a GPU-timing build and a build without Razor never call them (choose_profile_hooks).
    int (*profile_start)() = nullptr;
    void (*profile_stop)() = nullptr;
    // Razor's CPU frame boundary (xplat::profile_frame, sceRazorCpuSync), run once a displayed frame under Razor before
    // the heartbeat: a Razor CPU capture stops only at that call (M18 T6.0). Defaults like the two above, so a
    // GPU-timing build makes no CPU frame sync.
    void (*profile_frame)() = nullptr;
    // One line per call: the "gxm memory:" lines. Default: stderr.
    std::function<void(const std::string&)> log;
};

// Builds the device, in this order (SDK guide 3.1-3.8 and spec M17-D2):
//   1. the Razor modules and libperf, when options.razor;
//   2. sceGxmInitialize (flag 0x00020000, spec M17-D14; the display queue callback of display_vita.h; the 16 MiB
//      parameter buffer) and the notification word;
//   3. the budget (render-target driver sizes are asked from libgxm), checked against 112 MiB of CDRAM and 26 MiB of
//      contiguous memory, then each pool allocated and mapped once, logging "gxm memory: <pool> <kind> <mapping> <bytes>";
//   4. the context with its rings (the W clamp and two-sided state are per scene: DrawEmitter::scene_began, spec M17-D4);
//   5. the shader patcher over its three pools;
//   6. the back buffer's colour and DF32_S8 surfaces, the display buffers (zeroed once) with their surfaces and sync
//      objects, the sequential index buffer, the texture arena with its constant prefix, the frame slots, and one render
//      target per size over unmapped, 1 MiB-rounded driver memory;
//   7. the host's frame arenas mapped READ, each block whole (spec M17-D5a);
//   8. the line "gxm memory: free user <n>, cdram <n>, contiguous <n>".
// On a failure everything created so far is destroyed (Razor modules included) and `err` names the pool or call.
// No sceGxmFinish runs here: nothing has been submitted.
bool create_device(Device& device, const DeviceOptions& options, std::string& err);

// The memory create_device fills once, before the first frame, and nothing else writes (the single owner of these bytes):
// the sequential index buffer 0..63,999 (spec M17-D5; a 16-bit GXM index must be below 64,000, see geometry_plan.h), the whole
// constant prefix of the texture arena (static_data.h: fill_arena_prefix) and the zero guard that ends each frame slot
// (slot_ring.h: kSlotGuardBytes). create_device calls it after allocating the pools; it is public so a test fixture that
// builds a Device by hand can do exactly the same. DrawEmitter::initialize only checks the result.
void write_static_memory(Device& device);

// Makes the GPU idle: sceGxmFinish (the only one, spec M17-D2), the display queue drained, scan-out stopped. A program
// the shader patcher made may be released only after this and once it is unbound (SDK graphics guide 4.6 and 11.3), so
// the renderer calls it before it releases its programs; destroy_device calls it too and it then does nothing a second
// time. The caller has no scene open. Safe on a partly built or empty device.
void finish_device(Device& device);

// Tears the device down in the SDK's order: finish_device (sceGxmFinish, the display queue drained, scan-out
// stopped), sync objects destroyed, the shader patcher destroyed, the render targets destroyed and their driver memory
// freed, the context destroyed, every pool unmapped and freed, sceGxmTerminate, then the Razor modules unloaded. The
// caller has released every program it made with the patcher and has no scene open. Safe on a partly built or empty
// device, and on a device already destroyed.
void destroy_device(Device& device);

}  // namespace rhi::gxm::m17::vita
