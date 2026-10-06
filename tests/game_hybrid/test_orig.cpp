// game::orig (spec M7 §1 criterion 1): calling a function by address with each convention MSVC x86 has. Host
// functions stand in for game code; with no guest code range the call runs in place.
#include <doctest/doctest.h>

#include <cstdint>

#include "../xkrnl/kernel_fixture.h"
#include "game/hybrid/ab.h"
#include "game/hybrid/orig.h"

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

// MSVC fastcall puts only integers, enums, pointers and references in ECX/EDX: a float or a structure goes on the
// stack and takes no register, so the int after it goes in ECX.
int __fastcall float_first(float f, int i) {
    return int(f * 10) + i * 100;
}

struct Pair16 {
    int16_t a, b;   // 4 bytes, but a structure
};

int __fastcall struct_first(Pair16 p, int i) {
    return p.a + p.b * 10 + i * 100;
}

// A reference is passed as the address of its object: on the stack for cdecl, in a register for fastcall.
struct Vec3 {
    float x, y, z;
};

float __cdecl scaled_sum(const Vec3& v, int scale) {
    return (v.x + v.y + v.z) * float(scale);
}

int __fastcall store_through(int& out, int value) {
    out = value;
    return value + 1;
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

TEST_CASE("orig: a float or a structure first in fastcall goes on the stack, and the int after it in ECX") {
    KernelFixture f;
    CHECK(game::orig<int(__fastcall*)(float, int)>(address_of(reinterpret_cast<const void*>(&float_first)))(1.5f, 2) ==
          215);
    CHECK(game::orig<int(__fastcall*)(Pair16, int)>(address_of(reinterpret_cast<const void*>(&struct_first)))(
              Pair16{1, 2}, 3) == 321);
}

TEST_CASE("orig: a reference parameter is passed as its object's address") {
    KernelFixture f;
    const Vec3 v{1.0f, 2.0f, 3.0f};
    CHECK(game::orig<float(__cdecl*)(const Vec3&, int)>(address_of(reinterpret_cast<const void*>(&scaled_sum)))(v, 2) ==
          12.0f);
    int out = 0;
    CHECK(game::orig<int(__fastcall*)(int&, int)>(address_of(reinterpret_cast<const void*>(&store_through)))(out, 5) ==
          6);
    CHECK(out == 5);
}
