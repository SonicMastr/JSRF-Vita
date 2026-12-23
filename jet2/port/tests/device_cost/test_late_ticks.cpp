// Late ticks (device/late_ticks.h): a step after a late, undrawn tick reads the draws' flags as it would have had that
// tick been drawn with the same objects in view; a frame the mission hides is left as the original game has it; and how
// many ticks a late game leaves undrawn (JET2_MAX_TICKS).
#include <algorithm>
#include <initializer_list>
#include <vector>

#include "doctest.h"
#include "late_ticks.h"

using jet2::device::LateTick;
using jet2::device::max_ticks_of;
using jet2::device::skip_tick;

namespace {

// Jet2's SeenFrameEnd before the edit (the eight game files of game/game_patches.py)
int original_frame_end(int flag) { return (flag & 1) ? 2 : 0; }

// What happens to one tick. seen / unseen: it is drawn, with the object in view or not. late: HostSkipDraw leaves it
// undrawn. hidden: the mission hides it. late_hidden: both.
enum class Tick { seen, unseen, late, hidden, late_hidden };
constexpr int TICK_KINDS = 5;

// The two ways the game holds such a flag: "drawn in the last 60 Hz frame" (SeenFrameEnd), and a flag each step clears.
enum class Flag { frame_end, cleared };

// port: the patched game, late ticks undrawn. reference: late ticks drawn, with what was in view at the last tick drawn.
// original: the game's own code, late ticks drawn or not at all (for sequences without late ticks).
enum class Run { port, reference, original };

// The flag every tick's step reads before it clears it, over a sequence of ticks at 60 Hz.
std::vector<int> reads_of(const std::vector<Tick> & ticks, Flag kind, Run run) {
    LateTick late_tick;
    int flag = 0;
    bool in_view = false;   // at the last tick drawn
    std::vector<int> reads;
    for (Tick tick : ticks) {
        const bool hidden = tick == Tick::hidden || tick == Tick::late_hidden;
        bool late = run != Run::reference && (tick == Tick::late || tick == Tick::late_hidden);
        // HostSkipDraw draws a late tick that follows a hidden one: it has no marks to keep (device_patches.py)
        if (run == Run::port && late_tick.hid_last_tick()) late = false;
        // the game's order (ActMan.cpp): HostSkipDraw's answer is known before the actions, the mission hides in them
        late_tick.begins(late, true);
        if (hidden) late_tick.hidden();
        reads.push_back(flag);
        if (kind == Flag::frame_end) {
            flag = run == Run::original ? original_frame_end(flag) : late_tick.frame_end(flag);
        } else if (run == Run::original || !late_tick.flags_kept()) {
            flag = 0;
        }
        if (late || hidden) continue;   // not drawn
        if (tick == Tick::seen) in_view = true;
        if (tick == Tick::unseen) in_view = false;
        flag |= in_view ? 1 : 0;
    }
    return reads;
}

// Every sequence of `length` ticks.
std::vector<std::vector<Tick>> sequences(int length) {
    std::vector<std::vector<Tick>> all{{}};
    for (int i = 0; i < length; i++) {
        std::vector<std::vector<Tick>> longer;
        for (const std::vector<Tick> & sequence : all)
            for (int kind = 0; kind < TICK_KINDS; kind++) {
                longer.push_back(sequence);
                longer.back().push_back(Tick(kind));
            }
        all.swap(longer);
    }
    return all;
}

bool has(const std::vector<Tick> & ticks, Tick kind) {
    return std::find(ticks.begin(), ticks.end(), kind) != ticks.end();
}

// The ticks HostSkipDraw leaves undrawn before it draws one, when the game is `late` seconds behind its clock.
int undrawn(double late, int max_ticks) {
    const double period = 1.0 / 60;
    double due = 0;
    int skipped = 0;
    while (skip_tick(late, due, period, skipped, max_ticks)) {
        due += period;
        skipped++;
    }
    return skipped;
}

// Ticks of logic in ten seconds when drawing a frame takes `frame_s` (the logic alone takes no time here), paced as
// HostSkipDraw and Present do it: Present forgets a debt over 100 ms, waits for the frame's time, then counts a period.
int ticks_in_ten_seconds(double frame_s, int max_ticks) {
    const double period = 1.0 / 60;
    double now = 0, due = 0;
    int skipped = 0, ticks = 0;
    while (now < 10) {
        ticks++;
        if (skip_tick(now, due, period, skipped, max_ticks)) {
            due += period;
            skipped++;
            continue;
        }
        skipped = 0;
        now += frame_s;
        if (due < now - 0.1) due = now;
        now = std::max(now, due);
        due += period;
    }
    return ticks;
}

}  // namespace

TEST_CASE("late ticks: the end of a frame moves the frame's bit, and a late tick keeps it too") {
    LateTick late_tick;
    for (int flag = 0; flag < 4; flag++) {
        late_tick.begins(false, true);
        CHECK(late_tick.frame_end(flag) == original_frame_end(flag));
        CHECK_FALSE(late_tick.flags_kept());
        late_tick.begins(true, true);
        CHECK(late_tick.flags_kept());
        CHECK(late_tick.frame_end(flag) == ((flag & 1) ? 3 : 0));
    }
}

