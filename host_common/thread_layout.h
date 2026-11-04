#pragma once
// Spec M18-D5: the thread layout, role by role. `--thread-layout m18` (PS Vita) places the game thread and the render
// thread on CPU0 and CPU1 in the per-CPU individual queues (64-127), the timer/DPC thread on CPU2 beside libgxm's
// display queue, and every other thread in the load-balanced common queue (128-191), the D3D recorder lowest of all.
// With CPU3 (`--cpu3`, where the kernel allows it) the timer/DPC thread and the recorder run on CPU3 instead.
// `default` keeps every thread where it was before M18, and is the only layout on a desktop.
#include <xplat/xplat.h>

#include <cstdint>
#include <string>

namespace host {

enum class ThreadLayout { Default, M18 };
// The start routine of the guest thread that runs the game's main loop 0x00013F80 (M18 profile §5: the XBE entry
// thread creates it and then waits), the host's knowledge of the game, as host_common/pacing/draw_tick.h's addresses
// are.
constexpr uint32_t kGameThreadStartRoutine = 0x00147FB4;
enum class ThreadRole { Game, Render, Dpc, Guest, Tick, Audio, Recorder, Draw, Split };

// The placement of a thread of `role` under `layout`, at the Xbox base-priority increment `increment` (the game and
// guest threads; the others ignore it). `game_cpu` (0 or 1) is the game thread's CPU, `--game-cpu`; the render thread
// takes the other. Spec M18-D5's table, row for row:
//   M18:     game 96 at Xbox NORMAL, 80 at HIGH, 64 at TIME_CRITICAL, 120 at LOW, on CPU game_cpu; render 96 on the
//            other of CPU0 and CPU1 (created at 160 and raised, render_start_placement); timer/DPC 112 on CPU2; other
//            guest threads 129, 140, 160, 180 on every CPU; tick 160; SDL audio 159; recorder 191 (not boosted);
//            the overlapped draw thread (spec M19-D2, D5) 96 on CPU2; the split worker (spec M25-D3) on CPU2, at 96 with
//            CPU3 (the timer/DPC thread is not there then) and at 120 without it (below the DPC thread's 112).
//   Default: what each thread had before M18: the guests' four levels as xplat maps them (191, 160, 112, 64) on every
//            CPU, the DPC thread at 112 unpinned, the render (process main) thread at 160, the tick thread at 160,
//            SDL's audio thread left where SDL puts it (priority 0, "leave it"), the recorder at 191 (128 boosted).
// A desktop uses only desktop_level: the Xbox levels as before M18, the recorder LOW (NORMAL boosted).
//   Overlap (`overlap_draw`, --draw-thread overlap, spec M19-D5), the M18 layout with two rows changed: the draw thread
//   alone on CPU2 at 96, and the timer/DPC thread on the game thread's CPU at 72, above the game thread's 96.
//   CPU3 (`cpu3`, --cpu3, spec M18-D5's CPU3 amendment; the kernel must let the application use CPU3), the M18 layout
//   with two rows changed, overlap or not: the timer/DPC thread 112 on CPU3 and the recorder 191 on CPU3.
xplat_placement placement_of(ThreadRole role, ThreadLayout layout, int game_cpu, int32_t increment,
                             bool overlap_draw = false, bool cpu3 = false);
// The recorder while the front waits on it or it holds the FrameQueue's lock (spec M18-D4.6): under m18 (the Vita) its
// own placement, 191 (on CPU3 with `cpu3`), since plan Task T4.6's device runs; at the default layout 128, the common
// queue's top (a desktop raises it from LOW to NORMAL).
xplat_placement recorder_boosted_placement(ThreadLayout layout, bool cpu3 = false);
// The recorder pinned to `cpu` (0-3, --recorder-cpu): its own priority, 191, on that CPU alone. CPU3's bit is VitaSDK's
// SCE_KERNEL_CPU_MASK_SYSTEM (psp2/kernel/cpu.h).
xplat_placement recorder_pinned_placement(int cpu);
// The render thread's placement when `main` creates it on the Vita: the render row's CPU, at 160 until it raises itself
// (spec M18-D5, "The render thread").
xplat_placement render_start_placement(ThreadLayout layout, int game_cpu);

// Gives xkrnl the layout's placement policy for its threads (the game thread by `game_start_routine`): none for
// Default, which leaves the kernel's own creation as before M18. Before the guest starts.
void install_thread_layout(ThreadLayout layout, int game_cpu, uint32_t game_start_routine, bool overlap_draw = false,
                           bool cpu3 = false);

// The queue a Vita priority runs in: "individual" for 64-127, "common" for 128-191 (the scheduler, M18 facts §7).
const char* queue_of(int priority);
// The thread log's line (spec M18-D10): "thread <name>: priority <p>, cpus 0x<mask>, queue <individual|common>".
std::string format_thread_line(const char* name, int priority, uint32_t cpu_mask);

}  // namespace host
