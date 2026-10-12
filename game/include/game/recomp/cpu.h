#pragma once
// The runtime of the recompiled game code (spec M13-D2, D3): the CPU context every translated function works on, and
// the accessors through which it reaches guest memory. The translator (tools/recomp/) writes C++ against this header
// only; its translation of the XBE is never committed (AGENTS rule 3).
//
// A translated function is `void f_<address>(Cpu& c)`. It keeps the x86 registers in locals while it runs and stores
// them back into `c` before every call and every return, so a caller that holds a value in a register across a call
// (the game's whole-program optimization, spec M12-D13) finds it there afterwards.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace game::recomp {

// An SSE register: four 32-bit lanes, read as floats through memcpy (spec M13-D6: lane by lane, exact on every
// target, including ARMv7 where NEON would flush denormals).
struct Xmm {
    uint32_t lane[4];
};

// The x87 control word the game runs with: the CRT's _controlfp(_PC_53) at 0x0017DB1E leaves 53-bit precision, round
// to nearest, all exceptions masked (0x027F). Rounding is the only field the helpers honour (M13-D5).
constexpr uint16_t kX87DefaultControl = 0x027F;

// One guest thread's CPU state. The field order is fixed: the hybrid host's entry stubs address the registers by
// offset (spec M13-D11), and the static_asserts below keep them where the stubs expect.
struct Cpu {
    uint32_t eax = 0, ecx = 0, edx = 0, ebx = 0, esp = 0, ebp = 0, esi = 0, edi = 0;   // +0x00..+0x1C
    uint32_t direction = 0;          // +0x20: EFLAGS.DF (0 forward, 1 backward), for the string instructions
    // `fs:` in the game's code: fs:[0], the exception list (2,152 sites), is the thread's TIB, which the hybrid host
    // leaves in the Windows TEB; every other offset (0x4, 0x20, 0x24, 0x28, 0x58) is the thread's KPCR, which the
    // hybrid host keeps in a fake one (symbols/fs_accesses.csv, classes tib and kpcr; spec §6.2).
    uint32_t fs_base = 0;            // +0x24: the KPCR
    uint32_t tib_base = 0;           // +0x28: the TIB
    uint32_t returns_float = 0;      // +0x2C: set by a translation that returns with a value on the x87 stack
    double st0 = 0;                  // +0x30: the x87 ST0 that crosses a call or a return (M13-D5)
    uint16_t x87_control = kX87DefaultControl;   // +0x38
    uint16_t x87_status = 0;         // +0x3A: C0..C3 at entry, and the sticky flags (bits 0-5, game/recomp/ops.h)
    uint32_t mxcsr = 0x1F80;         // +0x3C: SSE's control and status; the game never loads it (game/recomp/ops.h)
    Xmm xmm[8];                      // +0x40..+0xBC
    // The x87 stack of a function whose depths could not be resolved statically (M13-D5's fallback).
    double st[8] = {};
    uint32_t st_top = 0;             // the number of values on that stack
    // EFLAGS across a jump into the middle of another function's code, which some of the game's functions are
    // entered by (M13-D4): CF bit 0, PF bit 2, ZF bit 6, SF bit 7, OF bit 11, as x86 lays them out.
    uint32_t eflags = 0x2;
    // MMX's MM0-7, which only D3D's two push-buffer copies use (MOVQ, MOVNTQ; each ends with EMMS). On x86 they alias
    // the x87 registers, which no code here relies on.
    uint64_t mm[8] = {};
};
static_assert(offsetof(Cpu, eax) == 0x00 && offsetof(Cpu, esp) == 0x10 && offsetof(Cpu, edi) == 0x1C,
              "the general registers, in x86 encoding order, at the offsets the entry stubs use");
static_assert(offsetof(Cpu, direction) == 0x20 && offsetof(Cpu, fs_base) == 0x24 &&
                  offsetof(Cpu, tib_base) == 0x28 && offsetof(Cpu, returns_float) == 0x2C &&
                  offsetof(Cpu, st0) == 0x30 && offsetof(Cpu, xmm) == 0x40,
              "the fields the entry stubs use");

