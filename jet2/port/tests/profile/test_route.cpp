// The route player's portable parts (jet2/port/input/route_*): the route file's grammar, the steering that inverts the
// game's stick reading, and the step machine, walked by a made-up player. No game: the walker moves the way the game
// reads the stick (CPlayerInput.cpp's turn curve, copied below as forward_turn).
#include <doctest.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "route_file.h"
#include "route_run.h"
#include "route_steer.h"

namespace {

// The game's reading of a stick angle, copied from src/JSRF/Input/CPlayerInput.cpp (the branch with no kept yaw): turns
// within 0x2AAA of the camera's view are squared, so that small stick angles steer gently.
int forward_heading(int view_yaw, int pad_angle) {
    int turn = route::angle_difference(view_yaw, view_yaw + pad_angle);
    if (std::abs(turn) < 0x2AAA) {
        float t = turn * (1.0f / 10922.0f);
        t = t < 0.0f ? -(t * t) : t * t;
        return (view_yaw - static_cast<int>(t * -10922.0f)) & 0xFFFF;
    }
    return (view_yaw + pad_angle) & 0xFFFF;
}

float radians(int angle) { return angle * 3.14159265f / 32768.0f; }

// A player who moves 4 units a tick the way the stick says, past what blocks him.
struct Walker {
    float x = 0, y = 0, z = 0;
    int view_yaw = 0;
    bool wall = false;        // a wall across z = 100 with its end at x = 60: passable only beyond it
    bool ledge = false;       // a ledge across z = 100: passable only in the air, that is after a jump
    bool stuck_hard = false;  // nothing moves him
    bool boxed = false;       // walls at |x| = 100 and |z| = 100: a step that would cross one is not taken
    int airborne = 0;         // ticks left of the last jump

    void step(const route::Pad & pad) {
        if (pad.analog[0]) airborne = 20;
        else if (airborne > 0) airborne--;
        if (stuck_hard || (pad.lx == 0 && pad.ly == 0)) return;
        int heading = forward_heading(view_yaw, route::angle_of(pad.lx, pad.ly) & 0xFFFF);
        float next_x = x + 4.0f * std::sin(radians(heading));
        float next_z = z + 4.0f * std::cos(radians(heading));
        if (wall && x < 60.0f && z < 100.0f && next_z >= 100.0f) next_z = z;   // slides along the wall
        if (ledge && airborne == 0 && z < 100.0f && next_z >= 100.0f) next_z = z;
        if (boxed && (std::fabs(next_x) > 100.0f || std::fabs(next_z) > 100.0f)) return;
        x = next_x;
        z = next_z;
    }

    route::Observation see(uint32_t tick) const {
        route::Observation seen;
        seen.tick = tick;
        seen.has_mission = true;
        seen.chapter = 2;
        seen.mission = 0;
        seen.playing = true;
        seen.has_position = true;
        seen.x = x;
        seen.y = y;
        seen.z = z;
        seen.has_camera = true;
        seen.view_yaw = view_yaw;
        return seen;
    }
};

struct Log {
    std::vector<std::string> lines;
    static void add(void * context, const char * line) { static_cast<Log *>(context)->lines.push_back(line); }
    bool has(const char * text) const {
        for (const std::string & line : lines)
            if (line.find(text) != std::string::npos) return true;
        return false;
    }
};

std::vector<route::Step> steps_of(const std::string & text) {
    route::Route parsed = route::parse_route(text);
    REQUIRE_MESSAGE(parsed.error.empty(), parsed.error);
    return parsed.steps;
}

// Walks until the route is over or the tick limit; returns the ticks it took.
uint32_t walk(route::Runner & runner, Walker & walker, uint32_t most) {
    for (uint32_t tick = 0; tick < most; tick++) {
        route::Pad pad = {};
        if (!runner.drive(walker.see(tick), pad)) return tick;
        walker.step(pad);
    }
    return most;
}

}  // namespace

// ---- the route file ------------------------------------------------------------------------------------------------

