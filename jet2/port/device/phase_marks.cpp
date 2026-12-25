// The marks of the game thread's frame (phases.h): the two ends of the present, which Jet2's patched Present
// (build/edits.py) and our Swap make, each draw call, of which the first ends the update, and each tick of the logic
// (the patched HostSkipDraw, device_patches.py).
//
// Only the game thread's marks count (spec M30-D20): the device thread plays the draws and the device's part of Present,
// which make the same calls. The thread is looked at before anything else, so that the device thread reads none of what
// the game thread writes here.
#include <stdlib.h>

#include "../calls/recording.h"
#include "../profile/cpu_counters.h"
#include "../profile/game_hooks.h"
#include "hooks.h"

namespace jet2::device {

bool frame_phases = false;
Phases phases;

}  // namespace jet2::device

// The switch is read at the first present.
void jet2_phase_present_begin(void) {
    if (!jet2::calls::is_game_thread()) return;
    static const bool wanted = getenv("JET2_FRAME_PHASES") && atoi(getenv("JET2_FRAME_PHASES"));
    jet2::device::frame_phases = wanted;
    if (wanted) jet2::device::phases.present_begin(jet2::device::now_us());
}

void jet2_phase_present_end(void) {
    const bool game = jet2::calls::is_game_thread();
    // each thread counts its own cycles, in numbers only it writes (JET2_CPU_COUNTERS)
    jet2_cpu_counters_frame(game ? JET2_COUNTERS_GAME : JET2_COUNTERS_DEVICE);
    if (!game) return;
    jet2_actor_times_presented();
    char line[200];
    if (jet2::device::frame_phases && jet2::device::phases.present_end(jet2::device::now_us(), line, sizeof line))
        jet2::device::log_line(line);
    jet2::calls::first_draw_due = jet2::device::frame_phases;   // the next draw is a frame's first
}

void jet2_phase_first_draw(void) {
    if (!jet2::calls::is_game_thread()) return;
    jet2::calls::first_draw_due = false;
    if (jet2::device::frame_phases && jet2::device::phases.waiting_for_draw())
        jet2::device::phases.first_draw(jet2::device::now_us());
}

void jet2_phase_tick(void) {
    if (!jet2::calls::is_game_thread()) return;
    if (jet2::device::frame_phases) jet2::device::phases.tick();
}
