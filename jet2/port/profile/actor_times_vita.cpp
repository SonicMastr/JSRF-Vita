// The per-class timers on the Vita: the switch, the clock, the log, and the entry points of game_hooks.h. Only the
// game thread's calls are meant: the traversals and the draws are its own.
//
//   JET2_ACTOR_TIMES=1   a report each second
//   JET2_ACTOR_TIMES=2   one line for each late frame: the classes and parts that took its time
#include <stdlib.h>

#include <psp2/kernel/processmgr.h>

#include "actor_times.h"
#include "game_hooks.h"
#include "host.h"

int jet2_actor_times = 0;

namespace {

jet2::profile::ActorTimes times;
int draw_depth = 0;          // a draw call may make another: the outer one counts
uint32_t draw_start = 0;

// The process time's low word, in microseconds: the cheapest of the documented clocks (one register).
uint32_t clock_us() { return sceKernelGetProcessTimeLow(); }

void print(const char * line, void *) { HostLog("%s", line); }

// What a clock read and an empty scope cost, measured with the calls the game makes, so that they can be taken out.
void calibrate() {
    constexpr uint32_t TIMES = 4000;
    uint32_t start = clock_us();
    for (uint32_t i = 0; i < TIMES; i++) clock_us();
    const uint32_t read_ns = (clock_us() - start) * 1000 / TIMES;
    jet2_phase_enter(JET2_UPDATE, "calibration");
    start = clock_us();
    for (uint32_t i = 0; i < TIMES; i++) {
        jet2_section_enter("calibration scope");
        jet2_scope_leave();
    }
    const uint32_t scope_ns = (clock_us() - start) * 1000 / TIMES;
    jet2_phase_leave();
    times.reset();
    times.set_costs(read_ns, scope_ns);
    HostLog("actors: timing by class on; a clock read %u ns, an empty scope %u ns", (unsigned)read_ns,
            (unsigned)scope_ns);
}

}  // namespace

void jet2_actor_enter(const void * actor) {
    times.enter(*static_cast<const void * const *>(actor), false, clock_us());
}

void jet2_section_enter(const char * name) { times.enter(name, true, clock_us()); }

void jet2_scope_leave(void) { times.leave(clock_us()); }

void jet2_phase_enter(int phase, const char * name) {
    times.enter_phase((jet2::profile::Phase)phase, name, clock_us());
}

void jet2_phase_leave(void) { times.leave_phase(clock_us()); }

void jet2_actor_draw_begin(void) {
    if (!draw_depth++) draw_start = clock_us();
}

void jet2_actor_draw_end(void) {
    if (draw_depth && !--draw_depth) times.device_draw(clock_us() - draw_start);
}

void jet2_actor_times_presented(void) {
    static bool looked;
    if (!looked) {   // the switch is read at the first present, like the frame phases'
        looked = true;
        const char * wanted = getenv("JET2_ACTOR_TIMES");
        if (wanted && atoi(wanted)) {
            calibrate();
            if (atoi(wanted) == 2) times.only_late(25000);   // a frame the display showed for two periods
            jet2_actor_times = 1;
        }
    }
    if (jet2_actor_times) times.end_frame(clock_us(), print, nullptr);
}
