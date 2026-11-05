#pragma once
// The runtime of the recompiled game code (spec M13-D2, D3): the CPU context every translated function works on, and
// the accessors through which it reaches guest memory. The translator (tools/recomp/) writes C++ against this header
// only; its translation of the XBE is never committed (AGENTS rule 3).
//
// A translated function is `void f_<address>(Cpu& c)`. It keeps the x86 registers in locals while it runs and stores
// them back into `c` before every call and every return, so a caller that holds a value in a register across a call
// (the game's whole-program optimization, spec M12-D13) finds it there afterwards.
#include <xmem/guest.h>

#include <atomic>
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
// A translated function's Cpu parameter is `Cpu& JSRF_RC_RESTRICT c` (spec M16-D9). Guest code never holds the address
// of a Cpu: it is host memory (a thread's runtime state), never inside guest memory, so no guest load or store reaches
// it. Without this a store through a byte pointer into guest memory may alias c, and GCC reloads c.esp, the SSE
// registers (c.xmm) and the x87 state after every guest store. Callees still see and change c: it is passed to them.
// A top-level qualifier on a parameter, so the function's type stays void(Cpu&). MSVC: no qualifier (the hybrid host).
#if defined(__GNUC__)
#define JSRF_RC_RESTRICT __restrict__
#else
#define JSRF_RC_RESTRICT
#endif
// Spec M18-D6's function ordering: tools/recomp/recomp.py --hot-list writes a function a profile found hot as
// `JSRF_RC_HOT void f_...`. On an ELF target that is a .text.hot.* section, which GNU ld's default script places ahead of
// the rest of .text (`*(.text.hot .text.hot.*)`), so the hot translated code lies together instead of across the whole
// translation's text; elsewhere it is nothing. Placement only: the function compiles as every other one does.
// JSRF_RC_HOT_O2 (CMake JSRF_RECOMP_HOT_O2, a measured arm, off by default) also compiles them at -O2 where the rest
// stays at the Vita's -Os: -O2 over the whole translation lost 5.4% to -Os (game/CMakeLists.txt), the hot code alone may
// not. GCC's optimize attribute changes only the optimization level of those functions, never their arithmetic (no
// fast-math is ever enabled).
#if defined(__GNUC__) && !defined(__clang__) && defined(__ELF__) && defined(JSRF_RC_HOT_O2)
#define JSRF_RC_HOT __attribute__((section(".text.hot.jsrf_recomp"), optimize("O2")))
#elif defined(__GNUC__) && defined(__ELF__)
#define JSRF_RC_HOT __attribute__((section(".text.hot.jsrf_recomp")))
#else
#define JSRF_RC_HOT
#endif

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

// A census build (CMake option JSRF_RECOMP_TRACK_LOADS, a diagnostic that needs JSRF_RECOMP_TRACK_WRITES, spec M19-D6's
// page census, host_native/runtime/page_census.h) also reports every guest load made through this header. Without the
// macro there is no hook and no branch: load8..load128 are the plain memcpy below.
#if defined(JSRF_RECOMP_TRACK_LOADS)
inline WriteHook g_load_hook = nullptr;
inline void note_load(uint32_t address, uint32_t size) {
    if (g_load_hook) g_load_hook(address, size);
}
#else
inline void note_load(uint32_t, uint32_t) {}
#endif

