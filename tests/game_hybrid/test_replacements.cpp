// The game-function table (spec M7-D2, D3): each row's convention, return kind and argument size come from the
// function's own C++ type.
#include <doctest/doctest.h>
#include <game_overrides.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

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
int __fastcall fast_float_first(float, int) { return 0; }
int __fastcall fast_wide(uint64_t, int) { return 0; }

// The rows of each area (spec M12-D9), planted ones included, in table order:
// - rng: the RNG's 3 (spec M7) and the planted rng_next_unit;
// - matrix: MMATRIX's 41 (spec M9 §4, M10 §4, M11 §4): the stack (13), translations, scales and transforms (15),
//   rotations and products (8), look-at, inverse and angles (3), create and destroy (2);
// - math: the math library's vectors (20), scalars (15), angles (8) and geometry (15, spec M10 §4), and the angle
//   table (3, spec M11 §4);
// - xapi: XAPILIB's heap (blocks, ranges and GetProcessHeap 7; ranges, commits, coalescing, segments, decommits and
//   growth 6; the entry points 6; XAPI's wrappers 4) and XAPI's virtual memory (2, spec M11 §4);
// - crt: the CRT's heap front end (7, spec M11 §4), and _atol with its isspace (2, spec M12-D11);
// - progress: the game-progress object at 0x001EFFB0 (66, spec M12 §3) and its default records, 0x00077400 (1);
// - media: the media loader's handlers, the zone list and a folded list helper (22), and the three functions outside
//   S1 they call (3), and the stereo nibble decoder (1);
// - graffiti: the graffiti-spot registry at 0x002314B0 (21), the spot task (3) and the spot group (4);
// - task: the root task class (4) and its killing (2), the task manager (7), chains of children (1), and the sort
//   list around the radix pass (4, plan M18 T6.5);
// - text: the text printer, the checkpoint list and the light (22), two folded setters (2), and the second batch:
//   printing (4), the checkpoints' and the light's task methods (5 and 3), and a drawing object's constructor (1);
// - collision: the collision world's seven list appends and block release (8, spec M25-D2), and the collision tree (6,
//   plan M18 T6.1);
// - draw: the drawing object's constructor and the volume transform (2), the gamma ramp and the material colours (4,
//   plan M18 T6.3, T6.4) and the renderer's record draw (1, spec M20, on again in M22-R7);
// - motion: the animation frame step and a read-only interval search (2);
// - random, digits: the seeded generator and decimal digits (1 each);
// - objects: the object classes of 0x000AD000-0x000C4000 (game/src/objects/, spec M20).
// - render: the renderer library of spec M20 (game/src/render/): the primitive batch, the transforms and the texture
//   stages (40: the 28 of spec M20 on again with the chain's 13 rows, spec M22-R7).
// - stage: the stage renderer's passes, visibility and small functions (79, spec M20).
// - model: the models' key-frame tracks and the particle emitters (spec M20, batch "model data").
struct AreaCount {
    const char* name;
    size_t rows;
};
constexpr AreaCount kAreaRows[] = {{"rng", 4},      {"matrix", 41},  {"math", 61},     {"xapi", 25},   {"crt", 9},
                                    {"progress", 67}, {"media", 26},  {"graffiti", 28}, {"task", 18},   {"text", 37},
                                    {"collision", 14}, {"draw", 6},    {"motion", 2},    {"random", 1},  {"digits", 1},
                                    {"objects", 19},
                                    {"render", 2},
                                    {"stage", 77},
                                    {"model", 31}};
constexpr int kRealRows = 3 + 41 + 61 + 25 + 9 + 67 + 26 + 28 + 18 + 37 + 14 + 6 + 2 + 1 + 1 + 19 + 2 + 77 + 31;

// {address: size} of every function: functions.csv's and discovered_functions.csv's (spec M12-D2).
std::map<uint32_t, uint32_t> function_sizes() {
    std::map<uint32_t, uint32_t> sizes;
    for (const char* file : {"functions.csv", "discovered_functions.csv"}) {
        std::ifstream in(std::filesystem::path(JSRF_SOURCE_DIR) / "symbols" / file);
        std::string line;
        std::getline(in, line);   // the header
        while (std::getline(in, line)) {
            // address,size,...: neither of the first two fields is ever quoted.
            const size_t first = line.find(','), second = line.find(',', first + 1);
            sizes[uint32_t(std::stoul(line.substr(0, first), nullptr, 16))] =
                uint32_t(std::stoul(line.substr(first + 1, second - first - 1)));
        }
    }
    return sizes;
}

std::vector<uint8_t> bytes_of(const std::string& hex) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) out.push_back(uint8_t(std::stoul(hex.substr(i, 2), nullptr, 16)));
    return out;
}

// Spec M12-D5: the bytes from `from` on are alignment padding: 90 or CC bytes, or MSVC's padding jump (EB xx) that
// skips the rest of them.
bool is_padding(const std::vector<uint8_t>& bytes, size_t from) {
    if (from + 2 <= bytes.size() && bytes[from] == 0xEB && from + 2 + bytes[from + 1] >= bytes.size()) return true;
    for (size_t i = from; i < bytes.size(); ++i) {
        if (bytes[i] != 0x90 && bytes[i] != 0xCC) return false;
    }
    return true;
}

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

