// Spec M18-D5's thread layout table, row for row, for both layouts and both game CPUs; and the thread log's line.
#include <doctest/doctest.h>

#include <xkrnl/thread_layout.h>

#include <string>

#include "host_threads.h"   // libs/xkrnl/src: what the kernel was given
#include "thread_layout.h"

using host::ThreadLayout;
using host::ThreadRole;

namespace {

constexpr uint32_t kCpu0 = 0x10000, kCpu1 = 0x20000, kCpu2 = 0x40000;   // SCE_KERNEL_CPU_MASK_USER_0 << n

struct Expect {
    int priority;
    uint32_t mask;
    xplat_priority level;
};

void check(ThreadRole role, ThreadLayout layout, int game_cpu, int32_t increment, Expect e) {
    const xplat_placement p = host::placement_of(role, layout, game_cpu, increment);
    INFO("role " << int(role) << ", layout " << int(layout) << ", game cpu " << game_cpu << ", increment " << increment);
    CHECK(p.vita_priority == e.priority);
    CHECK(p.vita_cpu_mask == e.mask);
    CHECK(p.desktop_level == e.level);
}

}  // namespace

TEST_CASE("M18-D5: the m18 layout places every role as the spec's table says") {
    for (const int g : {0, 1}) {
        const uint32_t game = g == 0 ? kCpu0 : kCpu1, render = g == 0 ? kCpu1 : kCpu0;
        // The game thread: 96 at Xbox NORMAL, 80 at HIGH, 64 at TIME_CRITICAL (inside CRI's lock), 120 at LOW.
        check(ThreadRole::Game, ThreadLayout::M18, g, 0, {96, game, XPLAT_PRIORITY_NORMAL});
        check(ThreadRole::Game, ThreadLayout::M18, g, 1, {96, game, XPLAT_PRIORITY_NORMAL});
        check(ThreadRole::Game, ThreadLayout::M18, g, 2, {80, game, XPLAT_PRIORITY_HIGH});
        check(ThreadRole::Game, ThreadLayout::M18, g, 15, {64, game, XPLAT_PRIORITY_TIME_CRITICAL});
        check(ThreadRole::Game, ThreadLayout::M18, g, -2, {120, game, XPLAT_PRIORITY_LOW});
        check(ThreadRole::Game, ThreadLayout::M18, g, -15, {120, game, XPLAT_PRIORITY_LOW});
        check(ThreadRole::Render, ThreadLayout::M18, g, 0, {96, render, XPLAT_PRIORITY_NORMAL});
        check(ThreadRole::Dpc, ThreadLayout::M18, g, 0, {112, kCpu2, XPLAT_PRIORITY_HIGH});
        // Spec M19-D5: the overlapped draw thread alone on CPU2, at the game thread's class (96).
        check(ThreadRole::Draw, ThreadLayout::M18, g, 0, {96, kCpu2, XPLAT_PRIORITY_NORMAL});
        // Every other guest thread, in the common queue: 129, 140, 160, 180 (LOW was 191).
        check(ThreadRole::Guest, ThreadLayout::M18, g, 15, {129, 0, XPLAT_PRIORITY_TIME_CRITICAL});
        check(ThreadRole::Guest, ThreadLayout::M18, g, 2, {140, 0, XPLAT_PRIORITY_HIGH});
        check(ThreadRole::Guest, ThreadLayout::M18, g, 0, {160, 0, XPLAT_PRIORITY_NORMAL});
        check(ThreadRole::Guest, ThreadLayout::M18, g, -1, {160, 0, XPLAT_PRIORITY_NORMAL});
        check(ThreadRole::Guest, ThreadLayout::M18, g, -15, {180, 0, XPLAT_PRIORITY_LOW});
        check(ThreadRole::Tick, ThreadLayout::M18, g, 0, {160, 0, XPLAT_PRIORITY_NORMAL});
        check(ThreadRole::Audio, ThreadLayout::M18, g, 0, {159, 0, XPLAT_PRIORITY_NORMAL});
        check(ThreadRole::Recorder, ThreadLayout::M18, g, 0, {191, 0, XPLAT_PRIORITY_LOW});
        // Plan Task T4.6: under m18 the recorder is not boosted; its boosted placement is its own (191, every CPU).
        const xplat_placement boosted = host::recorder_boosted_placement(ThreadLayout::M18);
        CHECK(boosted.vita_priority == 191);
        CHECK(boosted.vita_cpu_mask == 0);
        CHECK(boosted.desktop_level == XPLAT_PRIORITY_LOW);
        const xplat_placement start = host::render_start_placement(ThreadLayout::M18, g);
        CHECK(start.vita_priority == 160);
        CHECK(start.vita_cpu_mask == render);
    }
}

