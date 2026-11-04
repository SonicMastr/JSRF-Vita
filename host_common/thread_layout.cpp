#include "thread_layout.h"

#include <xkrnl/thread_layout.h>

#include <atomic>
#include <cstdio>

namespace host {
namespace {

// SCE_KERNEL_CPU_MASK_USER_0 (VitaSDK psp2/kernel/cpu.h): CPU n is this bit shifted left by n. CPU2 is the one
// libgxm's display queue runs on (M17-D14). CPU3's bit is SCE_KERNEL_CPU_MASK_SYSTEM: the system's core, which a stock
// kernel refuses to an application and a kernel plugin (CapUnlocker) opens (spec M18-D5, the CPU3 amendment).
constexpr uint32_t kCpuMaskUser0 = 0x00010000;
constexpr uint32_t cpu_mask(int cpu) { return kCpuMaskUser0 << cpu; }

// xkrnl's mapping of an Xbox increment onto xplat's four levels (libs/xkrnl/src/thread_layout.cpp host_priority):
// TIME_CRITICAL at 15 and up, HIGH at 2 and up, LOW at -2 and below, NORMAL between.
xplat_priority level_of(int32_t increment) {
    if (increment >= 15) return XPLAT_PRIORITY_TIME_CRITICAL;
    if (increment >= 2) return XPLAT_PRIORITY_HIGH;
    if (increment <= -2) return XPLAT_PRIORITY_LOW;
    return XPLAT_PRIORITY_NORMAL;
}

// SDL's Vita values for the levels (external/SDL/src/thread/vita/SDL_systhread.c:40-43), xplat_thread_set_priority's.
int sdl_vita_priority(xplat_priority level) {
    switch (level) {
        case XPLAT_PRIORITY_LOW: return 191;
        case XPLAT_PRIORITY_NORMAL: return 160;
        case XPLAT_PRIORITY_HIGH: return 112;
        case XPLAT_PRIORITY_TIME_CRITICAL: return 64;
    }
    return 160;
}

xplat_placement make(int priority, uint32_t mask, xplat_priority level) {
    xplat_placement p{};
    p.vita_priority = priority;
    p.vita_cpu_mask = mask;
    p.desktop_level = level;
    return p;
}

// The other of CPU0 and CPU1.
int render_cpu(int game_cpu) { return game_cpu == 0 ? 1 : 0; }

// install_thread_layout's choice, for the policy xkrnl calls on any thread.
std::atomic<int> g_layout{int(ThreadLayout::Default)};
std::atomic<int> g_game_cpu{0};
std::atomic<bool> g_overlap{false};
std::atomic<bool> g_cpu3{false};

xplat_placement kernel_policy(xkrnl::HostThreadRole role, int32_t increment) {
    const auto layout = ThreadLayout(g_layout.load(std::memory_order_relaxed));
    const int game_cpu = g_game_cpu.load(std::memory_order_relaxed);
    const bool overlap = g_overlap.load(std::memory_order_relaxed);
    const bool cpu3 = g_cpu3.load(std::memory_order_relaxed);
    switch (role) {
        case xkrnl::HostThreadRole::Game: return placement_of(ThreadRole::Game, layout, game_cpu, increment, overlap, cpu3);
        case xkrnl::HostThreadRole::Guest: return placement_of(ThreadRole::Guest, layout, game_cpu, increment, overlap, cpu3);
        case xkrnl::HostThreadRole::Dpc: return placement_of(ThreadRole::Dpc, layout, game_cpu, increment, overlap, cpu3);
        case xkrnl::HostThreadRole::Tick: return placement_of(ThreadRole::Tick, layout, game_cpu, increment, overlap, cpu3);
        case xkrnl::HostThreadRole::Draw: return placement_of(ThreadRole::Draw, layout, game_cpu, increment, overlap, cpu3);
    }
    return placement_of(ThreadRole::Guest, layout, game_cpu, increment, overlap, cpu3);
}

}  // namespace

xplat_placement placement_of(ThreadRole role, ThreadLayout layout, int game_cpu, int32_t increment,
                             bool overlap_draw, bool cpu3) {
    const xplat_priority level = level_of(increment);
    if (layout == ThreadLayout::Default) {
        switch (role) {
            case ThreadRole::Game:
            case ThreadRole::Guest:
            case ThreadRole::Draw:
            case ThreadRole::Split: return make(sdl_vita_priority(level), 0, level);
            case ThreadRole::Render: return make(160, 0, XPLAT_PRIORITY_NORMAL);
            case ThreadRole::Dpc: return make(112, 0, XPLAT_PRIORITY_HIGH);
            case ThreadRole::Tick: return make(160, 0, XPLAT_PRIORITY_NORMAL);
            case ThreadRole::Audio: return make(0, 0, XPLAT_PRIORITY_NORMAL);
            case ThreadRole::Recorder: return make(191, 0, XPLAT_PRIORITY_LOW);
        }
    }
    switch (role) {
        case ThreadRole::Game: {
            // Individual queue, pinned: NORMAL 96, HIGH 80, TIME_CRITICAL 64 (inside CRI's lock), LOW 120.
            const int priority = level == XPLAT_PRIORITY_TIME_CRITICAL ? 64
                               : level == XPLAT_PRIORITY_HIGH          ? 80
                               : level == XPLAT_PRIORITY_LOW           ? 120
                                                                       : 96;
            return make(priority, cpu_mask(game_cpu), level);
        }
        case ThreadRole::Render: return make(96, cpu_mask(render_cpu(game_cpu)), XPLAT_PRIORITY_NORMAL);
        case ThreadRole::Dpc:
            // CPU3 (spec M18-D5, the CPU3 amendment): the timer/DPC thread moves to the fourth core, at its 112, in
            // both modes, as MH3 runs its display callback there (m18-mh3 notes): CPU2 stays the draw thread's alone
            // under overlap, and the vblank callback and the mix clock no longer preempt the update on the game's CPU.
            if (cpu3) return make(112, cpu_mask(3), XPLAT_PRIORITY_HIGH);
            // Overlap (spec M19-D5): CPU2 belongs to the draw thread, so the timer/DPC thread (vblank callback, the
            // audio mix clock) moves to the game thread's CPU at 72: a lower number than the game thread's NORMAL 96
            // and LOW 120, and than its HIGH 80, so the mix clock's DPCs preempt the update as they preempted the
            // draw on CPU2; only the game thread's TIME_CRITICAL 64 (inside CRI's lock, short) is above it.
            if (overlap_draw) return make(72, cpu_mask(game_cpu), XPLAT_PRIORITY_HIGH);
            return make(112, cpu_mask(2), XPLAT_PRIORITY_HIGH);
        case ThreadRole::Draw:
            // Overlap (spec M19-D5): the draw thread alone on CPU2, at the game thread's class (96): the session s8
            // run (draw thread at 120 sharing CPU2 with the DPC thread at 112) lost 5.5 ms a frame to the DPC thread's
            // preemptions and left core 2 at 97%. Only libgxm's display queue (64, 0.3 ms) is above it now.
            return make(96, cpu_mask(2), XPLAT_PRIORITY_NORMAL);
        case ThreadRole::Split:
            // Spec M25-D3: the split worker runs the second half of an update run while the game thread runs the first,
            // on CPU2, idle about 40 ms a frame on the title (s77). With CPU3 the timer/DPC thread is not there, so it
            // takes the game thread's class (96); without CPU3 it stays below the DPC thread (112), whose vblank
            // callback and mix clock must not wait for a half.
            return make(cpu3 ? 96 : 120, cpu_mask(2), XPLAT_PRIORITY_NORMAL);
        case ThreadRole::Guest: {
            // The common queue: TIME_CRITICAL 129, HIGH 140, NORMAL 160, LOW 180 (LOW was 191, the recorder's).
            const int priority = level == XPLAT_PRIORITY_TIME_CRITICAL ? 129
                               : level == XPLAT_PRIORITY_HIGH          ? 140
                               : level == XPLAT_PRIORITY_LOW           ? 180
                                                                       : 160;
            return make(priority, 0, level);
        }
        case ThreadRole::Tick: return make(160, 0, XPLAT_PRIORITY_NORMAL);
        case ThreadRole::Audio: return make(159, 0, XPLAT_PRIORITY_NORMAL);
        case ThreadRole::Recorder:
            // CPU3: the D3D recorder (the back, spec M18-D4) on the fourth core at its own 191, below the DPC thread,
            // instead of taking CPU0-2's idle time from the game, render and draw threads. It never spins there
            // (run_measurements.cpp): the system's network stack runs on CPU3 (m18-mh3 notes, "Core 3 needs
            // CapUnlocker").
            if (cpu3) return make(191, cpu_mask(3), XPLAT_PRIORITY_LOW);
            return make(191, 0, XPLAT_PRIORITY_LOW);
    }
    return make(160, 0, XPLAT_PRIORITY_NORMAL);
}

xplat_placement recorder_boosted_placement(ThreadLayout layout, bool cpu3) {
    // Plan Task T4.6 (notes/2026-10-19-m18-t4-device.md): on the Vita a recorder raised to 128 while the game thread
    // waited made the mix clock's DPC late (to 11.75 ms) and stretched the ADX server's wake-ups (to 45 ms); left at
    // its own 191 it kept both inside base's with the same frame rates. So under m18 its boosted placement is its own.
    if (layout == ThreadLayout::M18) return placement_of(ThreadRole::Recorder, layout, 0, 0, false, cpu3);
    return make(128, 0, XPLAT_PRIORITY_NORMAL);
}

xplat_placement recorder_pinned_placement(int cpu) {
    return make(191, cpu_mask(cpu), XPLAT_PRIORITY_LOW);
}

xplat_placement render_start_placement(ThreadLayout layout, int game_cpu) {
    if (layout == ThreadLayout::Default) return make(160, 0, XPLAT_PRIORITY_NORMAL);
    return make(160, cpu_mask(render_cpu(game_cpu)), XPLAT_PRIORITY_NORMAL);
}

void install_thread_layout(ThreadLayout layout, int game_cpu, uint32_t game_start_routine, bool overlap_draw,
                           bool cpu3) {
    g_overlap.store(overlap_draw, std::memory_order_relaxed);
    g_cpu3.store(cpu3, std::memory_order_relaxed);
    g_layout.store(int(layout), std::memory_order_relaxed);
    g_game_cpu.store(game_cpu, std::memory_order_relaxed);
    // Default leaves xkrnl's own creation (the creator's priority, every CPU) exactly as before M18.
    xkrnl::set_placement_policy(layout == ThreadLayout::Default ? nullptr : &kernel_policy, game_start_routine);
}

const char* queue_of(int priority) {
    return priority >= 64 && priority <= 127 ? "individual" : "common";
}

std::string format_thread_line(const char* name, int priority, uint32_t cpu_mask) {
    char line[160];
    std::snprintf(line, sizeof line, "thread %s: priority %d, cpus 0x%08X, queue %s", name, priority,
                  unsigned(cpu_mask), queue_of(priority));
    return line;
}

}  // namespace host