TEST_CASE("every step of a route file is read") {
    auto steps = steps_of(
        "# a comment\n"
        "\n"
        "mission 2 96\n"
        "mission 2 0 limit 100   # trailing comment\r\n"
        "playing\n"
        "pause 30\n"
        "press a\n"
        "press start 12\n"
        "tap a until mission 2 0\n"
        "tap b until playing limit 500\n"
        "goto 10.5 -20 8\n"
        "goto 1 2 3 y -5 6 limit 900\n"
        "jump\n"
        "end\n");
    REQUIRE(steps.size() == 12);
    CHECK(steps[0].kind == route::Kind::mission);
    CHECK(steps[0].chapter == 2);
    CHECK(steps[0].mission == 96);
    CHECK(steps[0].limit == route::WAIT_LIMIT);
    CHECK(steps[0].line == 3);
    CHECK(steps[1].limit == 100);
    CHECK(steps[2].kind == route::Kind::playing);
    CHECK(steps[3].kind == route::Kind::pause);
    CHECK(steps[3].ticks == 30);
    CHECK(steps[4].kind == route::Kind::press);
    CHECK(steps[4].ticks == route::PRESS_TICKS);
    CHECK(steps[4].button.analog == 0);
    CHECK(steps[5].button.bits == 0x10);
    CHECK(steps[5].ticks == 12);
    CHECK(steps[6].kind == route::Kind::tap_until_mission);
    CHECK(steps[6].mission == 0);
    CHECK(steps[7].kind == route::Kind::tap_until_playing);
    CHECK(steps[7].button.analog == 1);
    CHECK(steps[7].limit == 500);
    CHECK(steps[8].kind == route::Kind::go_to);
    CHECK(steps[8].x == doctest::Approx(10.5f));
    CHECK(steps[8].z == doctest::Approx(-20.0f));
    CHECK(steps[8].radius == doctest::Approx(8.0f));
    CHECK_FALSE(steps[8].has_height);
    CHECK(steps[8].limit == route::GOTO_LIMIT);
    CHECK(steps[9].has_height);
    CHECK(steps[9].low == doctest::Approx(-5.0f));
    CHECK(steps[9].high == doctest::Approx(6.0f));
    CHECK(steps[9].limit == 900);
    CHECK(steps[10].kind == route::Kind::press);
    CHECK(steps[10].button.analog == 0);
    CHECK(steps[11].kind == route::Kind::end);
}

TEST_CASE("a bad line is named with its number") {
    const char * bad[] = {
        "fly 1 2 3",                  // no such step
        "mission 2",                  // a number is missing
        "mission two 0",              // not a number
        "mission 2 0 extra",          // words left over
        "mission 2 294",              // the last two digits name a mission, as on the disc (mssn0294)
        "pause",                      //
        "pause -3",                   // not a count
        "press z",                    // no such button
        "tap a mission 2 0",          // "until" is missing
        "tap a until lunch",          //
        "goto 1 2",                   // the radius is missing
        "goto 1 2 0",                 // a radius of nothing is never reached
        "goto 1 2 3 y 5",             // a height range has two ends
        "goto 1 2 3 y 5 4",           // the wrong way round
        "goto 1 2 3 limit",           //
    };
    for (const char * line : bad) {
        route::Route parsed = route::parse_route(std::string("end\n") + line + "\n");
        CHECK_MESSAGE(parsed.error.find("line 2") != std::string::npos, line, " -> ", parsed.error);
        CHECK_MESSAGE(parsed.steps.empty(), line);
    }
}

TEST_CASE("a route with no step is an error") {
    CHECK_FALSE(route::parse_route("# nothing\n\n").error.empty());
}

// ---- the steering --------------------------------------------------------------------------------------------------

TEST_CASE("angles are the game's: 0 is +y, 0x4000 is +x") {
    CHECK(route::angle_of(0, 1) == 0);
    CHECK((route::angle_of(1, 0) & 0xFFFF) == 0x4000);
    CHECK((route::angle_of(0, -1) & 0xFFFF) == 0x8000);
    CHECK((route::angle_of(-1, 0) & 0xFFFF) == 0xC000);
    CHECK(route::angle_difference(0xFFF0, 0x0010) == 0x20);
    CHECK(route::angle_difference(0x0010, 0xFFF0) == -0x20);
}

TEST_CASE("the pad angle turns back into the heading wanted, whichever way the camera looks") {
    for (int view = 0; view < 0x10000; view += 997) {
        for (int heading = 0; heading < 0x10000; heading += 499) {
            int pad_angle = route::pad_angle_for(heading, view);
            int off = route::angle_difference(heading, forward_heading(view, pad_angle));
            REQUIRE_MESSAGE(std::abs(off) <= 4, "view ", view, " heading ", heading, " off ", off);
        }
    }
}