TEST_CASE("a row knows its stack argument dwords, which its register-keeping entry copies (spec M12-D13)") {
    CHECK(JSRF_REPLACE(0x1000, takes_two, "5589E58B45").stack_dwords == 2);
    CHECK(JSRF_REPLACE(0x2000, takes_one_returns_nothing, "C20400").stack_dwords == 1);
    CHECK(JSRF_REPLACE(0x5000, returns_64, "33").stack_dwords == 2);   // a 64-bit argument
    CHECK(JSRF_REPLACE(0x6000, fast, "8B").stack_dwords == 1);         // ECX and EDX, then one on the stack
    CHECK(JSRF_REPLACE(0x4000, returns_double, "DD").stack_dwords == 0);   // its int goes in ECX
    CHECK(JSRF_REPLACE(0xA000, fast_float_first, "8B").stack_dwords == 1);   // a float takes no register
    CHECK(JSRF_REPLACE(0xB000, fast_wide, "8B").stack_dwords == 2);    // nor does a 64-bit integer
    CHECK(JSRF_REPLACE_METHOD(0x7000, Object, method, "55").stack_dwords == 1);   // this is in ECX
    CHECK(JSRF_REPLACE(0xC000, takes_reference, "C3").stack_dwords == 1);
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
        CHECK_MESSAGE(names.insert(r.name).second, std::string(r.name), " is not unique");
        CHECK_MESSAGE(functions.insert(r.function).second, std::string(r.name), "'s function is another row's too");
    }
    // A row's bytes run to the first byte no other row starts with (AGENTS "Decompiling game code" step 6), so that a
    // wrong address fails the host's check. Two rows break that exactly when one's bytes begin the other's.
    for (const game::Replacement& a : game::replacements()) {
        for (const game::Replacement& b : game::replacements()) {
            if (a.address == b.address) continue;   // the planted row shares its real twin's bytes
            CHECK_MESSAGE(std::string(b.bytes).rfind(a.bytes, 0) != 0, std::string(a.name), "'s bytes begin ",
                          std::string(b.name), "'s");
        }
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

TEST_CASE("every row is at a function, and its bytes past the function's end are alignment padding (spec M12-D5)") {
    // The check itself, on planted rows: padding passes, code past the end does not.
    CHECK(is_padding(bytes_of("C3909090CC"), 1));
    CHECK(is_padding(bytes_of("C3EB0B8DA424"), 1));   // MSVC's padding jump over its filler LEA
    CHECK_FALSE(is_padding(bytes_of("C38B4424"), 1));
    const std::map<uint32_t, uint32_t> sizes = function_sizes();
    REQUIRE(!sizes.empty());
    for (const game::Replacement& r : game::replacements()) {
        const auto found = sizes.find(r.address);
        CHECK_MESSAGE(found != sizes.end(), std::string(r.name), " is not at a function's address");
        if (found == sizes.end()) continue;
        const std::vector<uint8_t> bytes = bytes_of(r.bytes);
        if (bytes.size() <= found->second) continue;
        CHECK_MESSAGE(is_padding(bytes, found->second), std::string(r.name), ": the bytes past its ", found->second,
                      "-byte function are not padding");
    }
}

TEST_CASE("both hosts expand the override lists alike: each row's convention, stack and result (spec M14-D11)") {
    // The hybrid host binds each row through MSVC's conventions (game/hybrid/bindings.h), the native host through
    // xkrnl's adapters (host_native/runtime/game_overrides.cpp); a drift between the two would pass arguments
    // differently on the two hosts.
    std::map<uint32_t, const native::GameOverride*> native_rows;
    for (const native::GameOverride& r : native::game_overrides()) native_rows[r.address] = &r;
    size_t compared = 0;
    for (const game::Replacement& r : game::replacements()) {
        if (r.planted) continue;
        INFO(r.name);
        const auto it = native_rows.find(r.address);
        REQUIRE(it != native_rows.end());
        const native::GameOverride& n = *it->second;
        CHECK(std::string(n.name) == r.name);
        CHECK(n.shape.stack_bytes == r.stack_dwords * 4);
        CHECK(n.shape.callee_pops == (r.convention != game::Convention::Cdecl));
        CHECK(n.shape.result_in_eax == (r.returns == game::Returns::Eax || r.returns == game::Returns::EaxEdx));
        CHECK(n.shape.result_in_edx == (r.returns == game::Returns::EaxEdx));
        ++compared;
    }
    CHECK(compared == native::game_overrides().size());
}

TEST_CASE("key search row keeps four stack words and RET 16 with a read-only footprint") {
    const auto* row = game::find_replacement("find_key_interval");
    REQUIRE(row);
    CHECK(row->address == 0x000B3E10u);
    CHECK(row->convention == game::Convention::Stdcall);
    CHECK(row->stack_dwords == 4);
    CHECK(row->returns == game::Returns::Eax);
    CHECK(row->result_bytes == 4);
    REQUIRE(row->footprint);
    const uint32_t stack[] = {0x1000, 0x41200000, 0, 3};
    game::Footprint result;
    row->footprint({0xDEADBEEF, 0xFFFFFFFF, stack, 4}, result);
    CHECK(result.count == 0);
    CHECK_FALSE(result.overflowed);
}
