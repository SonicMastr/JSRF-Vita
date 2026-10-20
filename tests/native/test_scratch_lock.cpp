// Spec M19-D4 stage 2 task 2 (host_native/runtime/scratch_lock.h): the 19 users of the transform scratch call the hook
// (the overlapped draw's join) before they run on any thread but the draw thread. The wrapped functions here are host
// probes installed in the slots of the recompiler's fixture translation (tests/recomp/fixtures.py).
#include <doctest/doctest.h>
#include <game/recomp/runtime.h>
#include <recomp_generated.h>
#include <scratch_lock.h>
#include <xmem/thread_tag.h>

#include <cstdint>
#include <string>
#include <thread>
#include <vector>

#include "native_fixture.h"

namespace {

constexpr uint32_t kFirst = 0x00011000;   // fixture slots the probes take
constexpr uint32_t kSecond = 0x00011200;

struct ScratchFixture : NativeFixture {
    ScratchFixture() { game::recomp::fixtures::register_translation(); }
    ~ScratchFixture() { native::clear_scratch_hook(); }
};

game::recomp::Function slot_of(uint32_t address) {
    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return *entries[i].slot;
    return nullptr;
}

// What happened, in order: 'h' the hook, 'f' the first probe, 's' the second.
std::vector<char> g_order;
void hook() { g_order.push_back('h'); }
void first(game::recomp::Cpu&) { g_order.push_back('f'); }
void second(game::recomp::Cpu&) { g_order.push_back('s'); }

}  // namespace

TEST_CASE("M19-D4: off the draw thread a wrapped scratch user calls the hook first; on it, it only runs") {
    ScratchFixture f;
    REQUIRE(native::override_with_function(kFirst, &first));
    REQUIRE(native::override_with_function(kSecond, &second));
    std::string error;
    const uint32_t wrapped[] = {kFirst, kSecond};
    REQUIRE(native::install_scratch_hook(wrapped, 2, &hook, error));
    g_order.clear();
    game::recomp::Cpu c;
    slot_of(kFirst)(c);
    slot_of(kSecond)(c);
    CHECK(g_order == std::vector<char>{'h', 'f', 'h', 's'});
    g_order.clear();
    std::thread draw([] {
        xmem::set_thread_tag(xmem::kDrawThreadTag);
        game::recomp::Cpu d;
        slot_of(kFirst)(d);
    });
    draw.join();
    CHECK(g_order == std::vector<char>{'f'});
}

TEST_CASE("M19-D4: the scratch hook refuses an address with no slot") {
    ScratchFixture f;
    std::string error;
    const uint32_t wrapped[] = {0x00013930};   // not in the fixture translation
    CHECK_FALSE(native::install_scratch_hook(wrapped, 1, &hook, error));
    CHECK(error == "native scratch hook: the translation has no slot at 0x00013930");
}