TEST_CASE("late ticks: a step reads what it would have read had the late ticks been drawn") {
    for (Flag kind : {Flag::frame_end, Flag::cleared}) {
        int wrong = 0;
        for (const std::vector<Tick> & ticks : sequences(6))
            if (reads_of(ticks, kind, Run::port) != reads_of(ticks, kind, Run::reference)) wrong++;
        CAPTURE(int(kind));
        CHECK(wrong == 0);
    }
}

TEST_CASE("late ticks: with no late tick, or one the mission hides, every read is the original game's") {
    for (Flag kind : {Flag::frame_end, Flag::cleared}) {
        int wrong = 0;
        for (const std::vector<Tick> & ticks : sequences(6))
            if (!has(ticks, Tick::late) && reads_of(ticks, kind, Run::port) != reads_of(ticks, kind, Run::original))
                wrong++;
        CAPTURE(int(kind));
        CHECK(wrong == 0);
    }
}

TEST_CASE("late ticks: above 60 Hz nothing is kept, and a tick drawn in every frame is enough") {
    LateTick late_tick;
    late_tick.begins(true, false);
    CHECK_FALSE(late_tick.flags_kept());
    CHECK(late_tick.frame_end(3) == 2);
    // Two ticks a frame, three frames: each frame the object in view or not, at least one tick of each drawn (Jet2's
    // HostSkipDraw draws the last tick of a frame if none before it was). The mid-frame tick reads bit 1, the frame's
    // first tick bit 0. The code as it is reads what it would with every tick drawn.
    int wrong = 0;
    for (int choice = 0; choice < 3 * 3 * 3 * 8; choice++) {
        int pattern = choice / 8, flag = 0, drawn_flag = 0;
        for (int frame = 0; frame < 3; frame++, pattern /= 3) {
            const bool in_view = (choice >> frame) & 1;
            const int late_tick_of_frame = pattern % 3 - 1;   // -1: none
            for (int tick = 0; tick < 2; tick++) {
                const bool first = tick == 0;
                wrong += (flag & (first ? 1 : 2)) != (drawn_flag & (first ? 1 : 2));
                if (first) {
                    flag = original_frame_end(flag);
                    drawn_flag = original_frame_end(drawn_flag);
                }
                if (tick != late_tick_of_frame) flag |= in_view;
                drawn_flag |= in_view;
            }
        }
    }
    CHECK(wrong == 0);
}

TEST_CASE("late ticks: a drawn frame holds at most JET2_MAX_TICKS ticks") {
    // less than a tick late: every tick is drawn
    for (int max = 1; max <= 4; max++) CHECK(undrawn(0.010, max) == 0);
    // six ticks late: the cap decides
    CHECK(undrawn(0.100, 1) == 0);
    CHECK(undrawn(0.100, 2) == 1);
    CHECK(undrawn(0.100, 3) == 2);
    CHECK(undrawn(0.100, 4) == 3);
    // one and a half and two and a half ticks late: the delay decides
    CHECK(undrawn(0.025, 4) == 1);
    CHECK(undrawn(0.041, 4) == 2);
}

TEST_CASE("late ticks: the game keeps its speed down to 60 / JET2_MAX_TICKS frames a second") {
    // drawing at 20 frames a second (a little over, so that no tick falls on the boundary of a period)
    CHECK(ticks_in_ten_seconds(0.0499, 3) >= 590);
    CHECK(ticks_in_ten_seconds(0.0499, 2) <= 410);   // Jet2's own cap: two thirds of the speed
    CHECK(ticks_in_ten_seconds(0.0499, 1) <= 210);
    // at 15 frames a second three ticks a frame are not enough, four are
    CHECK(ticks_in_ten_seconds(0.0666, 3) <= 460);
    CHECK(ticks_in_ten_seconds(0.0666, 4) >= 590);
}

TEST_CASE("late ticks: JET2_MAX_TICKS is 1 to 4, three when it is not set") {
    CHECK(max_ticks_of(nullptr) == 3);
    CHECK(max_ticks_of("") == 3);
    CHECK(max_ticks_of("x") == 3);
    CHECK(max_ticks_of("1") == 1);
    CHECK(max_ticks_of("2") == 2);
    CHECK(max_ticks_of("3") == 3);
    CHECK(max_ticks_of("4") == 4);
    CHECK(max_ticks_of("0") == 1);
    CHECK(max_ticks_of("9") == 4);
    CHECK(max_ticks_of("2\r") == 2);   // a line of jet2.cfg with a Windows end
}

TEST_CASE("late ticks: the game's calls reach the one state") {
    jet2_late_tick_begins(1, 1);
    CHECK(jet2_flags_kept() == 1);
    CHECK(jet2_flag_frame_end(1) == 3);
    jet2_late_tick_draws_nothing();
    CHECK(jet2_flags_kept() == 0);
    CHECK_FALSE(jet2::device::late_tick.hid_last_tick());   // a draw mode that draws nothing does not force a draw
    jet2_late_tick_begins(1, 1);
    jet2_late_tick_hidden();
    CHECK(jet2_flags_kept() == 0);
    CHECK(jet2::device::late_tick.hid_last_tick());   // what HostSkipDraw asks before the next tick
    jet2_late_tick_begins(0, 1);
    CHECK(jet2_flags_kept() == 0);
    CHECK_FALSE(jet2::device::late_tick.hid_last_tick());
    jet2_late_tick_begins(1, 0);
    CHECK(jet2_flags_kept() == 0);
}
