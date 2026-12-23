#include "late_ticks.h"

#include <stdlib.h>

namespace jet2::device {

LateTick late_tick;

int max_ticks_of(const char * text) {
    if (!text) return DEFAULT_MAX_TICKS;
    char * end;
    const long ticks = strtol(text, &end, 10);
    if (end == text) return DEFAULT_MAX_TICKS;
    if (ticks < 1) return 1;
    return ticks > HIGHEST_MAX_TICKS ? HIGHEST_MAX_TICKS : (int)ticks;
}

bool skip_tick(double now, double due, double period, int skipped, int max_ticks) {
    return now > due + period && skipped + 1 < max_ticks;
}

void LateTick::begins(bool late, bool whole_frame) {
    kept_ = late && whole_frame;
    hidden_ = false;
}

void LateTick::hidden() {
    kept_ = false;
    hidden_ = true;
}

void LateTick::draws_nothing() { kept_ = false; }

bool LateTick::flags_kept() const { return kept_; }

bool LateTick::hid_last_tick() const { return hidden_; }

// Bit 0 moves to bit 1 as Jet2's SeenFrameEnd does. A late tick keeps bit 0 as well: the draw it leaves out would have
// set it again for everything that was in view.
int LateTick::frame_end(int flag) const { return (flag & 1) ? (kept_ ? 3 : 2) : 0; }

}  // namespace jet2::device

using jet2::device::late_tick;

void jet2_late_tick_begins(int late, int whole_frame) { late_tick.begins(late != 0, whole_frame != 0); }
void jet2_late_tick_hidden(void) { late_tick.hidden(); }
void jet2_late_tick_draws_nothing(void) { late_tick.draws_nothing(); }
int jet2_flags_kept(void) { return late_tick.flags_kept(); }
int jet2_flag_frame_end(int flag) { return late_tick.frame_end(flag); }
