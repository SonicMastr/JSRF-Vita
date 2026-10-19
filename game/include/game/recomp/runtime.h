#pragma once
// What the recompiled code calls besides guest memory (spec M13-D7, D8, D11): the dispatch table of entry points,
// the calls that leave the translation (to the hybrid host's x86 code, to a kernel import or library replacement),
// the time stamp counter, the atomic section of LOCK instructions, and the x87's 80-bit memory format.
#include <cstddef>
#include <cstdint>

#include "game/recomp/cpu.h"

namespace game::recomp {

using Function = void (*)(Cpu&);

// One entry point of the translation: the guest address, its function and what the translator knows of how the
// original code reaches it (the generated recomp_dispatch.cpp).
struct DispatchEntry {
    uint32_t address;
    Function function;
    uint32_t flags = 0;
    // What a native build's calls of the entry run (spec M14-D11): `function` unless the host installed an override.
    // Null for rows that have none (the hybrid host's recompiled-row list).
    Function* slot = nullptr;
    // The bytes the original's RET pops besides the return address (its RET n), or kRetUnknown (0xFFFFFFFF) when it
    // has no RET of its own: a host checks that an override pops the same (spec M14-D11).
    uint32_t ret_bytes = 0xFFFFFFFFu;
    // The bytes of code the translation decoded from the entry with no gap (0: unknown). A translation stops at every
    // other entry it reaches, so another entry inside them lies inside one of this function's instructions: the
    // hybrid host never patches it (docs/superpowers/notes/2026-10-18-recomp-table-coverage.md).
    uint32_t code_bytes = 0;
};
constexpr uint32_t kRetUnknown = 0xFFFFFFFFu;
// The address starts a function (symbols/functions.csv, discovered_functions.csv, or one the translator found);
// otherwise it is an entry inside one that calls and jumps reach (spec M13-D7), or a start that lies inside another
// function's instruction (Ghidra made FUN_00100000 inside 0x000FFFD0's MOVZX from a constant), which the translator
// demotes.
constexpr uint32_t kEntryFunctionStart = 1;
// A function start that code reaches only by CALL, never by a jump or by falling into it, so x86 code that reaches it
// always has its return address at ESP: the hybrid host may patch it (spec M13-D11).
constexpr uint32_t kEntryCallOnly = 2;

// The host's side of the calls that leave the translation. Null entries stop the run with the target's address.
struct Hooks {
    // The hybrid host (M13-D11): a call of whatever is at `target` now, with the registers of `c`. `ret` is the
    // original's return address (the address after its CALL), which the original pushed.
    void (*call_guest)(Cpu& c, uint32_t target, uint32_t ret) = nullptr;
    // The same for a jump that leaves the function (a tail call): the return address on the stack is the caller's.
    void (*tail_guest)(Cpu& c, uint32_t target) = nullptr;
    // A native build (M14): a target that is not translated game code (a kernel import, a library replacement).
    void (*call_external)(Cpu& c, uint32_t target) = nullptr;
    // RDTSC: the kernel's virtual clock in deterministic mode, as QueryPerformanceCounter (spec M3a §4.6).
    uint64_t (*timestamp)() = nullptr;
};
void set_hooks(const Hooks* hooks);
// The hooks set_hooks last set (null before then), so a caller that sets its own for a while can put them back.
const Hooks* current_hooks();

// The translation's entry points, sorted by address, and the SHA-1 (40 hex digits) of the XBE it was made from, which a
// host checks against the XBE it loads. The generated code registers them once at start, before any translated code
// runs; a later call (a test's table) replaces the table, its index and the indirect-call table together, and must not
// race a lookup or a call. It builds a page index over the table, so set_override and original_ret_bytes are one index
// load and a short scan, and the indirect-call table below. A table that is not sorted by address, each address once,
// or that has more entries than half the indirect-call table's buckets, stops the run (game::unreachable) and leaves
// the table registered before it.
void set_dispatch(const DispatchEntry* entries, size_t count, const char* xbe_sha1);
const DispatchEntry* dispatch_entries(size_t* count);
const char* translation_xbe_sha1();
// The bytes of the page index set_dispatch built over the table (0 with no table): 4 per 256-byte page of the table's
// span, at most 64 KiB.
size_t dispatch_index_bytes();
// The function an indirect call of `address` runs: its slot's (the translation, or the override the host installed),
// or null when nothing is translated there. Found through the indirect-call table, as a call finds it.
Function find_function(uint32_t address);
// Makes calls of the entry at `address` run `override` in place of its translation, in a native build (spec
// M14-D11); null puts the translation back. False when the translation has no entry, or no slot, there.
bool set_override(uint32_t address, Function override);
// The entry at `address`'s DispatchEntry::ret_bytes, or kRetUnknown when the translation has no entry there.
uint32_t original_ret_bytes(uint32_t address);

void call_guest(Cpu& c, uint32_t target, uint32_t ret);
void tail_guest(Cpu& c, uint32_t target);
void call_external(Cpu& c, uint32_t target);
// An indirect call or jump in a native build: the dispatch table's function, else call_external. It searches the
// indirect-call table from the target's home bucket on; translated code checks the home bucket at its own call site
// first (call_indirect_at_site, below) and calls this only when the target is not there.
void call_indirect(Cpu& c, uint32_t target);

// --- The indirect-call table (spec M18-D7, Task T5.3) -----------------------------------------------------------
// How a native build finds what an indirect call runs: CALL reg/[mem] (a vtable method, a callback), a jump through a
// register, and a table jump's row the translation did not see (tools/recomp/emit.py). set_dispatch builds it next to
// the page index: an open-addressing hash table over every dispatch entry's address, searched by linear probing.
//
// A bucket holds the entry's address and where its Function is kept (the entry's slot, which set_override writes, or
// its function when it has no slot), never the Function itself: a call reads the slot when it runs, so an override
// installed after the table was built (an XDK replacement, a decompiled row, a native hot path) is what runs (spec
// M14-D11), and nothing has to be told when a slot changes.
//
// Each translated call site checks the bucket its target hashes to (its home) inline and calls from there
// (call_indirect_at_site). That call is the site's own indirect branch, which the Cortex-A9 predicts from the site's
// last target; through call_indirect every site shared one branch, predicted from whichever site called last. (What
// that is worth, and what the extra text costs, is not measured: the device's whole-tick A-B decides, spec M18-D7.) Over the
// game's table (8,979 entries in 32,768 buckets), weighted by the indirect calls of the M18 T6 profile's four windows,
// 86-93% of calls find their target in its home bucket; the rest, and a target in no entry (a kernel import, a host
// routine), go through call_indirect.
struct IndirectBucket {
    uint32_t address = 0;                 // the entry's guest address
    const Function* function = nullptr;   // where the entry's Function is kept; null in an empty bucket
};
// 2^15 buckets: room for up to half as many entries (set_dispatch stops on a larger table), so a search always meets
// an empty bucket. The game's table has 8,979 entries.
constexpr unsigned kIndirectTableBits = 15;
constexpr uint32_t kIndirectTableBuckets = 1u << kIndirectTableBits;
// Written only by set_dispatch; all empty until a table is registered, so a call before then reaches call_external.
extern IndirectBucket g_indirect_table[kIndirectTableBuckets];

// The bucket where the search for `address` starts: Knuth's multiplicative hashing, the top 15 bits of the 32-bit
// product of the address and 2^32 / golden ratio (0x9E3779B9), which spreads the entries' addresses (most are 16-byte
// aligned, so their low bits say little) evenly over the buckets.
inline uint32_t indirect_home(uint32_t address) {
    return uint32_t(address * 0x9E3779B9u) >> (32 - kIndirectTableBits);
}

// Forced inline: the point is a call instruction at each site (GCC at -Os, the Vita's translation, would otherwise
// call one copy of it).
#if defined(__GNUC__)
#define JSRF_RC_CALL_SITE __attribute__((always_inline)) inline
#elif defined(_MSC_VER)
#define JSRF_RC_CALL_SITE __forceinline
#else
#define JSRF_RC_CALL_SITE inline
#endif

// An indirect call or jump of a native build's translation (the JSRF_RC_*_INDIRECT macros of recomp_generated.h),
// and of native code that calls through a guest function pointer: the target's home bucket, then its slot. The hit is
// the `if` arm, which GCC at -Os lays on the straight path. An empty bucket holds address 0 and no Function, so the
// null test keeps a call of address 0 from matching one: it reaches call_external, as any address with no entry.
JSRF_RC_CALL_SITE void call_indirect_at_site(Cpu& c, uint32_t target) {
    const IndirectBucket& home = g_indirect_table[indirect_home(target)];
    if (home.address == target && home.function != nullptr) {
        (*home.function)(c);
        return;
    }
    call_indirect(c, target);
}
#undef JSRF_RC_CALL_SITE

uint64_t read_timestamp();
// How many times the translations have read the time stamp counter: a comparison with the original, which reads the
// processor's, cannot include a call that did (spec M13-D12).
uint64_t timestamp_reads();

// LOCK read-modify-writes (M13-D3): one lock for all of them, so they are atomic with respect to each other, as the
// guest's threads only see them. In deterministic mode one guest thread runs at a time and it is never contended.
// Two calls rather than a guard object: the translated code holds no object with a destructor, because on 32-bit
// Windows MSVC registers an exception handler for one in the thread's exception list, which the game's own SEH frames
// share (fs:[0]), and the translation would read that host record where the original reads its caller's.
void atomic_begin();
void atomic_end();

// The x87's 80-bit extended format in guest memory (FLD/FSTP TBYTE), converted from and to double.
double load_f80(uint32_t address);
void store_f80(uint32_t address, double value);

// FXAM: the class of `v` in C3 C2 C0 (0x4500 mask) and its sign in C1 (0x0200).
uint16_t x87_examine(double v);

}  // namespace game::recomp