TEST_CASE("M18-D5: --recorder-cpu pins the recorder to one CPU at its own priority, CPU3 included") {
    // SCE_KERNEL_CPU_MASK_USER_0 << n; CPU3's bit is VitaSDK's SCE_KERNEL_CPU_MASK_SYSTEM (psp2/kernel/cpu.h), which a
    // retail kernel refuses to applications unless a plugin such as CapUnlocker lifts the check.
    const uint32_t masks[4] = {kCpu0, kCpu1, kCpu2, 0x80000};
    for (int cpu = 0; cpu < 4; ++cpu) {
        INFO("cpu " << cpu);
        const xplat_placement p = host::recorder_pinned_placement(cpu);
        CHECK(p.vita_priority == 191);   // the common queue's lowest, as unpinned: it never preempts a guest thread
        CHECK(p.vita_cpu_mask == masks[cpu]);
        CHECK(p.desktop_level == XPLAT_PRIORITY_LOW);
    }
}

TEST_CASE("M18-D5: the default layout keeps every thread where it was before M18") {
    for (const int g : {0, 1}) {
        // The guests (the game thread among them) at xplat's four levels, as SDL's Vita values, on every CPU.
        for (const ThreadRole role : {ThreadRole::Game, ThreadRole::Guest, ThreadRole::Draw}) {
            check(role, ThreadLayout::Default, g, 15, {64, 0, XPLAT_PRIORITY_TIME_CRITICAL});
            check(role, ThreadLayout::Default, g, 2, {112, 0, XPLAT_PRIORITY_HIGH});
            check(role, ThreadLayout::Default, g, 0, {160, 0, XPLAT_PRIORITY_NORMAL});
            check(role, ThreadLayout::Default, g, -15, {191, 0, XPLAT_PRIORITY_LOW});
        }
        check(ThreadRole::Render, ThreadLayout::Default, g, 0, {160, 0, XPLAT_PRIORITY_NORMAL});
        check(ThreadRole::Dpc, ThreadLayout::Default, g, 0, {112, 0, XPLAT_PRIORITY_HIGH});
        check(ThreadRole::Tick, ThreadLayout::Default, g, 0, {160, 0, XPLAT_PRIORITY_NORMAL});
        check(ThreadRole::Audio, ThreadLayout::Default, g, 0, {0, 0, XPLAT_PRIORITY_NORMAL});   // left where SDL puts it
        check(ThreadRole::Recorder, ThreadLayout::Default, g, 0, {191, 0, XPLAT_PRIORITY_LOW});
        const xplat_placement start = host::render_start_placement(ThreadLayout::Default, g);
        CHECK(start.vita_priority == 160);
        CHECK(start.vita_cpu_mask == 0);   // the process main thread's placement before M18: every CPU
    }
    // A desktop (always the default layout) still raises the recorder from LOW to NORMAL while the front waits on it.
    CHECK(host::recorder_boosted_placement(ThreadLayout::Default).vita_priority == 128);
    CHECK(host::recorder_boosted_placement(ThreadLayout::Default).desktop_level == XPLAT_PRIORITY_NORMAL);
}

TEST_CASE("M18-D10: the thread line names the queue: individual for 64-127, common for 128-191") {
    CHECK(std::string(host::queue_of(64)) == "individual");
    CHECK(std::string(host::queue_of(127)) == "individual");
    CHECK(std::string(host::queue_of(128)) == "common");
    CHECK(std::string(host::queue_of(191)) == "common");
    CHECK(host::format_thread_line("xbox thread 0x00147FB4", 96, 0x10000) ==
          "thread xbox thread 0x00147FB4: priority 96, cpus 0x00010000, queue individual");
    CHECK(host::format_thread_line("d3d recorder", 191, 0x70000) ==
          "thread d3d recorder: priority 191, cpus 0x00070000, queue common");
}

TEST_CASE("M18-D5: the default layout gives xkrnl no policy; m18 gives it the table's") {
    host::install_thread_layout(ThreadLayout::M18, 1, 0x00147FB4);
    CHECK(xkrnl::detail::has_placement_policy());
    CHECK(xkrnl::detail::role_of_start(0x00147FB4) == xkrnl::HostThreadRole::Game);
    CHECK(xkrnl::detail::role_of_start(0x0013B2A0) == xkrnl::HostThreadRole::Guest);   // CRI's ADX server
    xkrnl::set_draw_start_routine(0xFFFF0007);   // a host routine's id, as the draw thread's start is
    CHECK(xkrnl::detail::role_of_start(0xFFFF0007) == xkrnl::HostThreadRole::Draw);
    xkrnl::set_draw_start_routine(0);
    CHECK(xkrnl::detail::role_of_start(0xFFFF0007) == xkrnl::HostThreadRole::Guest);
    host::install_thread_layout(ThreadLayout::Default, 0, 0x00147FB4);
    CHECK_FALSE(xkrnl::detail::has_placement_policy());
}

