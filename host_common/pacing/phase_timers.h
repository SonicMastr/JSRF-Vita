#pragma once
// --game-phase-timers (spec M18-D1): where the game thread's tick goes, measured with three clock reads a tick, at
//   - the draw-tick hook (0x0015FA20, called at 0x00013B33 right after the update 0x000123E0 returns; draw_tick.h),
//   - Swap's entry (libs/xd3d8/src/present.cpp),
//   - Swap's exit, after its vblank wait.
// So "update" runs from one Swap's exit to the next hook (the end of the last turn, PRE and the update), "draw" from
// the hook to Swap's entry (the draw 0x00013930 and everything else up to Present), and "swap" is Swap itself. At the
// hook and at Swap's entry it also reads each CPU's idle clock (xplat_read_cpu_stats: sceKernelGetSystemInfo on the PS
// Vita; none elsewhere), so each line reports how idle the other CPUs were inside the draw phase. A tick whose hook is
// followed by the next hook with no Swap between (an unpresented tick: catch-up, or the game's own game+0x74) is
// counted apart, because its interval mixes its draw with the next update.
//
// Every 30 presented frames it logs, from the render thread:
//   phases: update <u>, draw <d>, swap <s> ms a tick; draw-phase idle cpu0 <a>, cpu1 <b>, cpu2 <c> ms; frames <f0>-<f1>,
//   ticks <t0>-<t1>
// with "; unpresented ticks <n> (<ms> ms each)" appended when the window had any, and "draw-phase idle not on this
// platform" in place of the CPUs where there are no idle clocks. Means are per measured phase, idle per draw phase.
//
// Normal mode only: it installs the draw-tick hook, and only runs without the hook stay byte-identical (draw_tick.h).
// The game-thread side runs inside guest code (the hook) and inside Swap, so it touches only plain data and a C mutex:
// no object with a destructor, no exception record on the game's fs:[0] list (AGENTS "No exception records near guest
// code").
#include <xplat/xplat.h>

#include <cstdint>
#include <string>

namespace host::pacing {

constexpr int kPhaseCpus = 3;   // the application's CPUs 0-2 on the PS Vita (M18-D1's line)

struct CpuIdle {
    int cpus = 0;   // 0: the platform has no idle clocks
    uint64_t idle_us[kPhaseCpus] = {};
};
// Every CPU's idle clock now (xplat_read_cpu_stats), up to kPhaseCpus.
CpuIdle read_cpu_idle();

// One window's sums, as the game thread finished it.
struct PhaseWindow {
    uint64_t first_frame = 0, last_frame = 0;
    uint32_t first_tick = 0, last_tick = 0;
    uint64_t update_ns = 0, updates = 0;
    uint64_t draw_ns = 0, draws = 0;
    uint64_t swap_ns = 0, swaps = 0;
    uint64_t unpresented_ns = 0, unpresented = 0;
    int cpus = 0;
    uint64_t draw_idle_us[kPhaseCpus] = {};
};
std::string format_phase_line(const PhaseWindow& window);

class PhaseTimers {
public:
    explicit PhaseTimers(uint32_t frames_per_line = 30);
    ~PhaseTimers();
    PhaseTimers(const PhaseTimers&) = delete;
    PhaseTimers& operator=(const PhaseTimers&) = delete;

    // The game thread: the three points of a tick.
    void on_draw_tick(uint64_t now_ns, const CpuIdle& idle, uint32_t tick);
    void on_swap_entry(uint64_t now_ns, const CpuIdle& idle);
    void on_swap_exit(uint64_t now_ns, uint64_t frame);
    // The render thread: the newest finished window it has not taken yet.
    bool take_window(PhaseWindow& out);

private:
    enum class Point : uint8_t { None, DrawTick, SwapEntry, SwapExit };
    uint32_t frames_per_line_;
    Point last_ = Point::None;
    uint64_t last_ns_ = 0;
    uint64_t draw_tick_ns_ = 0;
    CpuIdle idle_at_draw_tick_;
    uint64_t swap_entry_ns_ = 0;
    PhaseWindow current_;
    uint32_t frames_ = 0;             // presented in current_
    bool window_has_tick_ = false;    // current_.first_tick is set
    // The finished window, handed from the game thread to the render thread under `lock_`.
    xplat_mutex* lock_;
    PhaseWindow published_;
    uint64_t published_serial_ = 0;
    uint64_t taken_serial_ = 0;
};

// The run's timers (--game-phase-timers), and the hook and Swap observer functions that feed them with the host's
// monotonic clock and idle clocks. draw_tick_config sets phase_draw_tick as the hook's phase observer;
// install_draw_tick also sets the Swap observers (xd3d8::set_swap_observers) and makes the timers then, on the boot's
// thread, so the game thread never constructs them.
PhaseTimers& phase_timers();
void phase_draw_tick(uint32_t tick);
void phase_swap_began();
void phase_swap_ended(uint64_t frame);

}  // namespace host::pacing
