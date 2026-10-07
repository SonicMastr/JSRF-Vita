#pragma once
// What the recompiled code calls besides guest memory (spec M13-D7, D8, D11): the dispatch table of entry points,
// the calls that leave the translation (to the hybrid host's x86 code, to a kernel import or library replacement),
// the time stamp counter, the atomic section of LOCK instructions, and the x87's 80-bit memory format.
#include <cstddef>
#include <cstdint>

#include "game/recomp/cpu.h"

namespace game::recomp {

using Function = void (*)(Cpu&);

// One entry point of the translation: the guest address and its function (the generated recomp_dispatch.cpp).
struct DispatchEntry {
    uint32_t address;
    Function function;
};

// The host's side of the calls that leave the translation. Null entries stop the run with the target's address.
struct Hooks {
    // The hybrid host (M13-D11): a real x86 call of whatever is at `target` now, with the registers of `c`.
    void (*call_guest)(Cpu& c, uint32_t target) = nullptr;
    // The same for a jump that leaves the function (a tail call): the return address on the stack is the caller's.
    void (*tail_guest)(Cpu& c, uint32_t target) = nullptr;
    // A native build (M14): a target that is not translated game code (a kernel import, a library replacement).
    void (*call_external)(Cpu& c, uint32_t target) = nullptr;
    // RDTSC: the kernel's virtual clock in deterministic mode, as QueryPerformanceCounter (spec M3a §4.6).
    uint64_t (*timestamp)() = nullptr;
};
void set_hooks(const Hooks* hooks);

// The translation's entry points, sorted by address. The generated code registers them once at start.
void set_dispatch(const DispatchEntry* entries, size_t count);
// The function translated at `address`, or null.
Function find_function(uint32_t address);

void call_guest(Cpu& c, uint32_t target);
void tail_guest(Cpu& c, uint32_t target);
void call_external(Cpu& c, uint32_t target);
// An indirect call or jump in a native build: the dispatch table's function, else call_external.
void call_indirect(Cpu& c, uint32_t target);
uint64_t read_timestamp();

// LOCK read-modify-writes (M13-D3): one lock for all of them, so they are atomic with respect to each other, as the
// guest's threads only see them. In deterministic mode one guest thread runs at a time and it is never contended.
class AtomicSection {
  public:
    AtomicSection();
    ~AtomicSection();
    AtomicSection(const AtomicSection&) = delete;
    AtomicSection& operator=(const AtomicSection&) = delete;
};

// The x87's 80-bit extended format in guest memory (FLD/FSTP TBYTE), converted from and to double.
double load_f80(uint32_t address);
void store_f80(uint32_t address, double value);

// FXAM: the class of `v` in C3 C2 C0 (0x4500 mask) and its sign in C1 (0x0200).
uint16_t x87_examine(double v);

}  // namespace game::recomp