TEST_CASE("the stick at an angle reads back as that angle") {
    route::Pad pad = {};
    route::stick_at(0, pad);
    CHECK(pad.lx == 0);
    CHECK(pad.ly == 32767);
    route::stick_at(0x4000, pad);
    CHECK(pad.lx == 32767);
    CHECK(pad.ly == 0);
    for (int angle = 0; angle < 0x10000; angle += 1021) {
        route::stick_at(angle, pad);
        CHECK(std::abs(route::angle_difference(angle, route::angle_of(pad.lx, pad.ly))) <= 4);
        CHECK(std::hypot(double(pad.lx), double(pad.ly)) >= 32766.0 - 2);
    }
}

// ---- the step machine ----------------------------------------------------------------------------------------------

TEST_CASE("the player walks to the goal and the route ends") {
    Log log;
    route::Runner runner(steps_of("goto 200 300 10\nend\n"), Log::add, &log);
    Walker walker;
    walker.view_yaw = 0x7000;
    uint32_t ticks = walk(runner, walker, 2000);
    CHECK(ticks < 300);
    CHECK(std::hypot(walker.x - 200, walker.z - 300) <= 10);
    CHECK(log.has("step 1"));
    CHECK(log.has("done"));
    CHECK(log.has("finished"));
    route::Pad pad = {};
    pad.buttons = 0x1234;
    CHECK_FALSE(runner.drive(walker.see(ticks + 1), pad));
    CHECK(pad.buttons == 0x1234);   // the pad is left alone once the route is over
}

TEST_CASE("a turning camera does not take the player off course") {
    Log log;
    route::Runner runner(steps_of("goto -150 150 10\n"), Log::add, &log);
    Walker walker;
    uint32_t tick = 0;
    for (; tick < 1000; tick++) {
        walker.view_yaw = (tick * 300) & 0xFFFF;
        route::Pad pad = {};
        if (!runner.drive(walker.see(tick), pad)) break;
        walker.step(pad);
    }
    CHECK(tick < 300);
    CHECK(std::hypot(walker.x + 150, walker.z - 150) <= 10);
}

TEST_CASE("a wall is gone round after the player stops getting nearer") {
    Log log;
    route::Runner runner(steps_of("goto 0 300 10 limit 2000\nend\n"), Log::add, &log);
    Walker walker;
    walker.wall = true;
    walk(runner, walker, 2500);
    CHECK(log.has("going round"));
    CHECK(std::hypot(walker.x, walker.z - 300) <= 10);
    CHECK(log.has("finished"));
}

TEST_CASE("a ledge is jumped at, toward the goal, before any way round is tried") {
    Log log;
    route::Runner runner(steps_of("goto 0 300 10 limit 2000\nend\n"), Log::add, &log);
    Walker walker;
    walker.ledge = true;
    walk(runner, walker, 2500);
    CHECK(log.has("jumping at it"));
    CHECK_FALSE(log.has("going round"));
    CHECK(std::hypot(walker.x, walker.z - 300) <= 10);
    CHECK(log.has("finished"));
}

TEST_CASE("a step that cannot be done gives up at its limit and says where the player stands") {
    Log log;
    route::Runner runner(steps_of("goto 0 300 10 limit 600\npress a\nend\n"), Log::add, &log);
    Walker walker;
    walker.stuck_hard = true;
    walker.x = 12;
    uint32_t ticks = walk(runner, walker, 1000);
    CHECK(ticks >= 600);
    CHECK(ticks <= 602);
    CHECK(log.has("gave up"));
    CHECK(log.has("(12.0 0.0 0.0)"));
    CHECK_FALSE(log.has("press"));
}

TEST_CASE("a height range keeps a step open on the wrong floor") {
    Log log;
    route::Runner runner(steps_of("goto 0 40 10 y 20 40 limit 300\n"), Log::add, &log);
    Walker walker;   // at y = 0, below the range
    walk(runner, walker, 400);
    CHECK(log.has("gave up"));
    Log high;
    route::Runner again(steps_of("goto 0 40 10 y 20 40 limit 300\n"), Log::add, &high);
    Walker up;
    up.y = 30;
    CHECK(walk(again, up, 400) < 30);
    CHECK(high.has("done"));
}

