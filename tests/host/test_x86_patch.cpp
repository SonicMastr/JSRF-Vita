#include <doctest/doctest.h>
#include <cstring>

#include "patch/exec_arena.h"
#include "patch/x86.h"

using namespace host::patch;

TEST_CASE("encode_rel32 computes target - (site + 5)") {
    const auto jmp = encode_rel32(kOpJmpRel32, 0x00011000, 0x00011010);
    CHECK(jmp == std::array<uint8_t, 5>{0xE9, 0x0B, 0x00, 0x00, 0x00});
    const auto back = encode_rel32(kOpCallRel32, 0x00011010, 0x00011000);
    CHECK(back == std::array<uint8_t, 5>{0xE8, 0xEB, 0xFF, 0xFF, 0xFF});
}

TEST_CASE("write_with_nops pads to the instruction length") {
    uint8_t buf[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint8_t code[5] = {0xE8, 0, 0, 0, 0};
    write_with_nops(buf, code, 7);
    const uint8_t want[8] = {0xE8, 0, 0, 0, 0, 0x90, 0x90, 8};
    CHECK(std::memcmp(buf, want, 8) == 0);
}

TEST_CASE("ExecArena memory is executable and aligned") {
    ExecArena arena;
    uint8_t* p = arena.alloc(6);
    CHECK(reinterpret_cast<uintptr_t>(p) % 16 == 0);
    const uint8_t mov_eax_42_ret[6] = {0xB8, 42, 0, 0, 0, 0xC3};
    std::memcpy(p, mov_eax_42_ret, 6);
    flush_icache(p, 6);
    CHECK(reinterpret_cast<int(__cdecl*)()>(p)() == 42);
    uint8_t* q = arena.alloc(100000);   // larger than one chunk
    CHECK(q != nullptr);
    CHECK(q != p);
}
