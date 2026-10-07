// A/B mode (spec M7 §1 criterion 3): the original and the replacement run on the same state, and the first
// difference in registers or memory stops the run. Host functions stand in for game code: the "original" sits behind
// a JMP at a site in an executable buffer, as a game function's entry would, and the row replaces that site.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../xkrnl/kernel_fixture.h"
#include "game/hybrid/replacements.h"
#include "patch/ab_harness.h"
#include "patch/game_replacements.h"
#include "patch/x86.h"

using namespace host;

namespace {

// A/B runs real x86 code on host memory, which needs the hybrid host's layout: xmem's base 0 (spec M14-D1).
struct HybridKernelFixture : KernelFixture {
    HybridKernelFixture() : KernelFixture({}, false, 0, test_support::GuestLayout::Identity) {}
};

uint32_t g_globals[4] = {};   // the compared memory, reported at guest address 0x1000
uint64_t g_activity = 0;      // the stand-in kernel activity count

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
bool __cdecl returns_true() {
    return true;
}
bool __cdecl returns_false() {
    return false;
}
uint32_t __cdecl original_waits(uint32_t k) {
    ++g_activity;   // as if the original had reached a preemption point
    return k;
}
uint32_t __cdecl same_as_waits(uint32_t k) {
    return k;
}
void __cdecl takes_pointer(uint32_t* p) {
    *p = 1;
}

// Memory outside the compared globals that a function writes through its pointer argument (spec M9-D7).
uint32_t g_outside[4] = {};
void __cdecl original_fill(uint32_t* p) {
    p[0] += 5;
    g_globals[0] += 1;
}
void __cdecl good_fill(uint32_t* p) {
    p[0] += 5;
    g_globals[0] += 1;
}
void __cdecl wrong_fill(uint32_t* p) {
    p[0] += 6;
    g_globals[0] += 1;
}
void __fastcall original_fast_fill(uint32_t* p, uint32_t v) {
    p[1] = v;
}
void __fastcall wrong_fast_fill(uint32_t* p, uint32_t v) {
    p[1] = v + 1;
}
// Footprints: the 16 bytes the first stack argument points to, the 16 bytes ECX points to, and nothing.
void first_argument_16_bytes(const game::FootprintCall& call, game::Footprint& out) {
    out.add(call.stack[0], 16);
}
void ecx_16_bytes(const game::FootprintCall& call, game::Footprint& out) {
    out.add(call.ecx, 16);
}
void writes_nothing_outside(const game::FootprintCall&, game::Footprint&) {}
void too_many_regions(const game::FootprintCall& call, game::Footprint& out) {
    for (int i = 0; i < 9; ++i) out.add(call.stack[0], 4);
}

std::string hex_address(const void* p) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", unsigned(uintptr_t(p)));
    return text;
}
struct Adder {
    int base;
    int __thiscall add(int n) { return base + n; }
};

// A site in executable memory: the "original function" a row replaces.
struct Site {
    uint8_t* code = nullptr;
    std::string bytes;   // the row's bytes: the site's first ones
    Site() {
        code = static_cast<uint8_t*>(xplat_vm_reserve(nullptr, 0x1000, 1));
        xplat_vm_commit(code, 0x1000, XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC);
    }
    // A JMP to a host function.
    explicit Site(const void* original) : Site() {
        const auto jmp = patch::encode_rel32(patch::kOpJmpRel32, uintptr_t(code), uintptr_t(original));
        std::memcpy(code, jmp.data(), jmp.size());
        bytes = patch::hex_bytes(code, jmp.size());
    }
    // Machine code of its own.
    explicit Site(const std::vector<uint8_t>& machine_code) : Site() {
        std::memcpy(code, machine_code.data(), machine_code.size());
        bytes = patch::hex_bytes(code, machine_code.size());
    }
    ~Site() { xplat_vm_release(code); }
    uint32_t address() const { return uint32_t(uintptr_t(code)); }
    loader::VaSpan span() const { return loader::VaSpan{code, address(), 0x1000}; }
};

patch::AbConfig config_for(const std::vector<const game::Replacement*>& rows, const Site& site, uint32_t every,
                           std::vector<std::string>& stops) {
    patch::AbConfig config;
    config.rows = rows;
    config.every = every;
    config.code = site.span();
    config.regions = {patch::AbRegion{0x1000, reinterpret_cast<uint8_t*>(g_globals), uint32_t(sizeof g_globals)}};
    config.stop = [&stops](const std::string& line) { stops.push_back(line); };
    config.kernel_activity = [] { return g_activity; };
    return config;
}