TEST_CASE("a waiting step says every ten seconds which mission runs") {
    Log log;
    route::Runner runner(steps_of("mission 2 94 limit 2000\n"), Log::add, &log);
    Walker walker;
    for (uint32_t tick = 0; tick <= 1200; tick++) {
        route::Observation seen = walker.see(tick);
        seen.mission = 96;
        route::Pad pad = {};
        REQUIRE(runner.drive(seen, pad));
    }
    int waits = 0;
    for (const std::string & line : log.lines)
        if (line.find("still waiting; chapter 2 mission 96") != std::string::npos) waits++;
    CHECK(waits == 2);   // at ticks 600 and 1200
}

TEST_CASE("a step waits for its mission, then for play") {
    Log log;
    route::Runner runner(steps_of("mission 2 94\nplaying\nend\n"), Log::add, &log);
    Walker walker;
    route::Observation seen = walker.see(0);
    seen.playing = false;
    seen.mission = 96;
    route::Pad pad = {};
    CHECK(runner.drive(seen, pad));
    CHECK_FALSE(log.has("done"));
    seen.tick = 1;
    seen.mission = 94;
    CHECK(runner.drive(seen, pad));
    CHECK(log.has("step 1 done"));
    CHECK_FALSE(log.has("step 2 done"));
    seen.tick = 2;
    seen.playing = true;
    CHECK_FALSE(runner.drive(seen, pad));
    CHECK(log.has("step 2 done"));
    CHECK(log.has("finished"));
}

TEST_CASE("a press holds the button its ticks and lets go before the next step") {
    Log log;
    route::Runner runner(steps_of("press a 3\npress b 2\nend\n"), Log::add, &log);
    Walker walker;
    std::string held;
    for (uint32_t tick = 0; tick < 20; tick++) {
        route::Pad pad = {};
        if (!runner.drive(walker.see(tick), pad)) break;
        held += pad.analog[0] ? 'a' : pad.analog[1] ? 'b' : '.';
    }
    CHECK(held == "aaa.bb.");
}

TEST_CASE("a tap presses again and again until play is up") {
    Log log;
    route::Runner runner(steps_of("tap a until playing limit 600\nend\n"), Log::add, &log);
    Walker walker;
    int presses = 0;
    bool was = false;
    for (uint32_t tick = 0; tick < 200; tick++) {
        route::Observation seen = walker.see(tick);
        seen.playing = tick >= 130;
        route::Pad pad = {};
        if (!runner.drive(seen, pad)) break;
        if (pad.analog[0] && !was) presses++;
        was = pad.analog[0] != 0;
    }
    CHECK(presses == 3);   // at ticks 0, 60 and 120
    CHECK(log.has("step 1 done"));
}

TEST_CASE("leaving the mission ends a goto: the exit has been taken") {
    Log log;
    route::Runner runner(steps_of("goto 0 1000 10\nmission 2 40\nend\n"), Log::add, &log);
    Walker walker;
    route::Pad pad = {};
    CHECK(runner.drive(walker.see(0), pad));
    CHECK(pad.ly > 0);
    route::Observation seen = walker.see(1);
    seen.mission = 40;
    CHECK_FALSE(runner.drive(seen, pad));
    CHECK(log.has("the mission changed"));
    CHECK(log.has("step 2 done"));
}

TEST_CASE("the stick is let go while the camera keeps a yaw for it") {
    Log log;
    route::Runner runner(steps_of("goto 0 1000 10\n"), Log::add, &log);
    Walker walker;
    route::Pad pad = {};
    route::Observation seen = walker.see(0);
    seen.has_kept_yaw = true;
    CHECK(runner.drive(seen, pad));
    CHECK(pad.lx == 0);
    CHECK(pad.ly == 0);
    seen = walker.see(1);
    CHECK(runner.drive(seen, pad));
    CHECK(pad.ly > 0);
}

TEST_CASE("no progress is counted while the player is not in control") {
    Log log;
    route::Runner runner(steps_of("goto 0 1000 10 limit 2000\n"), Log::add, &log);
    Walker walker;
    for (uint32_t tick = 0; tick < 600; tick++) {
        route::Observation seen = walker.see(tick);
        seen.playing = false;
        route::Pad pad = {};
        REQUIRE(runner.drive(seen, pad));
        CHECK(pad.lx == 0);
        CHECK(pad.ly == 0);
    }
    CHECK_FALSE(log.has("going round"));
}

