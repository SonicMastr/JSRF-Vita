// The thread placement tables, checked against the rules they were built from: the Vita scheduler's (priorities 64
// to 191, lower is higher; 64-127 pinned to one core; no time slicing) and the port's (game and render a core each,
// mixer and vblank on the fourth core, a fallback without it; with the Direct3D device thread, spec M30-D11, one more).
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
            // No thread has the device role unless the device thread is on: see the tests below.
            if (role == Role::Game || role == Role::Render || role == Role::Device) continue;
            const Placement p = jet2::placement_for(role, cpu3);
            CAPTURE(p.name);
            // Anything that may run on core 0 or 1 is in the common queue, below the individual queues.
            if (p.cpu_mask & (kCpu0 | kCpu1)) CHECK(p.priority >= 128);
        }
    }
}

// The scan thread is the one exception: it works at a cut to a new scene only, when the game thread waits for the
// device thread, and sleeps in a running scene (gxm/scans.h).
TEST_CASE("only the game thread and the scan thread may run on core 0: loaders, decoders and the log stay off it") {
    for (bool cpu3 : {true, false}) {
        for (Role role : all_roles()) {
            if (role == Role::Game || role == Role::Scan) continue;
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

// The game thread waits for the stage's list (game/stage_list.h): its job is on the renderer's core with the device
// thread, above it and below CRI and the display queue, which run for moments.
TEST_CASE("the stage list job runs on core 2, above the renderer and below CRI") {
    for (bool device_thread : {false, true}) {
        jet2::set_device_thread(device_thread);
        const Placement list = jet2::placement_for(Role::StageList, true);
        CHECK(list.cpu_mask == kCpu2);
        CHECK(list.fixed_priority);
        CHECK(list.priority < jet2::placement_for(Role::Render, true).priority);
        for (Role role : {Role::AdxVsync0, Role::AdxVsync1, Role::AdxIdle, Role::DisplayQueue}) {
            CAPTURE(jet2::placement_for(role, true).name);
            CHECK(jet2::placement_for(role, true).priority < list.priority);
        }
    }
    jet2::set_device_thread(false);
}

TEST_CASE("the scan thread is below every thread with a deadline, on the cores that idle at a cut") {
    for (bool device_thread : {false, true}) {
        jet2::set_device_thread(device_thread);
        const Placement with = jet2::placement_for(Role::Scan, true);
        CHECK(with.cpu_mask == (kCpu0 | kCpu3));
        // without CapUnlocker the fourth core's share is core 2's
        const Placement without = jet2::placement_for(Role::Scan, false);
        CHECK(without.cpu_mask == (kCpu0 | kCpu2));
        for (bool cpu3 : {true, false}) {
            const Placement scan = jet2::placement_for(Role::Scan, cpu3);
            CHECK(scan.priority >= 128);   // the common queue: it may name more than one core
            CHECK(scan.fixed_priority);
            for (Role role : all_roles()) {
                // the log writer and the picture scans have no deadline
                if (role == Role::Scan || role == Role::Graffiti || role == Role::LogWriter) continue;
                CAPTURE(jet2::placement_for(role, cpu3).name);
                CHECK(jet2::placement_for(role, cpu3).priority < scan.priority);
            }
        }
    }
    jet2::set_device_thread(false);
}

// The encode thread (gxm/backend.h): every frame waits for it, and the fourth core is the system's own, whose threads took
// nine tenths of it for 35 s in a run of 2026-12-24 (one to six frames a second). So it may run wherever there is time, the core
// of the device thread that waits for it among them, and in the common queue, where the scheduler moves it.
TEST_CASE("the encode thread may use every core but the game's, below each thread that has one, above the workers") {
    for (bool device_thread : {false, true}) {
        jet2::set_device_thread(device_thread);
        const Placement encode = jet2::placement_for(Role::Encode, true);
        CHECK(encode.cpu_mask == (kCpu1 | kCpu2 | kCpu3));
        CHECK(encode.priority == 128);   // the common queue's first
        CHECK(encode.fixed_priority);
        CHECK(encode.priority < jet2::placement_for(Role::Worker, true).priority);
        CHECK(encode.priority < jet2::placement_for(Role::Scan, true).priority);
    }
    jet2::set_device_thread(false);
}

TEST_CASE("without the fourth core nothing names it, and only mixer, vblank, scan and encode thread move") {
    for (Role role : all_roles()) {
        const Placement with = jet2::placement_for(role, true);
        const Placement without = jet2::placement_for(role, false);
        CAPTURE(with.name);
        CHECK((without.cpu_mask & kCpu3) == 0);
        if (with.cpu_mask != kCpu3 && role != Role::Scan && role != Role::Encode) {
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

namespace {

// The table without the device thread, one row a role: the core mask and priority with and without the fourth core.
struct Row {
    Role role;
    unsigned with_cpu3, without_cpu3;
    int priority;
};
constexpr Row kToday[] = {
    {Role::Game, kCpu0, kCpu0, 96},          {Role::Render, kCpu1, kCpu1, 96},
    {Role::Device, kCpu1, kCpu1, 96},        {Role::DisplayQueue, kCpu2, kCpu2, 64},
    {Role::Mixer, kCpu3, kCpu2, 72},         {Role::VBlank, kCpu3, kCpu2, 70},
    {Role::AdxVsync0, kCpu2, kCpu2, 81},     {Role::AdxVsync1, kCpu2, kCpu2, 82},
    {Role::AdxSafe, kCpu2, kCpu2, 103},      {Role::AdxIdle, kCpu2, kCpu2, 85},
    {Role::Watchdog, kCpu2, kCpu2, 90},      {Role::FileStream, kCpu2, kCpu2, 112},
    {Role::IoWorker, kCpu2, kCpu2, 112},     {Role::Worker, kCpu2, kCpu2, 140},
    {Role::Graffiti, kOffGame, kOffGame, 180}, {Role::LogWriter, kOffGame, kOffGame, 185},
    {Role::Scan, kCpu0 | kCpu3, kCpu0 | kCpu2, 170},
    {Role::Encode, kOffGame | kCpu3, kOffGame, 128},
    {Role::StageList, kCpu2, kCpu2, 92},     // run in place without the fourth core (game/stage_list_glue.cpp)
    {Role::Unknown, kOffGame, kOffGame, 160},
};
static_assert(sizeof kToday / sizeof kToday[0] == (size_t)Role::Count, "a row for every role");

void check_is_today(bool cpu3) {
    for (const Row& row : kToday) {
        const Placement p = jet2::placement_for(row.role, cpu3);
        CAPTURE(p.name);
        CHECK(p.cpu_mask == (cpu3 ? row.with_cpu3 : row.without_cpu3));
        CHECK(p.priority == row.priority);
    }
}

// The device thread is on for one test.
struct DeviceThreadOn {
    DeviceThreadOn() { jet2::set_device_thread(true); }
    ~DeviceThreadOn() { jet2::set_device_thread(false); }
};

}  // namespace

TEST_CASE("without the device thread, or without the fourth core, the placements are as they were") {
    check_is_today(true);
    check_is_today(false);
    {
        const DeviceThreadOn on;
        check_is_today(false);
    }
    check_is_today(true);   // and switched off again
}

TEST_CASE("the device thread: game, device and render each have a core at 96") {
    const DeviceThreadOn on;
    const Placement game = jet2::placement_for(Role::Game, true);
    const Placement device = jet2::placement_for(Role::Device, true);
    const Placement render = jet2::placement_for(Role::Render, true);
    CHECK(game.cpu_mask == kCpu0);
    CHECK(device.cpu_mask == kCpu1);
    CHECK(render.cpu_mask == kCpu2);
    CHECK(game.priority == 96);
    CHECK(device.priority == 96);
    CHECK(render.priority == 96);
    CHECK(device.stack_bytes == 2048u * 1024);   // the main thread's size: Jet2's device layer ran on its stack
    CHECK(device.fixed_priority);

    for (Role role : all_roles()) {
        const Placement p = jet2::placement_for(role, true);
        CAPTURE(p.name);
        CHECK(p.priority >= 64);
        CHECK(p.priority <= 191);
        if (p.priority < 128) CHECK(one_bits(p.cpu_mask) == 1);
        if (role != Role::Game && role != Role::Scan) CHECK((p.cpu_mask & kCpu0) == 0);
        // on the game's and the device thread's cores nothing of an individual queue but theirs
        if (role != Role::Game && role != Role::Device && (p.cpu_mask & (kCpu0 | kCpu1))) CHECK(p.priority >= 128);
        // The mixer can be busy for 0.1 s and more without a pause, and there is no time slicing: nothing that has to
        // keep up with it may wait under it on its core. CRI feeds the music's 0.37 s buffer, the file threads feed CRI.
        // The system's threads run there too, above ours.
        if (role != Role::VBlank && role != Role::Mixer && role != Role::Watchdog && p.priority < 128)
            CHECK(p.cpu_mask != kCpu3);
    }

    // the music's and the files' threads are beside the renderer, which leaves most of its core free
    for (const Row& row : kToday) {
        const Placement p = jet2::placement_for(row.role, true);
        CAPTURE(p.name);
        CHECK(p.priority == row.priority);
        switch (row.role) {
        case Role::Mixer:
        case Role::VBlank:
        case Role::Watchdog:
            CHECK(p.cpu_mask == kCpu3);
            break;
        case Role::Worker:
            CHECK(p.cpu_mask == (kCpu2 | kCpu3));
            break;
        case Role::Graffiti:
        case Role::LogWriter:
        case Role::Unknown:
            CHECK(p.cpu_mask == kOffGame);
            break;
        case Role::DisplayQueue:
        case Role::AdxVsync0:
        case Role::AdxVsync1:
        case Role::AdxSafe:
        case Role::AdxIdle:
        case Role::FileStream:
        case Role::IoWorker:
            CHECK(p.cpu_mask == kCpu2);
            break;
        default:
            break;
        }
    }
}
