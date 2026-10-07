#pragma once
// Recompiled rows on the hybrid host (spec M13-D11): the translation of a game function (tools/recomp, generated into
// the build tree) running in place of the original, entered from x86 code through a stub and calling x86 code through
// the hooks below, with every register exact.
//
// One CPU context serves the whole process: the host runs recompiled rows only in deterministic mode, where one guest
// thread runs at a time and another can run only inside a kernel call (spec M4b-D5). A call out of the translation
// stores every register back into it when it returns, so a thread that waited there finds its own state again.
#include <cstddef>
#include <cstdint>
#include <vector>

#include "game/recomp/runtime.h"

namespace game::hybrid {

// The CPU context every translation runs on.
game::recomp::Cpu& recompiled_cpu();

// Installs the runtime's hooks for this host:
// - a call or jump out of a translation goes to an enabled row's translation directly (in C++, the original's return
//   address pushed as the original pushes it), and to anything else by a real x86 call on the guest stack;
// - RDTSC reads `timestamp` (the virtual clock on QueryPerformanceCounter's scale, spec M13-D12);
// - the x87 transcendentals run the x87 instructions themselves (spec M10-D2).
// `kpcr_tls_offset` is the TEB offset (fs:) of the TLS slot that holds the thread's fake KPCR: the base the game's
// fs: accesses use (spec §6.2).
void install_recompiled(uint32_t kpcr_tls_offset, uint64_t (*timestamp)());

// The rows whose translations run, sorted by address. Calls between them stay in C++.
void set_recompiled_rows(std::vector<game::recomp::DispatchEntry> rows);
// The translation of an enabled row at `address`, or null.
game::recomp::Function recompiled_row(uint32_t address);

// What runs a row when it is called or jumped to, from x86 code or from another translation: `translation(c)` unless
// the host installs another runner (A/B of recompiled rows, host/patch/recompiled_ab.h). For a call (`called`) `c.esp`
// is at the row's return address; a jump into a row (a fall-through, a branch into another function's code) may have
// anything there.
using RowRunner = void (*)(game::recomp::Cpu& c, uint32_t address, game::recomp::Function translation, bool called);
void set_row_runner(RowRunner runner);

// Runs the x86 code at `target` on the guest stack at `guest_esp` with every register from the context and stores
// every register it leaves back into it (the translations' calls out). `slot_value` goes back into the dword below
// `guest_esp` afterwards, where the CALL pushed a host return address, unless the x86 code wrote that dword.
void call_x86(uint32_t target, uint32_t guest_esp, uint32_t slot_value);
// How many calls out to x86 code the translations have made: a run of a translation that made none touched nothing
// but guest memory.
uint64_t x86_calls();
// The return address call_x86's CALL pushes, the host address the x86 code finds where the original's caller's
// return address would be (0 before the first call).
uint32_t x86_return_address();

// The stub a row's JMP goes to (spec M13-D11): it stores EAX into the context and enters the row at `address`,
// which returns to the guest's caller with the registers and ESP its translation left.
constexpr size_t kRecompiledStubBytes = 15;
void write_recompiled_stub(uint8_t* code, uint32_t address);

}  // namespace game::hybrid