// The register-keeping stubs the patched sites jump to (spec M12-D13); they live as long as the tests.
patch::ExecArena& stubs() {
    static patch::ExecArena arena;
    return arena;
}

// Patches `row` at `site` under A/B and starts the harness, recording what it would stop the run with.
struct AbRun {
    std::vector<std::string> stops;
    AbRun(const game::Replacement& row, const Site& site, uint32_t every) {
        std::string err;
        const std::vector<const game::Replacement*> rows{&row};
        REQUIRE_MESSAGE(patch::apply_game_replacements(rows, rows, site.span(), [](uint32_t t) { return t; }, stubs(), err),
                        err);
        REQUIRE_MESSAGE(patch::start_ab(config_for(rows, site, every, stops), err), err);
    }
    ~AbRun() { patch::stop_ab(); }
};

}  // namespace

TEST_CASE("A/B: a replacement that does what the original does passes, and its effect happens once") {
    HybridKernelFixture f;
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
    CHECK(patch::ab_summary() == "A/B: 2 comparisons (good_step 2)");
    CHECK(site.code[0] == patch::kOpJmpRel32);   // the JMP to the A/B entry is back after each original call
}

TEST_CASE("A/B: a different result stops the run, naming the function, the call and the registers") {
    HybridKernelFixture f;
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
    HybridKernelFixture f;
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
    HybridKernelFixture f;
    Site site(reinterpret_cast<const void*>(&original_unit));
    const game::Replacement row = JSRF_REPLACE(site.address(), wrong_unit, site.bytes.c_str());
    AbRun run(row, site, 1);
    CHECK(reinterpret_cast<float(__cdecl*)()>(site.code)() == 0.25f);   // the replacement's result goes on
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: wrong_unit differs from the original at call 1: ST0: original 0.5, replacement 0.25");
}

TEST_CASE("A/B: a bool result is compared by its own byte, whatever the original left in EAX's upper bytes") {
    HybridKernelFixture f;
    // mov eax, 0x12345601; ret: what MSVC's `mov al, 1` can leave behind in a bool function.
    const std::vector<uint8_t> true_with_garbage = {0xB8, 0x01, 0x56, 0x34, 0x12, 0xC3};
    Site site(true_with_garbage);
    const game::Replacement good = JSRF_REPLACE(site.address(), returns_true, site.bytes.c_str());
    {
        AbRun run(good, site, 1);
        CHECK(reinterpret_cast<bool(__cdecl*)()>(site.code)());
        CHECK(run.stops.empty());
    }
    Site again(true_with_garbage);
    const game::Replacement bad = JSRF_REPLACE(again.address(), returns_false, again.bytes.c_str());
    AbRun run(bad, again, 1);
    reinterpret_cast<bool(__cdecl*)()>(again.code)();
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: returns_false differs from the original at call 1: EAX: original 0x00000001, "
                          "replacement 0x00000000");
}

TEST_CASE("A/B: the first call is compared, then every nth (spec M9-D7)") {
    HybridKernelFixture f;
    std::memset(g_globals, 0, sizeof g_globals);
    Site site(reinterpret_cast<const void*>(&original_step));
    const game::Replacement row = JSRF_REPLACE(site.address(), good_step, site.bytes.c_str());
    AbRun run(row, site, 3);
    const auto call = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(site.code);
    for (int i = 0; i < 7; ++i) call(1);
    CHECK(patch::ab_comparisons() == 3);   // calls 1, 4 and 7: a function called once is still compared
    CHECK(g_globals[0] == 7u);
    patch::stop_ab();
    CHECK(patch::ab_summary().empty());   // A/B off
}

TEST_CASE("A/B: the original gets a fastcall's ECX and EDX") {
    HybridKernelFixture f;
    Site site(reinterpret_cast<const void*>(&original_fast));
    const game::Replacement row = JSRF_REPLACE(site.address(), wrong_fast, site.bytes.c_str());
    AbRun run(row, site, 1);
    CHECK(reinterpret_cast<int(__fastcall*)(int, int, int)>(site.code)(1, 2, 3) == 124);
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: wrong_fast differs from the original at call 1: EAX: original 0x0000007B, "
                          "replacement 0x0000007C");
}

