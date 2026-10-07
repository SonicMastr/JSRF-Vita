// The A/B entries (game/hybrid/ab.h, spec M7 criterion 3) with stand-in host services: the original runs through
// xkrnl::call_guest_regs, as host/patch/ab_harness.cpp runs it, and the comparison records both results. This checks
// that each entry hands the original exactly the arguments the game passed it, in the registers and stack slots of
// its convention, methods and pointer parameters included (host/patch/ab_harness.cpp accepts those only with a
// footprint, spec M9-D7).
#include <doctest/doctest.h>

#include <cstdint>

#include "../xkrnl/kernel_fixture.h"
#include "game/hybrid/ab.h"
#include "game/hybrid/bindings.h"

namespace {

struct Recorded {
    xkrnl::GuestRegs original, replacement;
    int compares = 0;
};
Recorded g_recorded;
const void* g_original = nullptr;   // the code the stand-in run_original calls

bool always_due(const void*) {
    return true;
}

xkrnl::GuestRegs call_original(const void*, const uint32_t* args, uint32_t count, xkrnl::GuestRegs in) {
    return xkrnl::call_guest_regs(g_original, args, count, in);
}

void record(const void*, const xkrnl::GuestRegs& original, const xkrnl::GuestRegs& replacement) {
    g_recorded.original = original;
    g_recorded.replacement = replacement;
    ++g_recorded.compares;
}

const game::AbServices kServices{&always_due, &call_original, &record};

// Installs the stand-in services for one test.
struct Services {
    explicit Services(const void* original) {
        g_recorded = Recorded{};
        g_original = original;
        game::set_ab_services(&kServices);
    }
    ~Services() { game::set_ab_services(nullptr); }
};

struct Adder {
    int base;
    int __thiscall original_add(int n, const int& extra) { return base + n + extra; }
    int __thiscall wrong_add(int n, const int& extra) { return base + n + extra + 1; }
};

// A thiscall original and a portable function bound to it (spec M12-D4), off by one so both results show.
struct Counter {
    int base;
    int __thiscall original_scale(int n) { return base * n; }
};
int portable_scale(Counter* self, int n) {
    return self->base * n + 1;
}

// A float first: MSVC passes it on the stack and the int after it in ECX.
int __fastcall original_mix(float f, int i, int j) {
    return int(f * 10) + i * 100 + j * 1000;
}
int __fastcall wrong_mix(float f, int i, int j) {
    return int(f * 10) + i * 100 + j * 1000 + 1;
}

}  // namespace

TEST_CASE("A/B entries: a method's this and a reference reach the original, and both results are compared") {
    KernelFixture f;
    Services services(game::detail::member_address(&Adder::original_add));
    Adder adder{5};
    const int extra = 10;
    // The game calls the entry as the method it replaces: thiscall, `this` in ECX.
    const auto entry = reinterpret_cast<int(__thiscall*)(Adder*, int, const int&)>(
        &game::detail::Ab<&Adder::wrong_add>::entry);
    CHECK(entry(&adder, 2, extra) == 18);   // the replacement's result goes on
    CHECK(g_recorded.compares == 1);
    CHECK(g_recorded.original.eax == 17u);
    CHECK(g_recorded.replacement.eax == 18u);
}

TEST_CASE("A/B entries: a fastcall float takes no register, so the original gets the ints in ECX and EDX") {
    KernelFixture f;
    Services services(reinterpret_cast<const void*>(&original_mix));
    const auto entry = &game::detail::Ab<&wrong_mix>::entry;
    CHECK(entry(1.5f, 2, 3) == 3216);
    CHECK(g_recorded.compares == 1);
    CHECK(g_recorded.original.eax == 3215u);
    CHECK(g_recorded.replacement.eax == 3216u);
}

TEST_CASE("A/B entries: a thiscall row through its binding (spec M12-D4) gives the original this in ECX and the rest on "
          "the stack") {
    KernelFixture f;
    Services services(game::detail::member_address(&Counter::original_scale));
    Counter counter{7};
    // The game calls the row's A/B entry as the method it replaces: thiscall, `this` in ECX, EDX whatever it holds.
    const auto entry = reinterpret_cast<int(__thiscall*)(Counter*, int)>(
        &game::detail::Ab<&game::detail::Thiscall<&portable_scale>::entry>::entry);
    CHECK(entry(&counter, 3) == 22);
    CHECK(g_recorded.compares == 1);
    CHECK(g_recorded.original.eax == 21u);
    CHECK(g_recorded.replacement.eax == 22u);
}
