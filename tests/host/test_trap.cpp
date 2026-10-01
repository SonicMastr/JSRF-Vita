#include <doctest/doctest.h>

#include <cstring>

#include "patch/exec_arena.h"
#include "patch/trap.h"
#include "patch/x86.h"
#include "symbols/symbol_db.h"

using namespace host::patch;

namespace {
// The handler records what the stub passed it (stubs call a plain function pointer, so state is global).
uint32_t g_id = 0xFFFFFFFF;
uint32_t g_ret = 0;
int g_calls = 0;
void record(uint32_t id, uint32_t ret) {
    g_id = id;
    g_ret = ret;
    ++g_calls;
}
}  // namespace

TEST_CASE("trap stubs pass their id and the caller's return address to the handler") {
    ExecArena arena;
    TrapTable traps(arena);
    const uint32_t a = traps.make_stub({TrapKind::Kernel, "NtClose", 187});
    const uint32_t b = traps.make_stub({TrapKind::Xdk, "D3DDevice_Swap", 0x00198F10});
    REQUIRE(traps.size() == 2);
    CHECK(traps.info(1).name == "D3DDevice_Swap");
    set_trap_handler(&record);

    // Call the stubs directly as functions: the handler sees the id the stub pushed (0 = first stub made).
    g_calls = 0;
    reinterpret_cast<void(__cdecl*)()>(uintptr_t(b))();
    CHECK(g_calls == 1);
    CHECK(g_id == 1);
    CHECK(g_ret != 0);

    reinterpret_cast<void(__cdecl*)()>(uintptr_t(a))();
    CHECK(g_calls == 2);
    CHECK(g_id == 0);

    // Pin the return-address contract: reach each stub through a real CALL emitted at a known address.
    for (const uint32_t stub : {a, b}) {
        uint8_t* q = arena.alloc(6);
        const auto call = encode_rel32(kOpCallRel32, uintptr_t(q), stub);
        std::memcpy(q, call.data(), call.size());
        q[5] = 0xC3;  // ret (so the call returns to a sane place once the handler returns)
        flush_icache(q, 6);
        g_id = 0xFFFFFFFF;
        g_ret = 0;
        reinterpret_cast<void(__cdecl*)()>(q)();
        CHECK(g_id == (stub == a ? 0u : 1u));
        CHECK(g_ret == uint32_t(uintptr_t(q)) + 5);  // the CALL is 5 bytes: the return address is just past it
    }
    set_trap_handler(nullptr);
}

TEST_CASE("format_trap describes kernel and xdk traps") {
    host::symbols::SymbolDb syms;
    // 0x148064 is 0x41 bytes into this 90-byte function, hence "+0x41" in the expected text below.
    syms.add_function({0x00148023, 90, "xapi__FUN_00148023", ".text", "xdk"});
    CHECK(format_trap({TrapKind::Kernel, "NtClose", 187}, 0x00148064, &syms) ==
          "TRAP kernel NtClose (ordinal 187) called from 0x00148064 [xapi__FUN_00148023+0x41]");
    // 0x00147F53 is just an XDK function address for the test; with no symbol db the "[...]" part is omitted.
    CHECK(format_trap({TrapKind::Xdk, "CreateThread", 0x00147F53}, 0x00148064, nullptr) ==
          "TRAP xdk CreateThread (0x00147F53) called from 0x00148064");
}