// --- Guest memory (M13-D3) ---------------------------------------------------------------------------------------
// Every access is a memcpy from the host address of the guest address: little-endian and unaligned, as x86 allows.
// On a host with a base of 0 (the hybrid) this is the address itself; elsewhere it is one addition (on ARM, part of
// the load's addressing mode).

inline uint8_t* host(uint32_t address) {
    return xmem::host<uint8_t>(address);
}

// The hybrid host's A/B of recompiled rows records every write (M13-D11); everywhere else the hook is null and the
// branch is never taken.
using WriteHook = void (*)(uint32_t address, uint32_t size);
inline WriteHook g_write_hook = nullptr;

inline void note_write(uint32_t address, uint32_t size) {
    if (g_write_hook) g_write_hook(address, size);
}

inline uint8_t load8(uint32_t a) {
    return *host(a);
}
inline uint16_t load16(uint32_t a) {
    uint16_t v;
    std::memcpy(&v, host(a), 2);
    return v;
}
inline uint32_t load32(uint32_t a) {
    uint32_t v;
    std::memcpy(&v, host(a), 4);
    return v;
}
inline uint64_t load64(uint32_t a) {
    uint64_t v;
    std::memcpy(&v, host(a), 8);
    return v;
}
inline float load_f32(uint32_t a) {
    float v;
    std::memcpy(&v, host(a), 4);
    return v;
}
inline double load_f64(uint32_t a) {
    double v;
    std::memcpy(&v, host(a), 8);
    return v;
}
inline Xmm load128(uint32_t a) {
    Xmm v;
    std::memcpy(v.lane, host(a), 16);
    return v;
}

inline void store8(uint32_t a, uint8_t v) {
    note_write(a, 1);
    *host(a) = v;
}
inline void store16(uint32_t a, uint16_t v) {
    note_write(a, 2);
    std::memcpy(host(a), &v, 2);
}
#if defined(__arm__) && defined(__GNUC__)
// Keep M13-D11's tracking path separate on ARM: the measured -Os helper
// otherwise calls note_write even with no hook. Keeping this helper outlined
// preserves before-write order without duplicating the tracked body at callers
// (2026-10-12-m16-outlined-stores.md). All bits and unaligned memcpy stay exact.
__attribute__((noinline)) inline void tracked_store32(uint32_t a, uint32_t v) {
    note_write(a, 4);
    std::memcpy(host(a), &v, 4);
}
inline void store32(uint32_t a, uint32_t v) {
    if (g_write_hook) {
        tracked_store32(a, v);
        return;
    }
    std::memcpy(host(a), &v, 4);
}
#else
inline void store32(uint32_t a, uint32_t v) {
    note_write(a, 4);
    std::memcpy(host(a), &v, 4);
}
#endif
inline void store64(uint32_t a, uint64_t v) {
    note_write(a, 8);
    std::memcpy(host(a), &v, 8);
}
inline void store_f32(uint32_t a, float v) {
    note_write(a, 4);
    std::memcpy(host(a), &v, 4);
}
inline void store_f64(uint32_t a, double v) {
    note_write(a, 8);
    std::memcpy(host(a), &v, 8);
}
inline void store128(uint32_t a, const Xmm& v) {
    note_write(a, 16);
    std::memcpy(host(a), v.lane, 16);
}

// --- Bit casts ---------------------------------------------------------------------------------------------------

inline float as_f32(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}
inline uint32_t bits_of(float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    return bits;
}
inline double as_f64(uint64_t bits) {
    double d;
    std::memcpy(&d, &bits, 8);
    return d;
}
inline uint64_t bits_of(double d) {
    uint64_t bits;
    std::memcpy(&bits, &d, 8);
    return bits;
}

// --- Flags (M13-D4) ----------------------------------------------------------------------------------------------

// PF: set when the low byte of a result has an even number of 1 bits.
inline bool parity(uint32_t value) {
    uint32_t v = value & 0xFF;
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return (v & 1) == 0;
}

// --- Stopping ----------------------------------------------------------------------------------------------------

// An instruction the translation cannot carry out at run time (an unknown jump target, a division by zero, a
// privileged instruction, a throw: M13-D7, D12). It logs `what` with the address and stops the run, as
// game::unreachable does (exit code 6, spec M11-D4).
[[noreturn]] void stop(uint32_t address, const char* what);

}  // namespace game::recomp