TEST_CASE("the ticks of a load do not count toward a goto's limit") {
    // On the Vita the load behind a door ran 2,600 ticks in nine seconds (the game does not pace its loading screens),
    // more than the whole limit of the step that had just walked through the door.
    Log log;
    route::Runner runner(steps_of("goto 0 300 10 limit 100\nmission 2 40\nend\n"), Log::add, &log);
    Walker walker;
    walker.stuck_hard = true;
    uint32_t tick = 0;
    auto drive = [&](bool loading, int mission) {
        route::Observation seen = walker.see(tick++);
        seen.mission = mission;
        if (loading) seen.playing = seen.has_position = seen.has_mission = false;
        route::Pad pad = {};
        return runner.drive(seen, pad);
    };
    for (int n = 0; n < 50; n++) REQUIRE(drive(false, 0));
    for (int n = 0; n < 2600; n++) REQUIRE(drive(true, 0));
    CHECK_FALSE(log.has("gave up"));
    drive(false, 40);
    CHECK(log.has("the mission changed"));
    CHECK(log.has("finished"));

    // Loads aside the limit is what it was: 50 ticks in control before a load and 50 after it.
    Log stuck;
    route::Runner again(steps_of("goto 0 300 10 limit 100\nend\n"), Log::add, &stuck);
    int given = 0;
    for (uint32_t at = 0; at < 1000; at++) {
        route::Observation seen = walker.see(at);
        if (at >= 50 && at < 800) seen.playing = false;
        route::Pad pad = {};
        if (!again.drive(seen, pad)) break;
        given++;
    }
    CHECK(stuck.has("gave up"));
    CHECK(given >= 848);
    CHECK(given <= 852);
}

TEST_CASE("a goto in a load that never ends gives up all the same") {
    Log log;
    route::Runner runner(steps_of("goto 0 300 10 limit 100\nend\n"), Log::add, &log);
    Walker walker;
    uint32_t tick = 0;
    for (; tick < 2 * route::WAIT_LIMIT; tick++) {
        route::Observation seen = walker.see(tick);
        seen.playing = false;
        route::Pad pad = {};
        if (!runner.drive(seen, pad)) break;
    }
    CHECK(log.has("gave up"));
    CHECK(tick == route::WAIT_LIMIT + 100);
}

TEST_CASE("a second read in the same tick gets the same pad and the route does not move on") {
    Log log;
    route::Runner runner(steps_of("press a 2\nend\n"), Log::add, &log);
    Walker walker;
    for (int again = 0; again < 5; again++) {
        route::Pad pad = {};
        CHECK(runner.drive(walker.see(7), pad));
        CHECK(pad.analog[0] != 0);
    }
}

// What the route asks of the game beside the pad: cans and a place for the player.
struct Asked {
    int cans = 0, cans_calls = 0, place_calls = 0, angle = 0;
    float at[3] = {};
    bool ready = false;   // the game has no player to give them to until then

    static bool give(void * context, int cans) {
        Asked & asked = *static_cast<Asked *>(context);
        asked.cans_calls++;
        if (asked.ready) asked.cans = cans;
        return asked.ready;
    }
    static bool put(void * context, const float * at, int angle) {
        Asked & asked = *static_cast<Asked *>(context);
        asked.place_calls++;
        for (int i = 0; i < 3; i++) asked.at[i] = at[i];
        asked.angle = angle;
        return asked.ready;
    }
};

TEST_CASE("cans and a place are given to the player once there is one") {
    const route::Route file = route::parse_route("cans 30\nplace 769 -57 500 32768\npause 3\nend\n");
    REQUIRE(file.error.empty());
    REQUIRE(file.steps.size() == 4);
    CHECK(file.steps[0].count == 30);
    CHECK(file.steps[1].x == doctest::Approx(769));
    CHECK(file.steps[1].y == doctest::Approx(-57));
    CHECK(file.steps[1].z == doctest::Approx(500));
    CHECK(file.steps[1].angle == 32768);

    Asked asked;
    Log log;
    route::Runner runner(file.steps, Log::add, &log, {Asked::give, Asked::put, &asked});
    Walker walker;
    route::Pad pad;
    uint32_t tick = 0;
    for (; tick < 5; tick++) CHECK(runner.drive(walker.see(tick), pad));
    CHECK(asked.cans_calls == 5);
    CHECK(asked.place_calls == 0);   // the cans are not given yet
    asked.ready = true;
    CHECK(runner.drive(walker.see(tick++), pad));
    CHECK(asked.cans == 30);
    CHECK(asked.place_calls == 1);
    CHECK(asked.at[1] == doctest::Approx(-57));
    CHECK(asked.angle == 32768);
    for (int i = 0; i < 10 && runner.drive(walker.see(tick), pad); i++) tick++;
    CHECK(asked.cans_calls == 6);    // once each
    CHECK(asked.place_calls == 1);
}

