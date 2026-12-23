// The frame-phase marks are the game thread's (spec M30-D20): the device thread plays the draws and the device's part of
// Present, whose marks must change nothing.
#include <stdint.h>
#include <stdlib.h>

#include <string>
#include <thread>
#include <vector>

#include "../../calls/recording.h"
#include "../../profile/game_hooks.h"
#include "doctest.h"
#include "hooks.h"

void jet2_phase_present_begin(void);   // phase_marks.cpp
void jet2_phase_present_end(void);
void jet2_phase_first_draw(void);

namespace {

uint64_t s_now_us;
std::vector<std::string> s_lines;
int s_presented;

}  // namespace

// What the marks call that the port defines elsewhere (the call engine, hooks.cpp and the actors' timers).
namespace jet2::calls {
StackBounds game_stack{0, 0};
}
namespace jet2::device {
uint64_t now_us() { return s_now_us; }
void log_line(const char * line) { s_lines.push_back(line); }
}
void jet2_actor_times_presented(void) { s_presented++; }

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
    elsewhere(5000, jet2_phase_first_draw);
    here(12000, jet2_phase_first_draw);
    elsewhere(13000, jet2_phase_present_begin);
    elsewhere(14000, jet2_phase_present_end);
    here(20000, jet2_phase_first_draw);   // a later draw changes nothing
    here(42000, jet2_phase_present_begin);
    here(47000, jet2_phase_present_end);
    elsewhere(48000, jet2_phase_present_end);
    here(1057000, jet2_phase_present_begin);
    here(1058000, jet2_phase_present_end);
    CHECK(s_lines == std::vector<std::string>{
        "frame phases: 2 frames, a frame: update 510.0 ms, draw 15.0 ms, present 3.0 ms"});
    CHECK(s_presented == 3);   // the game thread's presents
    jet2::calls::game_stack = {0, 0};
}