TEST_CASE("A/B: an original that lets other code run cannot be compared, and says so (spec M7-D4)") {
    HybridKernelFixture f;
    Site site(reinterpret_cast<const void*>(&original_waits));
    const game::Replacement row = JSRF_REPLACE(site.address(), same_as_waits, site.bytes.c_str());
    AbRun run(row, site, 1);
    reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(site.code)(4);
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: same_as_waits's original let other code run at call 1 (the run token or the virtual "
                          "clock moved), so A/B cannot compare it (spec M7-D4)");
}

TEST_CASE("A/B refuses a method or a pointer parameter without a footprint, and a function two rows share") {
    HybridKernelFixture f;
    Site site(reinterpret_cast<const void*>(&original_step));
    Site other(reinterpret_cast<const void*>(&original_step));
    std::vector<std::string> stops;
    std::string err;
    const game::Replacement pointer = JSRF_REPLACE(site.address(), takes_pointer, site.bytes.c_str());
    CHECK_FALSE(patch::start_ab(config_for({&pointer}, site, 1, stops), err));
    CHECK(err == "A/B: takes_pointer takes a pointer or `this` and declares no footprint, so its writes through it "
                 "would not be compared (spec M7-D5, M9-D7)");
    const game::Replacement method = JSRF_REPLACE_METHOD(site.address(), Adder, add, site.bytes.c_str());
    CHECK_FALSE(patch::start_ab(config_for({&method}, site, 1, stops), err));
    CHECK(err == "A/B: Adder::add takes a pointer or `this` and declares no footprint, so its writes through it "
                 "would not be compared (spec M7-D5, M9-D7)");
    // With a footprint both are accepted (spec M9-D7).
    const game::Replacement declared = game::with_footprint(pointer, first_argument_16_bytes);
    CHECK(patch::start_ab(config_for({&declared}, site, 1, stops), err));
    patch::stop_ab();
    const game::Replacement declared_method = game::with_footprint(method, writes_nothing_outside);
    CHECK(patch::start_ab(config_for({&declared_method}, site, 1, stops), err));
    patch::stop_ab();
    const game::Replacement first = JSRF_REPLACE(site.address(), good_step, site.bytes.c_str());
    const game::Replacement second = JSRF_REPLACE(other.address(), good_step, other.bytes.c_str());
    CHECK_FALSE(patch::start_ab(config_for({&first, &second}, site, 1, stops), err));
    CHECK(err == "A/B: good_step shares its function with another row");
    CHECK(patch::ab_summary().empty());   // nothing was started
}

TEST_CASE("A/B refuses a row marked lockstep-only, with its reason (spec M11-D3)") {
    HybridKernelFixture f;
    Site site(reinterpret_cast<const void*>(&original_step));
    std::vector<std::string> stops;
    std::string err;
    const game::Replacement row =
        game::lockstep_only(JSRF_REPLACE(site.address(), good_step, site.bytes.c_str()), "it reserves pages");
    CHECK_FALSE(patch::start_ab(config_for({&row}, site, 1, stops), err));
    CHECK(err == "A/B: good_step is checked by lockstep only: it reserves pages (spec M11-D3)");
    CHECK(patch::ab_summary().empty());
}

TEST_CASE("A/B: a footprint's regions are compared and restored like the globals (spec M9-D7)") {
    HybridKernelFixture f;
    std::memset(g_globals, 0, sizeof g_globals);
    std::memset(g_outside, 0, sizeof g_outside);
    Site site(reinterpret_cast<const void*>(&original_fill));
    const auto call = reinterpret_cast<void(__cdecl*)(uint32_t*)>(site.code);
    {
        const game::Replacement row =
            game::with_footprint(JSRF_REPLACE(site.address(), good_fill, site.bytes.c_str()), first_argument_16_bytes);
        AbRun run(row, site, 1);
        call(g_outside);
        CHECK(run.stops.empty());
        CHECK(g_outside[0] == 5u);   // the original's write was undone: the effect happens once
        CHECK(g_globals[0] == 1u);
    }
    Site again(reinterpret_cast<const void*>(&original_fill));
    const game::Replacement row =
        game::with_footprint(JSRF_REPLACE(again.address(), wrong_fill, again.bytes.c_str()), first_argument_16_bytes);
    AbRun run(row, again, 1);
    std::memset(g_outside, 0, sizeof g_outside);
    reinterpret_cast<void(__cdecl*)(uint32_t*)>(again.code)(g_outside);
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: wrong_fill differs from the original at call 1: memory at " + hex_address(g_outside) +
                              ": original 0x00000005, replacement 0x00000006");
}