TEST_CASE("M19-D5: with --draw-thread overlap the timer/DPC thread shares the game thread's CPU above it") {
    for (const int g : {0, 1}) {
        const uint32_t game = g == 0 ? kCpu0 : kCpu1;
        const xplat_placement dpc = host::placement_of(ThreadRole::Dpc, ThreadLayout::M18, g, 0, true);
        CHECK(dpc.vita_priority == 72);
        CHECK(dpc.vita_cpu_mask == game);
        // A lower number than the game thread's NORMAL (96), HIGH (80) and LOW (120); only TIME_CRITICAL (64) is above it.
        for (const int32_t increment : {0, 2, -2}) {
            const xplat_placement game_thread = host::placement_of(ThreadRole::Game, ThreadLayout::M18, g, increment, true);
            CHECK(dpc.vita_priority < game_thread.vita_priority);
        }
        // The draw thread has CPU2 to itself: nothing else of the layout is pinned there.
        CHECK(host::placement_of(ThreadRole::Draw, ThreadLayout::M18, g, 0, true).vita_cpu_mask == kCpu2);
        CHECK(host::placement_of(ThreadRole::Render, ThreadLayout::M18, g, 0, true).vita_cpu_mask != kCpu2);
        // Without overlap the DPC thread stays on CPU2 at 112.
        check(ThreadRole::Dpc, ThreadLayout::M18, g, 0, {112, kCpu2, XPLAT_PRIORITY_HIGH});
    }
}

TEST_CASE("M18-D5, the CPU3 amendment: with CPU3 the timer/DPC thread and the recorder move there, overlap or not") {
    constexpr uint32_t kCpu3 = 0x80000;   // SCE_KERNEL_CPU_MASK_SYSTEM (psp2/kernel/cpu.h)
    for (const int g : {0, 1}) {
        const uint32_t game = g == 0 ? kCpu0 : kCpu1, render = g == 0 ? kCpu1 : kCpu0;
        for (const bool overlap : {false, true}) {
            INFO("game cpu " << g << ", overlap " << overlap);
            const auto at = [&](ThreadRole role, int32_t increment) {
                return host::placement_of(role, ThreadLayout::M18, g, increment, overlap, true);
            };
            // The two rows that move: the DPC thread at its 112, the recorder at its 191 (below the DPC thread).
            CHECK(at(ThreadRole::Dpc, 0).vita_priority == 112);
            CHECK(at(ThreadRole::Dpc, 0).vita_cpu_mask == kCpu3);
            CHECK(at(ThreadRole::Recorder, 0).vita_priority == 191);
            CHECK(at(ThreadRole::Recorder, 0).vita_cpu_mask == kCpu3);
            const xplat_placement boosted = host::recorder_boosted_placement(ThreadLayout::M18, true);
            CHECK(boosted.vita_priority == 191);
            CHECK(boosted.vita_cpu_mask == kCpu3);
            // Every other row is m18's (with the overlap's draw thread on CPU2): nothing else is pinned to CPU3.
            CHECK(at(ThreadRole::Game, 0).vita_cpu_mask == game);
            CHECK(at(ThreadRole::Game, 0).vita_priority == 96);
            CHECK(at(ThreadRole::Render, 0).vita_cpu_mask == render);
            CHECK(at(ThreadRole::Draw, 0).vita_cpu_mask == kCpu2);
            CHECK(at(ThreadRole::Guest, 0).vita_cpu_mask == 0);
            CHECK(at(ThreadRole::Tick, 0).vita_cpu_mask == 0);
            CHECK(at(ThreadRole::Audio, 0).vita_cpu_mask == 0);
        }
        // The default layout places nothing, CPU3 or not.
        check(ThreadRole::Dpc, ThreadLayout::Default, g, 0, {112, 0, XPLAT_PRIORITY_HIGH});
        CHECK(host::placement_of(ThreadRole::Dpc, ThreadLayout::Default, g, 0, true, true).vita_cpu_mask == 0);
        CHECK(host::placement_of(ThreadRole::Recorder, ThreadLayout::Default, g, 0, false, true).vita_cpu_mask == 0);
    }
}

TEST_CASE("M25-D3: the split worker is pinned to CPU2: at 96 with CPU3 in use, below the DPC thread's 112 without it") {
    for (const int g : {0, 1}) {
        INFO("game cpu " << g);
        const xplat_placement with_cpu3 = host::placement_of(ThreadRole::Split, ThreadLayout::M18, g, 0, false, true);
        CHECK(with_cpu3.vita_priority == 96);
        CHECK(with_cpu3.vita_cpu_mask == kCpu2);
        check(ThreadRole::Split, ThreadLayout::M18, g, 0, {120, kCpu2, XPLAT_PRIORITY_NORMAL});
        // The default layout (every desktop) places nothing: the guests' NORMAL as xplat maps it.
        check(ThreadRole::Split, ThreadLayout::Default, g, 0, {160, 0, XPLAT_PRIORITY_NORMAL});
    }
}
