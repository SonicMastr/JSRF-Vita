// The per-class timers (jet2/port/profile/actor_times.h): what each scope is charged, and the report.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include <string>
#include <vector>

#include "actor_times.h"

using jet2::profile::ActorTimes;
using jet2::profile::DRAW;
using jet2::profile::UPDATE;

// Outside any namespace, as the game's classes are: class_name gives a nested name as it is mangled.
struct CCarGroup {
    virtual ~CCarGroup() = default;
    int cars = 0;
};
struct CEffectList {
    virtual ~CEffectList() = default;
};

namespace {

const void * vtable_of(const void * object) { return *static_cast<const void * const *>(object); }

std::vector<std::string> lines;
void keep(const char * line, void *) { lines.push_back(line); }

std::string joined() {
    std::string all;
    for (const std::string & line : lines) all += line + "\n";
    return all;
}

}  // namespace

TEST_CASE("a class is named from its vtable") {
    CCarGroup cars;
    CHECK(std::string(ActorTimes::class_name(vtable_of(&cars))) == "CCarGroup");
}

TEST_CASE("each class gets its own time and calls, apart for update and draw") {
    static ActorTimes times;
    times.reset();
    CCarGroup cars;
    times.enter_phase(UPDATE, "update", 0);
    times.enter(vtable_of(&cars), false, 10);
    times.leave(110);
    times.enter(vtable_of(&cars), false, 200);
    times.leave(250);
    times.leave_phase(300);
    times.enter_phase(DRAW, "draw", 300);
    times.enter(vtable_of(&cars), false, 300);
    times.leave(330);
    times.leave_phase(400);

    const ActorTimes::Entry * update = times.find(UPDATE, vtable_of(&cars));
    REQUIRE(update);
    CHECK(update->calls == 2);
    CHECK(update->self_us == 150);
    const ActorTimes::Entry * draw = times.find(DRAW, vtable_of(&cars));
    REQUIRE(draw);
    CHECK(draw->calls == 1);
    CHECK(draw->self_us == 30);
    // the rest of each phase is the phase scope's own
    CHECK(times.phase_entry(UPDATE)->self_us == 150);
    CHECK(times.phase_entry(DRAW)->self_us == 70);
}

TEST_CASE("a scope inside another is not counted twice, and draw calls are apart from the game's own code") {
    static ActorTimes times;
    times.reset();
    CCarGroup cars;
    CEffectList effects;
    times.enter_phase(DRAW, "draw", 0);
    times.enter(vtable_of(&cars), false, 0);
    times.device_draw(40);
    times.enter(vtable_of(&effects), false, 100);
    times.device_draw(5);
    times.device_draw(5);
    times.leave(150);
    times.leave(200);
    times.leave_phase(200);

    const ActorTimes::Entry * outer = times.find(DRAW, vtable_of(&cars));
    CHECK(outer->self_us == 110);   // 200 - 50 of the inner scope - 40 of its own draw
    CHECK(outer->device_us == 40);
    CHECK(outer->draws == 1);
    const ActorTimes::Entry * inner = times.find(DRAW, vtable_of(&effects));
    CHECK(inner->self_us == 40);
    CHECK(inner->device_us == 10);
    CHECK(inner->draws == 2);
    CHECK(times.phase_entry(DRAW)->self_us == 0);
}

TEST_CASE("the timer's own cost is kept to be taken out") {
    static ActorTimes times;
    times.reset();
    times.set_costs(1000, 3000);   // a clock read 1 us, an empty scope 3 us
    CCarGroup cars;
    CEffectList effects;
    times.enter_phase(DRAW, "draw", 0);
    times.enter(vtable_of(&cars), false, 0);
    times.device_draw(40);
    times.enter(vtable_of(&effects), false, 50);
    times.leave(60);
    times.enter(vtable_of(&effects), false, 70);
    times.leave(80);
    times.leave(200);
    times.leave_phase(210);

    // its own read, the outer part of two inner scopes, the other half of one draw's two reads
    CHECK(times.find(DRAW, vtable_of(&cars))->self_overhead_ns == 1000 + 2 * 2000 + 1000);
    CHECK(times.find(DRAW, vtable_of(&cars))->device_overhead_ns == 1000);
    CHECK(times.find(DRAW, vtable_of(&effects))->self_overhead_ns == 2 * 1000);
}

TEST_CASE("leaving what was never entered changes nothing, and too deep a nesting stays paired") {
    static ActorTimes times;
    times.reset();
    times.leave(10);
    times.leave_phase(10);
    CCarGroup cars;
    times.enter_phase(UPDATE, "update", 0);
    for (int i = 0; i < ActorTimes::DEPTH + 3; i++) times.enter(vtable_of(&cars), false, 0);
    for (int i = 0; i < ActorTimes::DEPTH + 3; i++) times.leave(100);
    times.leave_phase(100);
    CHECK(times.find(UPDATE, vtable_of(&cars))->calls == ActorTimes::DEPTH - 1);
    CHECK(times.phase_entry(UPDATE)->calls == 1);
    CHECK(times.depth() == 0);
}