TEST_CASE("A/B: a fastcall footprint reads the pointer in ECX") {
    HybridKernelFixture f;
    std::memset(g_outside, 0, sizeof g_outside);
    Site site(reinterpret_cast<const void*>(&original_fast_fill));
    const game::Replacement row =
        game::with_footprint(JSRF_REPLACE(site.address(), wrong_fast_fill, site.bytes.c_str()), ecx_16_bytes);
    AbRun run(row, site, 1);
    reinterpret_cast<void(__fastcall*)(uint32_t*, uint32_t)>(site.code)(g_outside, 9);
    REQUIRE(run.stops.size() == 1);
    CHECK(run.stops[0] == "A/B: wrong_fast_fill differs from the original at call 1: memory at " +
                              hex_address(&g_outside[1]) + ": original 0x00000009, replacement 0x0000000A");
}

TEST_CASE("A/B: a footprint with more regions than a call can hold stops the run") {
    HybridKernelFixture f;
    Site site(reinterpret_cast<const void*>(&original_fill));
    const game::Replacement row =
        game::with_footprint(JSRF_REPLACE(site.address(), good_fill, site.bytes.c_str()), too_many_regions);
    AbRun run(row, site, 1);
    reinterpret_cast<void(__cdecl*)(uint32_t*)>(site.code)(g_outside);
    REQUIRE_FALSE(run.stops.empty());
    CHECK(run.stops[0] == "A/B: good_fill's footprint has more than 8 regions (spec M9-D7)");
}

// The stack scrub (spec M11-D8): every row goes through its entry; one that is not replaced runs its original there,
// one that is runs its replacement, and neither is compared. (The zeroing itself needs a guest stack block, which only
// a deterministic jsrf.exe run has; off one, after_call leaves the stack alone.)
patch::AbConfig scrub_config(const game::Replacement& row, bool original, const Site& site,
                             std::vector<std::string>& stops) {
    patch::AbConfig config = config_for({}, site, 1, stops);
    config.scrubbed = {&row};
    if (original) config.originals = {&row};
    config.scrub_bytes = patch::kStackScrubBytes;
    return config;
}

TEST_CASE("stack scrub: a row that is not replaced runs its original through its entry, a replaced one its own") {
    HybridKernelFixture f;
    Site site(reinterpret_cast<const void*>(&original_step));
    const game::Replacement row = JSRF_REPLACE(site.address(), wrong_result, site.bytes.c_str());
    const std::vector<const game::Replacement*> rows{&row};
    std::string err;
    std::vector<std::string> stops;
    REQUIRE_MESSAGE(patch::apply_game_replacements(rows, rows, site.span(), [](uint32_t t) { return t; }, stubs(), err), err);
    const auto call = reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(site.code);

    std::memset(g_globals, 0, sizeof g_globals);
    REQUIRE_MESSAGE(patch::start_ab(scrub_config(row, true, site, stops), err), err);
    CHECK(call(4) == 8u);   // the original: (0 + 4) * 2
    CHECK(call(1) == 10u);
    CHECK(patch::ab_comparisons() == 0u);
    patch::stop_ab();

    std::memset(g_globals, 0, sizeof g_globals);
    REQUIRE_MESSAGE(patch::start_ab(scrub_config(row, false, site, stops), err), err);
    CHECK(call(4) == 12u);   // the replacement: (0 + 4) * 3
    patch::stop_ab();
    CHECK(stops.empty());
}

TEST_CASE("stack scrub: an original that lets other code run stops the run (spec M11-D8)") {
    HybridKernelFixture f;
    Site site(reinterpret_cast<const void*>(&original_waits));
    const game::Replacement row = JSRF_REPLACE(site.address(), same_as_waits, site.bytes.c_str());
    const std::vector<const game::Replacement*> rows{&row};
    std::string err;
    std::vector<std::string> stops;
    REQUIRE_MESSAGE(patch::apply_game_replacements(rows, rows, site.span(), [](uint32_t t) { return t; }, stubs(), err), err);
    REQUIRE_MESSAGE(patch::start_ab(scrub_config(row, true, site, stops), err), err);
    reinterpret_cast<uint32_t(__cdecl*)(uint32_t)>(site.code)(3);
    REQUIRE(stops.size() == 1);
    CHECK(stops[0] == "stack scrub: same_as_waits's original let other code run, which could call it unscrubbed "
                      "(spec M11-D8)");
    patch::stop_ab();
}
