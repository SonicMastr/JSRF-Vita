// A/B mode (spec M7 §1 criterion 3): the original and the replacement run on the same state, and the first
// difference in registers or memory stops the run. Host functions stand in for game code: the "original" sits behind
// a JMP at a site in an executable buffer, as a game function's entry would, and the row replaces that site.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <cstring>
#include <string>
#include <vector>

#include "../xkrnl/kernel_fixture.h"
#include "game/replacements.h"
#include "patch/ab_harness.h"
#include "patch/game_replacements.h"
#include "patch/x86.h"

using namespace host;

namespace {

uint32_t g_globals[4] = {};   // the compared memory, reported at guest address 0x1000

uint32_t __cdecl original_step(uint32_t k) {
    g_globals[0] += k;
    return g_globals[0] * 2;
}
uint32_t __cdecl good_step(uint32_t k) {
    g_globals[0] += k;
    return g_globals[0] * 2;
}
uint32_t __cdecl wrong_result(uint32_t k) {
    g_globals[0] += k;
    return g_globals[0] * 3;
}
uint32_t __cdecl wrong_memory(uint32_t k) {
    g_globals[0] += k;
    g_globals[1] = 7;
    return g_globals[0] * 2;
}
float __cdecl original_unit() {
    return 0.5f;
}
float __cdecl wrong_unit() {
    return 0.25f;
}

int __fastcall original_fast(int a, int b, int c) {
    return a * 100 + b * 10 + c;
}
int __fastcall wrong_fast(int a, int b, int c) {
    return a * 100 + b * 10 + c + 1;
}
struct Adder {
    int base;
    int __thiscall original_add(int n) { return base + n; }
    int __thiscall wrong_add(int n) { return base + n + 1; }
};

// A site in executable memory whose first bytes are a JMP to `original`: the "original function" a row replaces.
struct Site {
    uint8_t* code = nullptr;
    std::string bytes;
    explicit Site(const void* original) {
        code = static_cast<uint8_t*>(xplat_vm_reserve(nullptr, 0x1000, 1));
        xplat_vm_commit(code, 0x1000, XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC);
        const auto jmp = patch::encode_rel32(patch::kOpJmpRel32, uintptr_t(code), uintptr_t(original));
        std::memcpy(code, jmp.data(), jmp.size());
        bytes = patch::hex_bytes(code, jmp.size());
    }
    ~Site() { xplat_vm_release(code); }
    uint32_t address() const { return uint32_t(uintptr_t(code)); }
    loader::VaSpan span() const { return loader::VaSpan{code, address(), 0x1000}; }
};

// Patches `row` at `site` under A/B and starts the harness, recording what it would stop the run with.
struct AbRun {
    std::vector<std::string> stops;
    AbRun(const game::Replacement& row, const Site& site, uint32_t every) {
        std::string err;
        const std::vector<const game::Replacement*> rows{&row};
        REQUIRE_MESSAGE(patch::apply_game_replacements(rows, rows, site.span(), [](uint32_t t) { return t; }, err),
                        err);
        patch::AbConfig config;
        config.rows = rows;
        config.every = every;
        config.code = site.span();
        config.regions = {patch::AbRegion{0x1000, reinterpret_cast<uint8_t*>(g_globals), uint32_t(sizeof g_globals)}};
        config.stop = [this](const std::string& line) { stops.push_back(line); };
        REQUIRE_MESSAGE(patch::start_ab(config, err), err);
    }
    ~AbRun() { patch::stop_ab(); }
};

}  // namespace

TEST_CASE("A/B: a replacement that does what the original does passes, and its effect happens once") {
    KernelFixture f;
    std::memset(g_globals, 0, sizeof g_globals);
    Site site(reinterpret_cast<const void*>(&original_step));
    const game::Replacement row = JSRF_REPLACE(site.address(), good_step, site.bytes.c_str());
    AbRun run(row, site, 1);
    const auto call = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(site.code);
    CHECK(call(1) == 2);
    CHECK(call(2) == 6);
    CHECK(g_globals[0] == 3u);   // the original's run was undone; only the replacement's stays
    CHECK(run.stops.empty());
    CHECK(patch::ab_comparisons() == 2);
    CHECK(patch::ab_summary() == "A/B: 2 comparisons");
    CHECK(site.code[0] == patch::kOpJmpRel32);   // the JMP to the A/B entry is back after each original call
}

