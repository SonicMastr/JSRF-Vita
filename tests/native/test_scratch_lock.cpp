// Spec M19-D4 stage 2 task 2 (host_native/runtime/scratch_lock.h): the 19 users of the transform scratch run under one
// recursive lock while the draw thread overlaps the update. The wrapped functions here are host probes installed in the
// slots of the recompiler's fixture translation (tests/recomp/fixtures.py).
#include <doctest/doctest.h>
#include <game/recomp/runtime.h>
#include <recomp_generated.h>
#include <scratch_lock.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>
#include <thread>

#include "native_fixture.h"

namespace {

constexpr uint32_t kFirst = 0x00011000;    // fixture slots the probes take
constexpr uint32_t kSecond = 0x00011200;

struct ScratchFixture : NativeFixture {
    ScratchFixture() { game::recomp::fixtures::register_translation(); }
    ~ScratchFixture() { native::clear_scratch_lock(); }
};

game::recomp::Function slot_of(uint32_t address) {
    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return *entries[i].slot;
    return nullptr;
}

std::atomic<int> g_inside{0};
std::atomic<int> g_most_inside{0};
std::atomic<int> g_calls{0};
uint32_t g_depth_seen = 0;

// Inside one "use of the scratch": counts how many threads are in at once.
void probe(game::recomp::Cpu&) {
    const int now = ++g_inside;
    int most = g_most_inside.load();
    while (now > most && !g_most_inside.compare_exchange_weak(most, now)) {
    }
    std::this_thread::sleep_for(std::chrono::microseconds(50));
    ++g_calls;
    --g_inside;
}

// Calls the second wrapped function from inside the first, on one thread.
void outer(game::recomp::Cpu& c) {
    slot_of(kSecond)(c);
}
void inner(game::recomp::Cpu&) {
    g_depth_seen = native::scratch_lock_depth();
}

}  // namespace

TEST_CASE("M19-D4: wrapped scratch users never run on two threads at once") {
    ScratchFixture f;
    REQUIRE(native::override_with_function(kFirst, &probe));
    std::string error;
    const uint32_t wrapped[] = {kFirst};
    REQUIRE(native::install_scratch_lock(wrapped, 1, error));
    g_inside = g_most_inside = g_calls = 0;
    auto run = [] {
        game::recomp::Cpu c;
        for (int i = 0; i < 200; ++i) slot_of(kFirst)(c);
    };
    std::thread a(run), b(run);
    a.join();
    b.join();
    CHECK(g_calls == 400);
    CHECK(g_most_inside == 1);
    CHECK(native::scratch_lock_depth() == 0);
}

TEST_CASE("M19-D4: a wrapped scratch user may call another on the same thread (the lock is recursive)") {
    ScratchFixture f;
    REQUIRE(native::override_with_function(kFirst, &outer));
    REQUIRE(native::override_with_function(kSecond, &inner));
    std::string error;
    const uint32_t wrapped[] = {kFirst, kSecond};
    REQUIRE(native::install_scratch_lock(wrapped, 2, error));
    game::recomp::Cpu c;
    g_depth_seen = 0;
    slot_of(kFirst)(c);
    CHECK(g_depth_seen == 2);
    CHECK(native::scratch_lock_depth() == 0);
}

TEST_CASE("M19-D4: the scratch lock refuses an address with no slot") {
    ScratchFixture f;
    std::string error;
    const uint32_t wrapped[] = {0x00013930};   // not in the fixture translation
    CHECK_FALSE(native::install_scratch_lock(wrapped, 1, error));
    CHECK(error == "native scratch lock: the translation has no slot at 0x00013930");
}
