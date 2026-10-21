// The hybrid host's guest-call service (spec M20-D2, game/hybrid/src/guest_services.cpp): game::guest's calls reach
// the code at the target with each convention's registers and stack, and bring back EAX, EDX:EAX and ST0. Host
// functions stand in for game code; with no guest code range the call runs in place (as game::orig's tests do).
#include <doctest/doctest.h>

#include <cstdint>

#include "../xkrnl/kernel_fixture.h"
#include "game/guest.h"
#include "game/hybrid/guest_services.h"
#include "game/hybrid/ab.h"

namespace {

int __cdecl add_cdecl(int a, int b) {
    return a + b;
}
uint64_t __stdcall wide_stdcall(uint32_t high, uint32_t low) {
    return (uint64_t(high) << 32) | low;
}
int __fastcall fast(int a, int b, int c) {
    return a * 100 + b * 10 + c;
}
float __cdecl half(int x) {
    return float(x) * 0.5f;
}
struct Counter {
    int total;
    int __thiscall add(int n) {
        total += n;
        return total;
    }
};

uint32_t address_of(const void* p) {
    return uint32_t(uintptr_t(p));
}

struct Installed {
    Installed() { game::hybrid::install_guest_services(); }
    ~Installed() { game::guest::set_services(nullptr); }
};

}  // namespace

TEST_CASE("hybrid guest calls: each convention's registers and stack, and the result registers") {
    KernelFixture f;
    Installed installed;
    CHECK(game::guest::call_cdecl(address_of(reinterpret_cast<const void*>(&add_cdecl)), {40, 2}) == 42);
    CHECK(game::guest::call_fastcall(address_of(reinterpret_cast<const void*>(&fast)), 1, 2, {3}) == 123);
    Counter counter{40};
    const uint32_t add = address_of(game::detail::member_address(&Counter::add));
    CHECK(game::guest::thiscall(add, address_of(&counter), {2}) == 42);
    CHECK(counter.total == 42);

    game::guest::Call wide;
    wide.target = address_of(reinterpret_cast<const void*>(&wide_stdcall));
    wide.convention = game::guest::Convention::Stdcall;
    wide.result = game::guest::ResultKind::EdxEax;
    const uint32_t words[] = {0x11223344u, 0x55667788u};
    wide.args = words;
    wide.count = 2;
    const game::guest::Returned w = game::guest::call(wide);
    CHECK(w.edx == 0x11223344u);
    CHECK(w.eax == 0x55667788u);

    game::guest::Call fl;
    fl.target = address_of(reinterpret_cast<const void*>(&half));
    fl.result = game::guest::ResultKind::Float;
    const uint32_t three[] = {3};
    fl.args = three;
    fl.count = 1;
    CHECK(game::guest::call(fl).st0 == 1.5);
}