TEST_CASE("a phase's end closes what was left open inside it") {
    static ActorTimes times;
    times.reset();
    times.enter_phase(UPDATE, "update", 0);
    times.enter("RunQueries", true, 10);
    times.leave_phase(100);
    CHECK(times.depth() == 0);
    CHECK(times.find(UPDATE, "RunQueries")->self_us == 90);
}

TEST_CASE("once a second the report gives the ticks a frame and each phase's classes, largest first") {
    static ActorTimes times;
    times.reset();
    lines.clear();
    CCarGroup cars;
    uint32_t t = 0xFFFFF000u;   // the 32-bit clock wraps in the middle
    CHECK(!times.end_frame(t, keep, nullptr));
    for (int frame = 0; frame < 2; frame++) {
        for (int tick = 0; tick < 2; tick++) {   // a late frame runs two ticks of the game
            times.enter_phase(UPDATE, "update", t);
            times.enter("RunQueries", true, t + 100);
            times.leave(t + 1100);
            times.enter(vtable_of(&cars), false, t + 1100);
            times.leave(t + 4100);
            times.leave_phase(t + 5000);
            t += 5000;
        }
        t += 600000;
        const bool reported = times.end_frame(t, keep, nullptr);
        CHECK(reported == (frame == 1));
    }
    const std::string report = joined();
    CHECK(report.find("2 frames, 2.00 ticks a frame") != std::string::npos);
    CHECK(report.find("actors update: 10.00 ms a frame") != std::string::npos);
    const size_t first = report.find("CCarGroup"), second = report.find("RunQueries");
    CHECK(first != std::string::npos);
    CHECK(second != std::string::npos);
    CHECK(first < second);
    CHECK(report.find("6.00 ms (game 6.00, draw calls 0.00), 2.0 calls, 0.0 draws  CCarGroup") != std::string::npos);
    CHECK(report.find("2.00 ms (game 2.00, draw calls 0.00), 2.0 calls, 0.0 draws  outside actors") !=
          std::string::npos);
    // the counts start again
    CHECK(times.find(UPDATE, vtable_of(&cars)) == nullptr);
}

TEST_CASE("a present inside a scope leaves the report for a later one, so that no open time is lost") {
    static ActorTimes times;
    times.reset();
    lines.clear();
    times.end_frame(0, keep, nullptr);
    times.enter_phase(UPDATE, "update", 0);
    times.enter("a movie that presents", true, 10);
    CHECK(!times.end_frame(2000000, keep, nullptr));
    CHECK(lines.empty());
    times.leave(3000000);
    times.leave_phase(3000000);
    CHECK(times.end_frame(3000000, keep, nullptr));
    CHECK(joined().find("2 frames") != std::string::npos);
    CHECK(joined().find("a movie that presents") != std::string::npos);
}

TEST_CASE("a late frame says at once where its own time went, largest first") {
    static ActorTimes times;
    times.reset();
    times.only_late(25000);
    lines.clear();
    CCarGroup cars;
    CEffectList effects;
    uint32_t t = 0xFFFFC000u;   // the clock wraps in the late frame
    times.end_frame(t, keep, nullptr);
    const auto frame = [&](uint32_t cars_us, uint32_t effects_us, uint32_t length) {
        times.enter_phase(UPDATE, "update", t);
        times.enter(vtable_of(&cars), false, t + 100);
        times.leave(t + 100 + cars_us);
        times.leave_phase(t + 400 + cars_us);
        times.enter_phase(DRAW, "draw", t + 1000 + cars_us);
        times.enter(vtable_of(&effects), false, t + 1000 + cars_us);
        times.device_draw(200);   // a draw call's time is the class's here
        times.leave(t + 1000 + cars_us + effects_us);
        times.leave_phase(t + 1000 + cars_us + effects_us);
        times.end_frame(t += length, keep, nullptr);
    };
    frame(3000, 2000, 16683);
    CHECK(lines.empty());
    frame(1500, 41000, 45000);
    REQUIRE(lines.size() == 1);
    CHECK(lines[0] == "late frame 45.0 ms, 42.9 in scopes: draw CEffectList 41.0, update CCarGroup 1.5");
    for (int i = 0; i < 80; i++) frame(3000, 2000, 16683);   // more than a second: no report of it
    CHECK(lines.size() == 1);
    times.only_late(0);
}

TEST_CASE("a vtable without type information is not followed") {
    const void * const vtable[2] = { nullptr, nullptr };
    CHECK(std::string(ActorTimes::class_name(&vtable[1])) == "(no type information)");
}
