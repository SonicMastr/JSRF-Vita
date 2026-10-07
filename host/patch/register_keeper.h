#pragma once
// The register-keeping entry of a game replacement (spec M12-D13). The game was built with whole-program optimization,
// so a caller may keep a value in ECX or EDX across a call to a function it knows leaves them alone: 0x0003CA20 keeps
// its character code in EDX across its call to 0x0003C730, and 0x00043700's callers store CL and DL after calling it.
// A C++ replacement follows MSVC's convention, which lets a callee change EAX, ECX and EDX, and so do the deterministic
// guest-entry stub and the A/B entries. So the JMP over every row goes to a small stub that saves ECX and EDX (and EAX
// when the row's result is not in it), calls the row's entry with a copy of its stack arguments, and puts them back.
#include <cstddef>
#include <cstdint>

#include "game/hybrid/replacements.h"

namespace host::patch {

// How a row is called: what the stub copies and who pops it.
struct KeptCall {
    uint32_t stack_dwords = 0;   // argument dwords on the stack (at most game::detail::kMaxArgDwords)
    bool callee_pops = false;    // stdcall, thiscall and fastcall: the entry's RET n pops them; cdecl: the caller does
    bool keep_edx = true;        // false when EDX carries the high dword of a 64-bit result
    bool keep_eax = false;       // true when the result is not in EAX: none, or a float in ST0
};

KeptCall kept_call_of(const game::Replacement& row);

// The most bytes write_register_keeping_stub writes (for 32 stack dwords).
constexpr size_t kRegisterKeepingStubBytes = 272;

// Writes at `code` a stub that calls `target` as `call` says with the caller's registers kept, and returns its size. It
// leaves nothing of the host's on the stack: its own return address, the one host address it pushes, is zeroed once the
// call returns, in its slot and in the slot the deterministic guest-entry stub copies it to when the callee pops its
// arguments (spec M4b-D13: no host address may reach guest-visible memory in deterministic mode).
size_t write_register_keeping_stub(uint8_t* code, uintptr_t target, const KeptCall& call);

}  // namespace host::patch
