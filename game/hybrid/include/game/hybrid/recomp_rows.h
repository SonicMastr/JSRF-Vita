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

// The stub a row's JMP goes to (spec M13-D11): it stores EAX into the context and enters `translation`, which
// returns to the guest's caller with the registers and ESP the translation left.
constexpr size_t kRecompiledStubBytes = 15;
void write_recompiled_stub(uint8_t* code, game::recomp::Function translation);

}  // namespace game::hybrid