inline uint8_t load8(uint32_t a) {
    note_load(a, 1);
    return *host(a);
}
inline uint16_t load16(uint32_t a) {
    note_load(a, 2);
    uint16_t v;
    std::memcpy(&v, host(a), 2);
    return v;
}
inline uint32_t load32(uint32_t a) {
    note_load(a, 4);
    uint32_t v;
    std::memcpy(&v, host(a), 4);
    return v;
}
inline uint64_t load64(uint32_t a) {
    note_load(a, 8);
    uint64_t v;
    std::memcpy(&v, host(a), 8);
    return v;
}
inline float load_f32(uint32_t a) {
    note_load(a, 4);
    float v;
    std::memcpy(&v, host(a), 4);
    return v;
}
inline double load_f64(uint32_t a) {
    note_load(a, 8);
    double v;
    std::memcpy(&v, host(a), 8);
    return v;
}
inline Xmm load128(uint32_t a) {
    note_load(a, 16);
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

// --- The translation's view of guest memory (spec M16-D9) ------------------------------------------------------
// Every translated function creates one `const Memory mem;` on entry and reaches guest memory only through it
// (`mem.load32(a)`, `mem.store32(a, v)`). The generated header (tools/recomp/recomp.py) makes Memory one of these two:
//
// TrackedMemory, the hybrid host and the tests: every access is the free function above, which reads the guest base
// and the write hook at that moment, so A/B's write log (M13-D11) and a hook that moves the base see every write.
//
// DirectMemory, a native build (jsrf-native on the PC and the Vita), where nothing ever installs a write hook: the
// base is read once, into this local, and every access is one load or store from it. A store through the global base
// could alias the global itself, so GCC reloaded the base (and the hook) after every guest store, and kept the
// hook-checking store32 out of line: 152,853 calls in the Vita build, 9-10% of its CPU samples
// (docs/superpowers/notes/2026-10-12-m16-outlined-stores.md). A local's value cannot change under a store, so the
// base stays in one register. The bytes written and read are the same: an unaligned little-endian memcpy either way.
// A build with DirectMemory must never install g_write_hook: its translated code would not call it.
class TrackedMemory {
  public:
    uint8_t load8(uint32_t a) const { return ::game::recomp::load8(a); }
    uint16_t load16(uint32_t a) const { return ::game::recomp::load16(a); }
    uint32_t load32(uint32_t a) const { return ::game::recomp::load32(a); }
    uint64_t load64(uint32_t a) const { return ::game::recomp::load64(a); }
    float load_f32(uint32_t a) const { return ::game::recomp::load_f32(a); }
    double load_f64(uint32_t a) const { return ::game::recomp::load_f64(a); }
    Xmm load128(uint32_t a) const { return ::game::recomp::load128(a); }
    void store8(uint32_t a, uint8_t v) const { ::game::recomp::store8(a, v); }
    void store16(uint32_t a, uint16_t v) const { ::game::recomp::store16(a, v); }
    void store32(uint32_t a, uint32_t v) const { ::game::recomp::store32(a, v); }
    void store64(uint32_t a, uint64_t v) const { ::game::recomp::store64(a, v); }
    void store_f32(uint32_t a, float v) const { ::game::recomp::store_f32(a, v); }
    void store_f64(uint32_t a, double v) const { ::game::recomp::store_f64(a, v); }
    void store128(uint32_t a, const Xmm& v) const { ::game::recomp::store128(a, v); }
};

// GCC stops inlining once a translation unit has grown by its limit (inline-unit-growth), and a shard holds thousands
// of accesses; each of these is one instruction, smaller than the call, so they are always inlined.
#if defined(__GNUC__)
#define JSRF_RC_ACCESS __attribute__((always_inline)) inline
#else
#define JSRF_RC_ACCESS inline
#endif

class DirectMemory {
  public:
    DirectMemory() : base_(host(0)) {}
    JSRF_RC_ACCESS uint8_t load8(uint32_t a) const { return base_[a]; }
    JSRF_RC_ACCESS uint16_t load16(uint32_t a) const { return read<uint16_t>(a); }
    JSRF_RC_ACCESS uint32_t load32(uint32_t a) const { return read<uint32_t>(a); }
    JSRF_RC_ACCESS uint64_t load64(uint32_t a) const { return read<uint64_t>(a); }
    JSRF_RC_ACCESS float load_f32(uint32_t a) const { return read<float>(a); }
    JSRF_RC_ACCESS double load_f64(uint32_t a) const { return read<double>(a); }
    JSRF_RC_ACCESS Xmm load128(uint32_t a) const { return read<Xmm>(a); }
    JSRF_RC_ACCESS void store8(uint32_t a, uint8_t v) const { base_[a] = v; }
    JSRF_RC_ACCESS void store16(uint32_t a, uint16_t v) const { write(a, v); }
    JSRF_RC_ACCESS void store32(uint32_t a, uint32_t v) const { write(a, v); }
    JSRF_RC_ACCESS void store64(uint32_t a, uint64_t v) const { write(a, v); }
    JSRF_RC_ACCESS void store_f32(uint32_t a, float v) const { write(a, v); }
    JSRF_RC_ACCESS void store_f64(uint32_t a, double v) const { write(a, v); }
    JSRF_RC_ACCESS void store128(uint32_t a, const Xmm& v) const { write(a, v); }

  private:
    // Guest address a is host address base_ + a, as host() computes it (unsigned arithmetic: wraps modulo 2^32 on
    // a 32-bit host, as xmem::guest_fits explains).
    template <typename T>
    JSRF_RC_ACCESS T read(uint32_t a) const {
        T v;
        std::memcpy(&v, base_ + a, sizeof v);
        return v;
    }
    template <typename T>
    JSRF_RC_ACCESS void write(uint32_t a, const T& v) const {
        std::memcpy(base_ + a, &v, sizeof v);
    }

    uint8_t* base_;
};
#undef JSRF_RC_ACCESS

// --- Stores into the D3D shadow region (spec M26-D6) ---------------------------------------------------------------
// The D3D globals the game stores into directly, the XDK's inline shadows (docs/superpowers/notes/2026-10-02-m3a-surface.md
// §2): 0x0019DCE0 up to 0x0019E340. With the D3D front on its own core (--d3d-front deferred|thread) every store into
// the region must reach the front's copy of it in program order, so the native host installs this hook, which appends a
// store record to the front's log. Null otherwise: then a store is only a store.
constexpr uint32_t kShadowRegionBegin = 0x0019DCE0;
constexpr uint32_t kShadowRegionEnd = 0x0019E340;
using ShadowStoreHook = void (*)(uint32_t address, uint32_t size);
inline ShadowStoreHook g_shadow_store_hook = nullptr;

// Whether `size` bytes at `address` overlap the region (in 64 bits: an address near 2^32 must not wrap). Always inlined:
// it runs after every store of the wrapper functions while the hook is set (GCC at -Os kept it out of line).
#if defined(__GNUC__)
__attribute__((always_inline))
#endif
inline bool overlaps_shadow_region(uint32_t address, uint32_t size) {
    return address < kShadowRegionEnd && uint64_t(address) + size > kShadowRegionBegin;
}

// A function that names an address in the region (an operand's displacement or an immediate) reaches guest memory
// through this (tools/recomp/emit.py, `const ShadowMemory mem;`): every store also tells the hook when it lands in the
// region, however its address was formed (0x001564B0 steps a register from 0x0019DF20). The test costs one load and a
// branch per store, in the 38 wrapper functions that touch the region; every other function keeps Memory.
// Each access is inlined, as DirectMemory's are: GCC at -Os kept these members out of line, a call per store in the
// wrapper functions (0.38 ms a frame on the title's heavy window, s81's census). With no hook a store costs one load
// and a branch more than Memory's.
#if defined(__GNUC__)
#define JSRF_RC_SHADOW_ACCESS __attribute__((always_inline)) inline
#else
#define JSRF_RC_SHADOW_ACCESS inline
#endif
template <class Base>
class ShadowAccess : public Base {
  public:
    JSRF_RC_SHADOW_ACCESS void store8(uint32_t a, uint8_t v) const { Base::store8(a, v); note(a, 1); }
    JSRF_RC_SHADOW_ACCESS void store16(uint32_t a, uint16_t v) const { Base::store16(a, v); note(a, 2); }
    JSRF_RC_SHADOW_ACCESS void store32(uint32_t a, uint32_t v) const { Base::store32(a, v); note(a, 4); }
    JSRF_RC_SHADOW_ACCESS void store64(uint32_t a, uint64_t v) const { Base::store64(a, v); note(a, 8); }
    JSRF_RC_SHADOW_ACCESS void store_f32(uint32_t a, float v) const { Base::store_f32(a, v); note(a, 4); }
    JSRF_RC_SHADOW_ACCESS void store_f64(uint32_t a, double v) const { Base::store_f64(a, v); note(a, 8); }
    JSRF_RC_SHADOW_ACCESS void store128(uint32_t a, const Xmm& v) const { Base::store128(a, v); note(a, 16); }

  private:
    JSRF_RC_SHADOW_ACCESS static void note(uint32_t a, uint32_t size) {
        if (g_shadow_store_hook != nullptr && overlaps_shadow_region(a, size)) g_shadow_store_hook(a, size);
    }
};
#undef JSRF_RC_SHADOW_ACCESS

// Every backward jump of a translation (a loop) passes this (tools/recomp/emit.py goto_label, spec M16-D9). The x86
// code reads guest memory on every iteration, and another guest thread may write it: CRI's idle-counter thread
// 0x0013B180 counts until a flag another thread sets. With the base in a local a loop whose body has no call has
// nothing else that makes the compiler read memory again, and GCC kept that flag in a register for good. A signal
// fence orders the compiler only: no instruction, on every compiler.
#define JSRF_RC_LOOP_BARRIER() std::atomic_signal_fence(std::memory_order_seq_cst)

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