TEST_CASE("a goto can press a button again and again on its way: the boost") {
    const route::Route file = route::parse_route("goto 0 2000 20 tap b 90\nend\n");
    REQUIRE(file.error.empty());
    REQUIRE(file.steps.size() == 2);
    Log log;
    route::Runner runner(file.steps, Log::add, &log);
    Walker walker;
    route::Pad pad;
    int presses = 0, held = 0;
    bool down = false;
    for (uint32_t tick = 0; tick < 360 && runner.drive(walker.see(tick), pad); tick++) {
        const bool now = pad.analog[1] == 255;
        if (now && !down) presses++;
        held += now;
        down = now;
        CHECK(pad.ly > 0);           // and goes on skating
        walker.step(pad);
    }
    CHECK(presses == 4);             // ticks 0, 90, 180, 270
    CHECK(held == 4 * static_cast<int>(route::PRESS_TICKS));
}

TEST_CASE("the new steps refuse what makes no sense") {
    for (const char * bad : {"cans", "cans -1", "place 1 2", "place 1 2 3", "goto 0 10 5 tap", "goto 0 10 5 tap b",
                             "goto 0 10 5 tap b 0", "goto 0 10 5 tap nothing 60"}) {
        CAPTURE(bad);
        CHECK_FALSE(route::parse_route(std::string(bad) + "\n").error.empty());
    }
}

// ---- wander: moving about a stage nobody has mapped -----------------------------------------------------------------

TEST_CASE("a wander step is read, with a button to tap") {
    auto steps = steps_of("wander 1800\nwander 900 tap b 90 limit 100\n");
    REQUIRE(steps.size() == 2);
    CHECK(steps[0].kind == route::Kind::wander);
    CHECK(steps[0].ticks == 1800);
    CHECK(steps[0].tap_every == 0);
    CHECK(steps[1].tap_every == 90);
    CHECK(steps[1].button.analog == 1);
    CHECK(steps[1].limit == 100);
    for (const char * bad : {"wander", "wander 0", "wander -1", "wander 10 tap", "wander 10 tap b",
                             "wander 10 tap b 6", "wander 10 tap nothing 90", "wander 10 20"}) {
        CAPTURE(bad);
        CHECK_FALSE(route::parse_route(std::string(bad) + "\n").error.empty());
    }
}

TEST_CASE("wander holds the stick forward for its ticks, then the next step begins") {
    Log log;
    route::Runner runner(steps_of("wander 100\nend\n"), Log::add, &log);
    Walker walker;
    walker.view_yaw = 0x3000;
    const uint32_t ticks = walk(runner, walker, 1000);
    CHECK(ticks == 100);
    CHECK(route::angle_difference(0x3000, route::angle_of(walker.x, walker.z)) == doctest::Approx(0).epsilon(0.01));
    CHECK(std::hypot(walker.x, walker.z) == doctest::Approx(400).epsilon(0.02));
    CHECK(log.has("finished"));
    CHECK_FALSE(log.has("turning"));
}

TEST_CASE("wander turns when something holds the player and keeps him moving") {
    Log log;
    route::Runner runner(steps_of("wander 1200\n"), Log::add, &log);
    Walker walker;
    walker.boxed = true;
    float moved = 0;
    int still = 0, longest_still = 0;
    for (uint32_t tick = 0; tick < 1300; tick++) {
        route::Pad pad = {};
        if (!runner.drive(walker.see(tick), pad)) break;
        const float x = walker.x, z = walker.z;
        walker.step(pad);
        const float step = std::hypot(walker.x - x, walker.z - z);
        moved += step;
        still = step < 0.5f ? still + 1 : 0;
        longest_still = still > longest_still ? still : longest_still;
    }
    CHECK(log.has("turning"));
    CHECK(moved > 2000);            // of 4800 with nothing in the way
    CHECK(longest_still < 150);     // never held for long
}