TEST_CASE("A/B: a different result stops the run, naming the function, the call and the registers") {
    KernelFixture f;
    std::memset(g_globals, 0, sizeof g_globals);
    Site site(reinterpret_cast<const void*>(&original_step));
    const game::Replacement row = JSRF_REPLACE(site.address(), wrong_result, site.bytes.c_str());
    AbRun run(row, site, 1);
    reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(site.code)(1);
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: wrong_result differs from the original at call 1: EAX: original 0x00000002, "
                          "replacement 0x00000003");
}

TEST_CASE("A/B: a different write to the compared memory stops the run at its address") {
    KernelFixture f;
    std::memset(g_globals, 0, sizeof g_globals);
    Site site(reinterpret_cast<const void*>(&original_step));
    const game::Replacement row = JSRF_REPLACE(site.address(), wrong_memory, site.bytes.c_str());
    AbRun run(row, site, 1);
    reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(site.code)(1);
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: wrong_memory differs from the original at call 1: memory at 0x00001004: original "
                          "0x00000000, replacement 0x00000007");
}

TEST_CASE("A/B: a float result is compared as the float the caller stores (ST0)") {
    KernelFixture f;
    Site site(reinterpret_cast<const void*>(&original_unit));
    const game::Replacement row = JSRF_REPLACE(site.address(), wrong_unit, site.bytes.c_str());
    AbRun run(row, site, 1);
    CHECK(reinterpret_cast<float(__cdecl*)()>(site.code)() == 0.25f);   // the replacement's result goes on
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: wrong_unit differs from the original at call 1: ST0: original 0.5, replacement 0.25");
}

TEST_CASE("A/B: only every nth call is compared") {
    KernelFixture f;
    std::memset(g_globals, 0, sizeof g_globals);
    Site site(reinterpret_cast<const void*>(&original_step));
    const game::Replacement row = JSRF_REPLACE(site.address(), good_step, site.bytes.c_str());
    AbRun run(row, site, 3);
    const auto call = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(site.code);
    for (int i = 0; i < 7; ++i) call(1);
    CHECK(patch::ab_comparisons() == 2);   // calls 3 and 6
    CHECK(g_globals[0] == 7u);
    patch::stop_ab();
    CHECK(patch::ab_summary().empty());   // A/B off
}

TEST_CASE("A/B: the original gets a fastcall's ECX and EDX, and a method's `this`") {
    KernelFixture f;
    Site fast(reinterpret_cast<const void*>(&original_fast));
    const game::Replacement fast_row = JSRF_REPLACE(fast.address(), wrong_fast, fast.bytes.c_str());
    {
        AbRun run(fast_row, fast, 1);
        CHECK(reinterpret_cast<int(__fastcall*)(int, int, int)>(fast.code)(1, 2, 3) == 124);
        REQUIRE(run.stops.size() == 1);
        CHECK(run.stops[0] == "A/B: wrong_fast differs from the original at call 1: EAX: original 0x0000007B, "
                              "replacement 0x0000007C");
    }
    Site method(game::detail::member_address(&Adder::original_add));
    const game::Replacement method_row = JSRF_REPLACE_METHOD(method.address(), Adder, wrong_add, method.bytes.c_str());
    AbRun run(method_row, method, 1);
    Adder adder{5};
    CHECK(reinterpret_cast<int(__thiscall*)(Adder*, int)>(method.code)(&adder, 2) == 8);
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: wrong_add differs from the original at call 1: EAX: original 0x00000007, "
                          "replacement 0x00000008");
}
