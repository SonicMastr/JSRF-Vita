// The game-function table (spec M7-D2, D3): each row's convention, return kind and argument size come from the
// function's own C++ type.
#include <doctest/doctest.h>

#include <cstdint>
#include <iterator>
#include <set>
#include <string>

#include "game/hybrid/replacements.h"

namespace {

int __cdecl takes_two(int, int) { return 0; }
void __stdcall takes_one_returns_nothing(uint32_t) {}
float __cdecl returns_float() { return 0.0f; }
double __fastcall returns_double(int) { return 0.0; }
uint64_t __cdecl returns_64(uint64_t) { return 0; }
struct Object {
    int __thiscall method(int) { return 0; }
};
int __fastcall fast(int, int, int) { return 0; }
bool __cdecl returns_bool() { return false; }
int16_t __stdcall returns_short(int*) { return 0; }
long double __cdecl returns_long_double() { return 0; }
void __cdecl takes_reference(const uint64_t&) {}

// The rows of each area (spec M12-D9), planted ones included, in table order:
// - rng: the RNG's 3 (spec M7) and the planted rng_next_unit;
// - matrix: MMATRIX's 41 (spec M9 §4, M10 §4, M11 §4): the stack (13), translations, scales and transforms (15),
//   rotations and products (8), look-at, inverse and angles (3), create and destroy (2);
// - math: the math library's vectors (20), scalars (14), angles (8) and geometry (15, spec M10 §4), and the angle
//   table (3, spec M11 §4);
// - xapi: XAPILIB's heap (blocks, ranges and GetProcessHeap 7; ranges, commits, coalescing, segments, decommits and
//   growth 6; the entry points 6; XAPI's wrappers 4) and XAPI's virtual memory (2, spec M11 §4);
// - crt: the CRT's heap front end (7, spec M11 §4).
struct AreaCount {
    const char* name;
    size_t rows;
};
constexpr AreaCount kAreaRows[] = {{"rng", 4}, {"matrix", 41}, {"math", 60}, {"xapi", 25}, {"crt", 7}};
constexpr int kRealRows = 3 + 41 + 60 + 25 + 7;

}  // namespace

TEST_CASE("a row takes its convention, return kind and argument dwords from the function's type") {
    const game::Replacement a = JSRF_REPLACE(0x1000, takes_two, "5589E58B45");
    CHECK(a.address == 0x1000u);
    CHECK(std::string(a.name) == "takes_two");
    CHECK(std::string(a.bytes) == "5589E58B45");
    CHECK(a.convention == game::Convention::Cdecl);
    CHECK(a.returns == game::Returns::Eax);
    CHECK(a.arg_dwords == 2);
    CHECK(a.result_bytes == 4);
    CHECK_FALSE(a.takes_pointers);
    CHECK_FALSE(a.planted);
    const game::Replacement b = JSRF_REPLACE(0x2000, takes_one_returns_nothing, "C20400");
    CHECK(b.convention == game::Convention::Stdcall);
    CHECK(b.returns == game::Returns::Nothing);
    CHECK(b.arg_dwords == 1);
    CHECK(JSRF_REPLACE(0x3000, returns_float, "D9").returns == game::Returns::Float);
    const game::Replacement d = JSRF_REPLACE(0x4000, returns_double, "DD");
    CHECK(d.convention == game::Convention::Fastcall);
    CHECK(d.returns == game::Returns::Double);
    const game::Replacement e = JSRF_REPLACE(0x5000, returns_64, "33");
    CHECK(e.returns == game::Returns::EaxEdx);
    CHECK(e.arg_dwords == 2);   // a 64-bit argument takes two stack dwords
    const game::Replacement f = JSRF_REPLACE(0x6000, fast, "8B");
    CHECK(f.arg_dwords == 3);   // ECX, EDX and one stack dword
    const game::Replacement g = JSRF_REPLACE_METHOD(0x7000, Object, method, "55");
    CHECK(g.convention == game::Convention::Thiscall);
    CHECK(g.arg_dwords == 2);   // this (ECX) and one stack dword
    CHECK(std::string(g.name) == "Object::method");
    CHECK(g.takes_pointers);    // this
    // A sub-dword result is compared by its own bytes only (A/B, spec M7-D5).
    CHECK(JSRF_REPLACE(0x9000, returns_bool, "B0").result_bytes == 1);
    const game::Replacement s = JSRF_REPLACE(0xA000, returns_short, "33");
    CHECK(s.result_bytes == 2);
    CHECK(s.takes_pointers);
    CHECK(JSRF_REPLACE(0xB000, returns_long_double, "D9").returns == game::Returns::Double);   // 8 bytes, in ST0
    const game::Replacement r = JSRF_REPLACE(0xC000, takes_reference, "C3");
    CHECK(r.arg_dwords == 1);   // a reference is passed as a pointer
    CHECK(r.takes_pointers);
    CHECK(JSRF_REPLACE(0xD000, takes_one_returns_nothing, "C20400").result_bytes == 0);
    CHECK(JSRF_REPLACE_PLANTED(0x8000, takes_two, "5589E58B45").planted);
}

