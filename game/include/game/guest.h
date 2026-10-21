#pragma once
// Calls from decompiled code to guest functions it cannot name at compile time (spec M20-D2, the registry M9-D4
// deferred): a virtual call (`MOV reg,[ECX]; CALL [reg+slot]`), a callback through a function pointer, or a call of a
// function that is not decompiled yet. The portable core has no translation and no x86 code of its own, so it calls
// them through this table, as it calls the kernel through game::kernel (spec M11-D2):
//   - jsrf-native runs a decompiled row directly when the target is one, the call's shape matches and the row is the
//     one selected there (no guest stack touched: no bridge), and otherwise the translation on the thread's Cpu
//     (host_native/runtime/guest_service.cpp);
//   - the hybrid host calls the original, or the replacement patched over it, through xkrnl::call_guest_regs;
//   - unit tests install a fake that records the calls.
// A call keeps the original's order with respect to the caller's other effects: the arguments are evaluated and the
// vtable read before the call, as the x86 code reads them before it pushes and calls.
#include <xmem/guest.h>

#include <cstdint>
#include <initializer_list>

namespace game::guest {

// The original's calling convention at the call site: who passes what in ECX and EDX, and who pops the stack
// arguments (the service needs it for the translated path; a direct row must have the same).
enum class Convention : uint8_t { Cdecl, Stdcall, Fastcall, Thiscall };

// Where the caller reads the result: nowhere, EAX, EDX:EAX, or the x87's ST0 (a float or double, popped).
enum class ResultKind : uint8_t { None, Eax, EdxEax, Float };

struct Call {
    xmem::GuestAddr target = 0;
    Convention convention = Convention::Cdecl;
    ResultKind result = ResultKind::Eax;
    uint32_t ecx = 0;                 // thiscall's `this`, fastcall's first argument
    uint32_t edx = 0;                 // fastcall's second argument
    const uint32_t* args = nullptr;   // the stack argument dwords, the first argument first
    uint32_t count = 0;
};

struct Returned {
    uint32_t eax = 0;
    uint32_t edx = 0;
    double st0 = 0;   // with ResultKind::Float
};

struct Services {
    Returned (*call)(const Call& call) = nullptr;
};

// Installs `services` (nullptr to clear). Each host installs it once at boot, before any game code runs.
void set_services(const Services* services);
const Services* services();

// The call. Stops the program, through game::kernel's fatal service, when no service is installed.
Returned call(const Call& call);

// The target of a virtual call: the dword at [[self] + slot], read as the original reads it before the call.
xmem::GuestAddr virtual_target(xmem::GuestAddr self, uint32_t slot);

// Shorthands for the common shapes, each returning EAX.
uint32_t thiscall(xmem::GuestAddr target, xmem::GuestAddr self, std::initializer_list<uint32_t> args = {});
uint32_t call_stdcall(xmem::GuestAddr target, std::initializer_list<uint32_t> args = {});
uint32_t call_cdecl(xmem::GuestAddr target, std::initializer_list<uint32_t> args = {});
uint32_t call_fastcall(xmem::GuestAddr target, uint32_t ecx, uint32_t edx, std::initializer_list<uint32_t> args = {});

}  // namespace game::guest
