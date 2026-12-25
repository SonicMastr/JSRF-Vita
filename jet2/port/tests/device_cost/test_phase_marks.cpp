// The frame-phase marks are the game thread's (spec M30-D20): the device thread plays the draws and the device's part of
// Present, whose marks must change nothing.
#include <stdint.h>
#include <stdlib.h>

#include <string>
#include <thread>
#include <vector>

#include "../../calls/recording.h"
#include "../../profile/cpu_counters.h"
#include "../../profile/game_hooks.h"
#include "doctest.h"
#include "hooks.h"

void jet2_phase_present_begin(void);   // phase_marks.cpp
void jet2_phase_present_end(void);
void jet2_phase_first_draw(void);
void jet2_phase_tick(void);

namespace {

uint64_t s_now_us;
std::vector<std::string> s_lines;
int s_presented;
int s_draw_begins, s_draw_ends;
int s_counted[3];   // the ends of a present, by the thread of cpu_counters.h

}  // namespace

// What the marks call that the port defines elsewhere (the call engine, hooks.cpp and the actors' timers).
namespace jet2::calls {
StackBounds game_stack{0, 0};
bool first_draw_due = false;
}
namespace jet2::device {
uint64_t now_us() { return s_now_us; }
void log_line(const char * line) { s_lines.push_back(line); }
}
void jet2_actor_times_presented(void) { s_presented++; }
void jet2_cpu_counters_frame(int thread) { s_counted[thread]++; }
// What a DrawScope of hooks.h reads that hooks.cpp and the actors' timers define in the port.
namespace jet2::device {
Tracker tracker(&log_line);
bool timing = false;
bool sampled = false;
uint64_t heavy_us = 0;
const void * draw_caller = nullptr;
uint32_t draw_number = 0;
}
int jet2_actor_times = 0;
void jet2_actor_draw_begin(void) { s_draw_begins++; }
void jet2_actor_draw_end(void) { s_draw_ends++; }

namespace {

// One mark at `at`, from a thread that is not the game's.
void elsewhere(uint64_t at, void (*mark)()) {
    s_now_us = at;
    std::thread(mark).join();
}

// One mark at `at`, from the game thread.
void here(uint64_t at, void (*mark)()) {
    s_now_us = at;
    mark();
}

}  // namespace

TEST_CASE("phase marks: only the game thread's change anything") {
    setenv("JET2_FRAME_PHASES", "1", 1);   // read at the first mark
    // this thread's stack, roughly: a test needs only to tell it from another's
    int anchor = 0;
    const uintptr_t stack_here = reinterpret_cast<uintptr_t>(&anchor);
    jet2::calls::game_stack = {stack_here - 256 * 1024, 512 * 1024};
    // the same frames as test_phases.cpp, with marks of the device thread in between
    here(1000, jet2_phase_present_begin);
    here(2000, jet2_phase_present_end);   // only starts the clock
    CHECK(jet2::calls::first_draw_due);   // the game thread's next draw is asked for (JET2_M61_MARK)
    here(3000, jet2_phase_tick);
    elsewhere(5000, jet2_phase_first_draw);
    CHECK(jet2::calls::first_draw_due);
    elsewhere(6000, jet2_phase_tick);
    here(12000, jet2_phase_first_draw);
    CHECK_FALSE(jet2::calls::first_draw_due);
    elsewhere(13000, jet2_phase_present_begin);
    elsewhere(14000, jet2_phase_present_end);
    here(20000, jet2_phase_first_draw);   // a later draw changes nothing
    here(42000, jet2_phase_present_begin);
    here(47000, jet2_phase_present_end);
    elsewhere(48000, jet2_phase_present_end);
    here(50000, jet2_phase_tick);
    here(60000, jet2_phase_tick);
    here(1057000, jet2_phase_present_begin);
    here(1058000, jet2_phase_present_end);
    CHECK(s_lines == std::vector<std::string>{
        "frame phases: 2 frames, 3 ticks, a frame: update 510.0 ms, draw 15.0 ms, present 3.0 ms"});
    CHECK(s_presented == 3);   // the game thread's presents
    CHECK(s_counted[JET2_COUNTERS_GAME] == 3);
    CHECK(s_counted[JET2_COUNTERS_DEVICE] == 2);   // its own cycles, which touch none of the game thread's numbers
    jet2::calls::game_stack = {0, 0};
}

TEST_CASE("a draw call is an actor's time only on the game thread") {
    // With JET2_ACTOR_TIMES the timers by class (profile/) time every draw call under the actor that draws. They are
    // the game thread's: the device thread plays the same draws back through the same scope, and would add its time
    // to whatever the game thread is in, in numbers that thread is writing.
    int anchor = 0;
    const uintptr_t stack_here = reinterpret_cast<uintptr_t>(&anchor);
    jet2::calls::game_stack = {stack_here - 256 * 1024, 512 * 1024};
    jet2_actor_times = 1;
    s_draw_begins = s_draw_ends = 0;
    { jet2::device::DrawScope draw(nullptr); }
    CHECK(s_draw_begins == 1);
    CHECK(s_draw_ends == 1);
    std::thread([] { jet2::device::DrawScope draw(nullptr); }).join();
    CHECK(s_draw_begins == 1);
    CHECK(s_draw_ends == 1);
    jet2_actor_times = 0;
    { jet2::device::DrawScope draw(nullptr); }   // the timers off: no call at all
    CHECK(s_draw_begins == 1);
    CHECK(jet2::device::tracker.counters.draws == 3);   // every one is still a draw of the device layer
    jet2::calls::game_stack = {0, 0};
}
