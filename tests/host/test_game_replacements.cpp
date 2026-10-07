// Choosing and patching game-function replacements (spec M7-D2, D6).
#include <doctest/doctest.h>

#include <cstring>
#include <string>
#include <vector>

#include "game/hybrid/replacements.h"
#include "patch/exec_arena.h"
#include "patch/game_replacements.h"
#include "patch/register_keeper.h"
#include "patch/x86.h"

using namespace host;

namespace {

int __cdecl replacement_a() { return 1; }
int __cdecl replacement_b() { return 2; }
int __cdecl planted_a() { return 3; }

// Two functions at 0x1000 and 0x1010 whose first bytes are 55 8B EC 83 EC (push ebp; mov ebp,esp; sub esp,..).
std::vector<game::Replacement> table() {
    return {
        JSRF_REPLACE(0x1000, replacement_a, "558BEC83EC"),
        JSRF_REPLACE(0x1010, replacement_b, "558BEC83EC"),
        JSRF_REPLACE_PLANTED(0x1000, planted_a, "558BEC83EC"),
    };
}

std::vector<std::string> names(const std::vector<const game::Replacement*>& chosen) {
    std::vector<std::string> out;
    for (const game::Replacement* r : chosen) out.push_back(r->name);
    return out;
}

struct Code {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x40, 0x90);
    Code() {
        const uint8_t prologue[5] = {0x55, 0x8B, 0xEC, 0x83, 0xEC};
        std::memcpy(&bytes[0x00], prologue, 5);
        std::memcpy(&bytes[0x10], prologue, 5);
    }
    loader::VaSpan span() { return loader::VaSpan{bytes.data(), 0x1000, uint32_t(bytes.size())}; }
};

// Where a JMP rel32 at `site` goes.
uintptr_t jmp_target(const uint8_t* site) {
    int32_t rel = 0;
    std::memcpy(&rel, site + 1, 4);
    return uintptr_t(site) + 5 + rel;
}

// What a register-keeping stub calls (spec M12-D13): its CALL rel32 follows PUSH ECX, PUSH EDX and the argument
// copies, none of which the rows here have.
uintptr_t stub_call_target(const uint8_t* stub) {
    REQUIRE(stub[0] == 0x51);   // PUSH ECX
    REQUIRE(stub[1] == 0x52);   // PUSH EDX
    REQUIRE(stub[2] == patch::kOpCallRel32);
    return jmp_target(stub + 2);
}

}  // namespace

TEST_CASE("replacement choices: every real one by default, a file's lines on top, none for a pristine run") {
    const std::vector<game::Replacement> t = table();
    std::string err;
    CHECK(names(patch::default_replacements(t)) == std::vector<std::string>{"replacement_a", "replacement_b"});
    auto chosen = patch::choose_replacements("# comment\n-replacement_b\n", t, err);
    REQUIRE_MESSAGE(chosen, err);
    CHECK(names(*chosen) == std::vector<std::string>{"replacement_a"});
    chosen = patch::choose_replacements("-*\nreplacement_b\n", t, err);
    REQUIRE_MESSAGE(chosen, err);
    CHECK(names(*chosen) == std::vector<std::string>{"replacement_b"});
    chosen = patch::choose_replacements("-replacement_a\nplanted_a\n", t, err);   // a planted one only by name
    REQUIRE_MESSAGE(chosen, err);
    CHECK(names(*chosen) == std::vector<std::string>{"replacement_b", "planted_a"});
    chosen = patch::choose_replacements("", t, err);
    REQUIRE(chosen);
    CHECK(names(*chosen) == names(patch::default_replacements(t)));
    CHECK_FALSE(patch::choose_replacements("no_such_function\n", t, err));
    CHECK(err == "replacements: line 1: no replacement named no_such_function");
    CHECK_FALSE(patch::choose_replacements("planted_a\n", t, err));   // replacement_a is still on: same address
    CHECK(err == "replacements: planted_a and replacement_a both replace 0x00001000");
}

TEST_CASE("apply_game_replacements checks each original's bytes, then writes a JMP to the (routed) replacement") {
    const std::vector<game::Replacement> t = table();
    Code code;
    std::string err;
    std::vector<patch::PatchRecord> log;
    patch::ExecArena stubs;
    const auto route = [](uint32_t target) { return target; };
    REQUIRE_MESSAGE(
        patch::apply_game_replacements(patch::default_replacements(t), {}, code.span(), route, stubs, err, &log), err);
    CHECK(code.bytes[0x00] == patch::kOpJmpRel32);
    CHECK(code.bytes[0x10] == patch::kOpJmpRel32);
    // The JMP goes to the row's register-keeping stub, which calls the replacement.
    CHECK(stub_call_target(reinterpret_cast<const uint8_t*>(jmp_target(&code.bytes[0x00]))) ==
          uintptr_t(&replacement_a));
    CHECK(stub_call_target(reinterpret_cast<const uint8_t*>(jmp_target(&code.bytes[0x10]))) ==
          uintptr_t(&replacement_b));
    REQUIRE(log.size() == 2);
    CHECK(log[0].address == 0x1000u);
    CHECK(log[0].original == std::vector<uint8_t>{0x55, 0x8B, 0xEC, 0x83, 0xEC});
    // A second pass finds the JMPs instead of the originals' bytes.
    CHECK_FALSE(patch::apply_game_replacements(patch::default_replacements(t), {}, code.span(), route, stubs, err));
    CHECK(err == "game replacement replacement_a at 0x00001000: expected 558BEC83EC, found " +
                     patch::hex_bytes(code.bytes.data(), 5));
    // Bytes that are not hex are named as such.
    Code fresh;
    const game::Replacement odd = JSRF_REPLACE(0x1000, replacement_a, "558BEC83E");
    CHECK_FALSE(patch::apply_game_replacements({&odd}, {}, fresh.span(), route, stubs, err));
    CHECK(err == "game replacement replacement_a at 0x00001000: its bytes \"558BEC83E\" are not an even number of hex "
                 "digits");
    const game::Replacement short_row = JSRF_REPLACE(0x1000, replacement_a, "558B");
    CHECK_FALSE(patch::apply_game_replacements({&short_row}, {}, fresh.span(), route, stubs, err));
    CHECK(err == "game replacement replacement_a at 0x00001000 cannot be patched (it needs at least 5 known bytes "
                 "inside the image)");
}

TEST_CASE("apply_game_replacements sends the JMP where `route` says (the deterministic stub, spec M4b-D13)") {
    const std::vector<game::Replacement> t = table();
    Code code;
    std::string err;
    patch::ExecArena stubs;
    uint32_t routed_from = 0;
    const uint32_t stub = 0x00ABC000;
    const auto route = [&](uint32_t target) {
        routed_from = target;
        return stub;
    };
    const std::vector<const game::Replacement*> one{&t[1]};
    REQUIRE_MESSAGE(patch::apply_game_replacements(one, {}, code.span(), route, stubs, err), err);
    CHECK(routed_from == uint32_t(uintptr_t(&replacement_b)));
    // A row under A/B jumps to its A/B entry instead (game/hybrid/ab.h).
    Code other;
    REQUIRE_MESSAGE(patch::apply_game_replacements(one, one, other.span(), route, stubs, err), err);
    CHECK(routed_from == uint32_t(uintptr_t(t[1].ab_entry)));
    // The row's register-keeping stub calls the routed target (spec M12-D13).
    CHECK(stub_call_target(reinterpret_cast<const uint8_t*>(jmp_target(&code.bytes[0x10]))) == stub);
}
