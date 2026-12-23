// The thread placement tables, checked against the rules they were built from: the Vita scheduler's (priorities 64
// to 191, lower is higher; 64-127 pinned to one core; no time slicing) and the port's (game and render a core each,
// mixer and vblank on the fourth core, a fallback without it).
#include <jet2_platform.h>

#include <windows.h>

#include <vector>

#include "doctest.h"

using jet2::Placement;
using jet2::Role;

namespace {

constexpr unsigned kCpu0 = 0x00010000, kCpu1 = 0x00020000, kCpu2 = 0x00040000, kCpu3 = 0x00080000;
constexpr unsigned kOffGame = kCpu1 | kCpu2;

std::vector<Role> all_roles() {
    std::vector<Role> roles;
    for (int i = 0; i < (int)Role::Count; ++i) roles.push_back((Role)i);
    return roles;
}

int one_bits(unsigned value) { return __builtin_popcount(value); }

}  // namespace

TEST_CASE("priorities are in the user range and individual-queue threads are pinned to one core") {
    for (bool cpu3 : {true, false}) {
        for (Role role : all_roles()) {
            const Placement p = jet2::placement_for(role, cpu3);
            CAPTURE(p.name);
            CHECK(p.priority >= 64);
            CHECK(p.priority <= 191);
            CHECK(p.stack_bytes >= 16 * 1024);
            if (p.priority < 128) {
                CHECK(one_bits(p.cpu_mask) == 1);
            } else {
                CHECK(p.cpu_mask != 0);
            }
        }
    }
}

TEST_CASE("game and render submission each have a core at 96 that nothing else can preempt them on") {
    for (bool cpu3 : {true, false}) {
        const Placement game = jet2::placement_for(Role::Game, cpu3);
        const Placement render = jet2::placement_for(Role::Render, cpu3);
        CHECK(game.cpu_mask == kCpu0);
        CHECK(render.cpu_mask == kCpu1);
        CHECK(game.priority == 96);
        CHECK(render.priority == 96);
        for (Role role : all_roles()) {
            if (role == Role::Game || role == Role::Render) continue;
            const Placement p = jet2::placement_for(role, cpu3);
            CAPTURE(p.name);
            // Anything that may run on core 0 or 1 is in the common queue, below the individual queues.
            if (p.cpu_mask & (kCpu0 | kCpu1)) CHECK(p.priority >= 128);
        }
    }
}

TEST_CASE("only the game thread may run on core 0: loaders, decoders and the log stay off it") {
    for (bool cpu3 : {true, false}) {
        for (Role role : all_roles()) {
            if (role == Role::Game) continue;
            const Placement p = jet2::placement_for(role, cpu3);
            CAPTURE(p.name);
            CHECK((p.cpu_mask & kCpu0) == 0);
        }
    }
}

TEST_CASE("with the fourth core: mixer and vblank there, audio and file work on core 2") {
    const bool cpu3 = true;
    CHECK(jet2::placement_for(Role::Mixer, cpu3).cpu_mask == kCpu3);
    CHECK(jet2::placement_for(Role::VBlank, cpu3).cpu_mask == kCpu3);
    // the vblank preempts the mixer, which can run without a pause
    CHECK(jet2::placement_for(Role::VBlank, cpu3).priority < jet2::placement_for(Role::Mixer, cpu3).priority);
    CHECK(jet2::placement_for(Role::DisplayQueue, cpu3).cpu_mask == kCpu2);
    CHECK(jet2::placement_for(Role::DisplayQueue, cpu3).priority == 64);
    for (Role role : {Role::AdxVsync0, Role::AdxVsync1, Role::AdxSafe, Role::AdxIdle, Role::Watchdog,
                      Role::FileStream, Role::IoWorker, Role::Worker}) {
        CAPTURE(jet2::placement_for(role, cpu3).name);
        CHECK(jet2::placement_for(role, cpu3).cpu_mask == kCpu2);
    }
    CHECK(jet2::placement_for(Role::Graffiti, cpu3).cpu_mask == kOffGame);
    CHECK(jet2::placement_for(Role::LogWriter, cpu3).priority >= 180);
    CHECK(jet2::placement_for(Role::IoWorker, cpu3).priority == 112);
}

TEST_CASE("without the fourth core nothing names it, and only mixer and vblank move") {
    for (Role role : all_roles()) {
        const Placement with = jet2::placement_for(role, true);
        const Placement without = jet2::placement_for(role, false);
        CAPTURE(with.name);
        CHECK((without.cpu_mask & kCpu3) == 0);
        if (with.cpu_mask != kCpu3) {
            CHECK(without.cpu_mask == with.cpu_mask);
            CHECK(without.priority == with.priority);
        }
    }
    CHECK(jet2::placement_for(Role::Mixer, false).cpu_mask == kCpu2);
    CHECK(jet2::placement_for(Role::VBlank, false).cpu_mask == kCpu2);
    CHECK(jet2::placement_for(Role::Mixer, false).priority == 72);
    CHECK(jet2::placement_for(Role::VBlank, false).priority == 70);
    // On one core they still come before the audio decoding.
    CHECK(jet2::placement_for(Role::VBlank, false).priority < jet2::placement_for(Role::AdxVsync0, false).priority);
}

TEST_CASE("the game's Win32 priorities keep ADX's order") {
    // ADXM's defaults (adx_mwin.c): lock 15, safe 2, vsync 1, idle -15.
    const auto at = [](Role role, int windows) {
        return jet2::vita_priority(jet2::placement_for(role, true), windows);
    };
    CHECK(at(Role::AdxVsync0, 1) == 80);
    CHECK(at(Role::AdxVsync1, 1) == 81);
    CHECK(at(Role::AdxSafe, 2) == 101);
    CHECK(at(Role::AdxIdle, -15) == 100);
    // adxm_goto_mwidle_border raises the idle thread so that it runs at once, above the vsync thread that spins.
    CHECK(at(Role::AdxIdle, 15) < at(Role::AdxVsync0, 1));
    CHECK(at(Role::Game, 15) == 96);
    CHECK(at(Role::Render, -15) == 96);
    CHECK(at(Role::Mixer, 15) == 72);
    CHECK(at(Role::Unknown, 2) < at(Role::Unknown, 0));
    // Never out of its queue's band.
    CHECK(at(Role::Unknown, 15) >= 128);
    CHECK(at(Role::LogWriter, -15) <= 191);
}
