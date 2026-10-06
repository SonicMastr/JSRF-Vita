// game::orig (spec M7 §1 criterion 1): calling a function by address with each convention MSVC x86 has. Host
// functions stand in for game code; with no guest code range the call runs in place.
#include <doctest/doctest.h>

#include <cstdint>

#include "../xkrnl/kernel_fixture.h"
#include "game/ab.h"
#include "game/orig.h"

namespace {

float __cdecl scaled(int x, float scale) {
    return float(x) * scale;
}

uint64_t __stdcall wide(uint32_t high, uint32_t low) {
    return (uint64_t(high) << 32) | low;
}

// MSVC fastcall: a and c go in ECX and EDX (b is wider than a dword, so it goes on the stack), d on the stack too.
int __fastcall mixed(int a, uint64_t b, int c, int d) {
    return a * 1000 + int(b) * 100 + c * 10 + d;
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

}  // namespace

TEST_CASE("orig: cdecl and stdcall arguments go on the stack, and float and 64-bit results come back") {
    KernelFixture f;
    CHECK(game::orig<float(__cdecl*)(int, float)>(address_of(reinterpret_cast<const void*>(&scaled)))(3, 0.5f) ==
          1.5f);
    CHECK(game::orig<uint64_t(__stdcall*)(uint32_t, uint32_t)>(address_of(reinterpret_cast<const void*>(&wide)))(
              0x11223344u, 0x55667788u) == 0x1122334455667788ull);
}

TEST_CASE("orig: fastcall puts the first two dword parameters in ECX and EDX, skipping wider ones") {
    KernelFixture f;
    const auto call = game::orig<int(__fastcall*)(int, uint64_t, int, int)>(
        address_of(reinterpret_cast<const void*>(&mixed)));
    CHECK(call(1, 2, 3, 4) == 1234);
}

TEST_CASE("orig: thiscall puts `this` in ECX") {
    KernelFixture f;
    Counter counter{40};
    const uint32_t add = address_of(game::detail::member_address(&Counter::add));
    CHECK(game::orig<int(__thiscall*)(Counter*, int)>(add)(&counter, 2) == 42);
    CHECK(counter.total == 42);
}