TEST_CASE("wander turns again every half second while the player cannot move") {
    Log log;
    route::Runner runner(steps_of("wander 300\n"), Log::add, &log);
    Walker walker;
    walker.stuck_hard = true;
    std::vector<int> headings;
    for (uint32_t tick = 0; tick < 300; tick++) {
        route::Pad pad = {};
        if (!runner.drive(walker.see(tick), pad)) break;
        const int heading = forward_heading(walker.view_yaw, route::angle_of(pad.lx, pad.ly) & 0xFFFF);
        if (headings.empty() || std::abs(route::angle_difference(headings.back(), heading)) > 100)
            headings.push_back(heading);
    }
    REQUIRE(headings.size() == 10);   // the first, and one more each 30 ticks
    for (size_t i = 1; i < headings.size(); i++)
        CHECK(std::abs(route::angle_difference(headings[i - 1], headings[i])) > 0x3000);
}

TEST_CASE("wander jumps every four seconds and taps its button") {
    Log log;
    route::Runner runner(steps_of("wander 700 tap b 90\n"), Log::add, &log);
    Walker walker;
    std::vector<uint32_t> jumps, taps;
    bool jumping = false, tapping = false;
    for (uint32_t tick = 0; tick < 800; tick++) {
        route::Pad pad = {};
        if (!runner.drive(walker.see(tick), pad)) break;
        walker.step(pad);
        if (pad.analog[0] && !jumping) jumps.push_back(tick);
        if (pad.analog[1] && !tapping) taps.push_back(tick);
        jumping = pad.analog[0] != 0;
        tapping = pad.analog[1] != 0;
    }
    CHECK(jumps == std::vector<uint32_t>{234, 474});
    CHECK(taps == std::vector<uint32_t>{0, 90, 180, 270, 360, 450, 540, 630});
}

TEST_CASE("wander's ticks are those in control: loads and scenes do not count") {
    Log log;
    route::Runner runner(steps_of("wander 100\nend\n"), Log::add, &log);
    Walker walker;
    uint32_t tick = 0;
    int given = 0;
    for (; tick < 2000; tick++) {
        route::Observation seen = walker.see(tick);
        const bool loading = tick >= 40 && tick < 640;
        if (loading) seen.playing = seen.has_position = false;
        route::Pad pad = {};
        if (!runner.drive(seen, pad)) break;
        if (loading) {
            CHECK(pad.lx == 0);
            CHECK(pad.ly == 0);
        } else {
            given++;
        }
        walker.step(pad);
    }
    CHECK(tick == 700);
    CHECK(given == 100);
    CHECK_FALSE(log.has("gave up"));
}

TEST_CASE("wander lets the stick go while the camera keeps a yaw, and is the same from run to run") {
    std::vector<route::Pad> first, second;
    for (std::vector<route::Pad> * pads : {&first, &second}) {
        Log log;
        route::Runner runner(steps_of("wander 600 tap b 90\n"), Log::add, &log);
        Walker walker;
        walker.boxed = true;
        for (uint32_t tick = 0; tick < 600; tick++) {
            route::Observation seen = walker.see(tick);
            seen.has_kept_yaw = tick == 50;
            route::Pad pad = {};
            if (!runner.drive(seen, pad)) break;
            if (tick == 50) CHECK((pad.lx == 0 && pad.ly == 0));
            walker.step(pad);
            pads->push_back(pad);
        }
    }
    REQUIRE(first.size() == second.size());
    CHECK(std::memcmp(first.data(), second.data(), first.size() * sizeof(route::Pad)) == 0);
}

TEST_CASE("the wander route that ships is read") {
    std::FILE * file = std::fopen(ROUTES "/wander.route", "rb");
    REQUIRE(file);
    std::string text;
    char part[256];
    for (size_t got; (got = std::fread(part, 1, sizeof part, file)) > 0;) text.append(part, got);
    std::fclose(file);
    const std::vector<route::Step> steps = steps_of(text);
    REQUIRE(steps.size() == 6);
    CHECK(steps[3].kind == route::Kind::wander);
    CHECK(steps[3].ticks == 1800);
    CHECK(steps[4].tap_every == 90);
    CHECK(steps[5].kind == route::Kind::end);
}