TEST_CASE("the game's table is the area tables, concatenated in order (spec M12-D9)") {
    const std::vector<game::ReplacementArea>& areas = game::replacement_areas();
    REQUIRE(areas.size() == std::size(kAreaRows));
    size_t next = 0;
    for (size_t i = 0; i < areas.size(); ++i) {
        CHECK(std::string(areas[i].name) == kAreaRows[i].name);
        CHECK_MESSAGE(areas[i].count == kAreaRows[i].rows, kAreaRows[i].name, " has ", areas[i].count, " rows");
        CHECK(areas[i].first == next);
        next += areas[i].count;
    }
    CHECK(next == game::replacements().size());
}

TEST_CASE("the game's table: the RNG, MMATRIX, and the planted bad rng_next_unit that is never enabled by default") {
    int planted = 0, real = 0;
    for (const game::Replacement& r : game::replacements()) {
        if (r.planted) ++planted;
        else ++real;
        CHECK(std::string(r.bytes).size() >= 10);   // at least the 5 bytes a JMP overwrites
    }
    CHECK(real == kRealRows);
    CHECK(planted == 1);
    // Names identify rows in --replacements files and A/B; functions key A/B's rows (host/patch/ab_harness.cpp).
    std::set<std::string> names;
    std::set<const void*> functions;
    for (const game::Replacement& r : game::replacements()) {
        CHECK_MESSAGE(names.insert(r.name).second, r.name, " is not unique");
        CHECK_MESSAGE(functions.insert(r.function).second, r.name, "'s function is another row's too");
    }
    const game::Replacement* next = game::find_replacement("rng_next15");
    REQUIRE(next);
    CHECK(next->address == 0x0014C2B0u);
    CHECK(next->convention == game::Convention::Cdecl);
    CHECK(game::find_replacement("planted_rng_next_unit")->address == 0x0014C2D0u);
    CHECK(game::find_replacement("no_such_function") == nullptr);
    CHECK(game::find_replacement("rng_next_unit")->returns == game::Returns::Float);
    // A portable function bound as fastcall keeps its own name (spec M9-D3).
    const game::Replacement* load = game::find_replacement("matrix::load");
    REQUIRE(load);
    CHECK(load->address == 0x001BA8F0u);
    CHECK(load->convention == game::Convention::Fastcall);
    CHECK(game::find_replacement("matrix::restore_stack")->convention == game::Convention::Stdcall);
}

TEST_CASE("every real row can be put under A/B, or says why not: a pointer needs a footprint (spec M9-D7, M11-D3)") {
    for (const game::Replacement& r : game::replacements()) {
        if (r.planted || r.lockstep_only_reason) continue;
        CHECK_MESSAGE((!r.takes_pointers || r.footprint), std::string(r.name),
                      " takes a pointer but declares no footprint");
    }
    // MMATRIX's matrices live in memory from VirtualAlloc, outside the globals A/B always compares, so every matrix
    // function that writes declares a footprint even without a pointer parameter; only these two write nothing there.
    // The stack's create and destroy allocate, so they are lockstep-only and never under A/B.
    const std::set<std::string> no_heap_writes = {"matrix::current_matrix", "matrix::save_stack"};
    for (const game::Replacement& r : game::replacements()) {
        if (std::string(r.name).rfind("matrix::", 0) != 0 || no_heap_writes.count(r.name)) continue;
        if (r.lockstep_only_reason) continue;
        CHECK_MESSAGE(r.footprint != nullptr, std::string(r.name), " writes a matrix but declares no footprint");
    }
}
