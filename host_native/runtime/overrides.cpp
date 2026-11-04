#include "overrides.h"

#include <game/recomp/runtime.h>
#include <xmem/thread_tag.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <utility>
#include <vector>

#include "split/split.h"

namespace native {
namespace {

using game::recomp::Cpu;

// What each bridge runs: an adapter, or, with none, a trap naming the function. Written before the game starts
// (override_with_adapter, override_with_trap), read after.
struct Override {
    xkrnl::NativeEntry entry = nullptr;
    const char* trap_name = nullptr;
    uint32_t address = 0;
    bool game_row = false;      // a decompiled function: run_game_row with `shape`
    xkrnl::CallShape shape{};
    // What the slot runs: the bridge at this record's index, or a game row's compile-time bridge.
    game::recomp::Function installed = nullptr;
};
std::array<Override, kMaxOverrides> g_overrides{};
std::mutex g_lock;
size_t g_used = 0;
std::vector<uint32_t> g_overridden;   // the addresses, to put their translations back

void default_trap(const char* name, uint32_t address) {
    std::fprintf(stderr, "native: the game called %s at 0x%08X, which has no replacement\n", name, unsigned(address));
    std::fflush(stderr);
    std::abort();
}
TrapHandler g_trap = &default_trap;

template <size_t N>
void store_stack_words(uint32_t address, const uint32_t (&words)[N]) {
    // M14-D10's private save area is contiguous and unaligned guest memory.
    // No guest callback runs until it is complete. With no M13-D11 observer,
    // each word is one move from the base read once (not a memcpy of a local
    // array, which GCC built in vector registers and stored lane by lane), in
    // xmem::host's integer arithmetic, which a base of 0 keeps well defined.
    if (!game::recomp::g_write_hook) {
        const uintptr_t base = xmem::base();
        for (size_t i = 0; i < N; ++i)
            std::memcpy(reinterpret_cast<void*>(base + uint32_t(address + i * 4)), &words[i], 4);
        return;
    }
    // The original keeper/switch writes downward. Retain hook-before-write
    // order, including a hook that changes or clears itself during a call.
    for (size_t i = N; i-- > 0;)
        game::recomp::store32(address + uint32_t(i * 4), words[i]);
}

void copy_stack_arguments(uint32_t destination, uint32_t source, uint32_t bytes) {
    if (!bytes) return;
    // The copied arguments end below the caller's return address; originals
    // begin above it. M14-D10 guarantees these ranges never overlap.
    if (!game::recomp::g_write_hook) {
        std::memcpy(xmem::host<uint8_t>(destination), xmem::host<uint8_t>(source), bytes);
        return;
    }
    for (uint32_t i = 0; i < bytes; i += 4)
        game::recomp::store32(destination + i, game::recomp::load32(source + i));
}

template <size_t I>
void bridge(Cpu& c) {
    const Override& o = g_overrides[I];
    if (o.game_row)
        run_game_row(c, o.entry, o.shape);
    else if (o.entry)
        run_adapter(c, o.entry);
    else
        g_trap(o.trap_name, o.address);
}

template <size_t... I>
constexpr std::array<game::recomp::Function, sizeof...(I)> make_bridges(std::index_sequence<I...>) {
    return {&bridge<I>...};
}

constexpr std::array<game::recomp::Function, kMaxOverrides> kBridges =
    make_bridges(std::make_index_sequence<kMaxOverrides>{});

// Points the next bridge at `o` and the translation's slot at that bridge, or at `specialized` when one is given: a
// game row's compile-time bridge, which needs no record to run but keeps one for game_row_matches.
// Counts the changes of what any slot holds (spec M20-D2: the guest-call registry resolves a target once and keeps the
// answer while this stays the same). Written under g_lock, at boot and in tests; read by the registry's fast path.
uint32_t g_slot_generation = 1;

bool install(uint32_t address, Override o, game::recomp::Function specialized = nullptr) {
    std::lock_guard<std::mutex> guard(g_lock);
    ++g_slot_generation;
    if (g_used == kMaxOverrides) {
        std::fprintf(stderr, "native: more than %llu overrides (override at 0x%08X)\n",
                     static_cast<unsigned long long>(kMaxOverrides), unsigned(address));
        std::abort();
    }
    o.installed = specialized ? specialized : kBridges[g_used];
    g_overrides[g_used] = o;
    if (!game::recomp::set_override(address, o.installed)) return false;
    ++g_used;
    g_overridden.push_back(address);
    return true;
}

}  // namespace

void run_adapter(Cpu& c, xkrnl::NativeEntry entry) {
    // Spec M25-D3: the split worker runs no host replacement (a kernel import, an XDK function: D3D, DSOUND, XAPI): it has
    // no Xbox identity, and the call's order with the game thread's would not be the serial run's.
    if (xmem::thread_tag() == xmem::kSplitWorkerTag) {
        char what[96];
        std::snprintf(what, sizeof what, "a kernel or XDK function called from 0x%08X",
                      unsigned(game::recomp::load32(c.esp)));
        game::split::unsupported(what);
    }
    // The guest stack as the hybrid host's guest->host switch leaves it (libs/xkrnl/src/x86/stack_switch.cpp,
    // xkrnl_guest_entry_common), so the two hosts' runs hash alike (spec M14-D10): the game reads stack it never wrote
    // (MSVC's `push ecx` reserves a local; 0x0006EA90 copies a part-filled stack buffer into the heap), and what it
    // reads there is what host calls left. Below the return address at ESP the switch pushes the target, zeroed on
    // the way out, and its save area: EBP, ESI, EDI, EAX, ECX, EDX, with 0 written over EAX and EDX before the call
    // (they often hold what the last host function left, which differs between the hosts, below). Guest code a host
    // function calls (an APC, a DPC as the virtual clock moves) runs below the save area.
    const uint32_t ret_slot = c.esp;
    const uint32_t ret = game::recomp::load32(ret_slot);
    const uint32_t saved[] = {0, c.ecx, 0, c.edi, c.esi, c.ebp, 0};
    store_stack_words(ret_slot - sizeof saved, saved);
    xkrnl::GuestFrame frame;
    frame.eax = c.eax;
    frame.ecx = c.ecx;
    frame.edx = c.edx;
    frame.esp = ret_slot;
    c.esp = ret_slot - 28;
    entry(frame);
    // The switch returns through the return address moved up by the argument bytes the callee popped (where RET n
    // would have left ESP), over the last argument, and with ECX pointing at it. EAX and EDX differ on purpose: the
    // hybrid switch leaves the host function's own (whatever its compiler left there for a void or 32-bit result,
    // spec M4b-R6), which no other host can reproduce, so here EDX comes back as it was unless the result is 64 bits,
    // and EAX unless the result is in it. No caller reads them (MSVC treats them as clobbered by a call), but the next
    // host call's save area did keep them on the guest stack, where save_game.txt's save copied one into the heap at
    // frame 5033 (0x00067B60 copies a 720-byte stack struct, unwritten fields included): so both hosts write 0 over the
    // save area's EAX and EDX (above). A game function that pushes such a register itself would still differ.
    const uint32_t popped = frame.esp - ret_slot - 4;
    game::recomp::store32(ret_slot + popped, ret);
    c.eax = frame.eax;
    c.ecx = ret_slot + popped;
    c.edx = frame.edx;
    c.esp = frame.esp;
    if (frame.returns_float) c.st0 = frame.st0;
    c.returns_float = frame.returns_float;
}

void run_game_row(Cpu& c, xkrnl::NativeEntry entry, const xkrnl::CallShape& shape) {
    using game::recomp::store32;
    // On the hybrid host a decompiled function's original starts with a JMP to its register-keeping entry
    // (host/patch/register_keeper.cpp), which in deterministic mode CALLs the function through the guest->host switch
    // (libs/xkrnl/src/x86/stack_switch.cpp). Below the caller's return address at E the two leave, in order:
    //   - the keeper's saved EAX (only when the result is not in EAX), ECX and EDX;
    //   - copies of the stack arguments, the last one zeroed when the callee pops them (the switch moved the keeper's
    //     return address there, and the keeper zeroes it);
    //   - the keeper's CALL's return address, zeroed;
    //   - the switch's target slot, zeroed, and its save area: EBP, ESI, EDI, EAX (0), ECX, EDX (0).
    // Guest code the function calls (XAPI's SetLastError) runs below that. The keeper then gives back ECX, EDX unless
    // the result is 64 bits, and EAX unless the result is there, and returns as the original's RET n would.
    const uint32_t e = c.esp;
    const uint32_t args = shape.stack_bytes;
    const uint32_t eax = c.eax, ecx = c.ecx, edx = c.edx;
    uint32_t p = e;
    if (shape.result_in_eax) {
        const uint32_t kept[] = {edx, ecx};
        p -= sizeof kept; store_stack_words(p, kept);
    } else {
        const uint32_t kept[] = {edx, ecx, eax};
        p -= sizeof kept; store_stack_words(p, kept);
    }
    copy_stack_arguments(p - args, e + 4, args);
    const uint32_t keeper_return = p - args - 4;
    const uint32_t saved[] = {0, ecx, 0, c.edi, c.esi, c.ebp, 0, 0};
    store_stack_words(keeper_return - 28, saved);
    xkrnl::GuestFrame frame;
    frame.eax = eax;
    frame.ecx = ecx;
    frame.edx = edx;
    frame.esp = keeper_return;   // the function reads the copies, above the keeper's return address
    c.esp = keeper_return - 28;
    entry(frame);
    if (shape.callee_pops && args != 0) store32(keeper_return + args, 0);
    c.eax = shape.result_in_eax ? frame.eax : eax;
    c.ecx = ecx;
    c.edx = shape.result_in_edx ? frame.edx : edx;
    c.esp = e + 4 + (shape.callee_pops ? args : 0);
    if (frame.returns_float) c.st0 = frame.st0;
    c.returns_float = frame.returns_float;
}

bool override_with_adapter(uint32_t address, xkrnl::NativeEntry entry) {
    Override o;
    o.entry = entry;
    o.address = address;
    return install(address, o);
}

bool override_with_game_row(uint32_t address, xkrnl::NativeEntry entry, const xkrnl::CallShape& shape) {
    Override o;
    o.entry = entry;
    o.address = address;
    o.game_row = true;
    o.shape = shape;
    return install(address, o);
}

bool override_with_game_row(uint32_t address, xkrnl::NativeEntry entry, const xkrnl::CallShape& shape,
                            game::recomp::Function bridge) {
    if (!bridge) return false;
    Override o;
    o.entry = entry;
    o.address = address;
    o.game_row = true;
    o.shape = shape;
    return install(address, o, bridge);
}

bool override_with_trap(uint32_t address, const char* name) {
    Override o;
    o.trap_name = name;
    o.address = address;
    return install(address, o);
}

bool override_with_function(uint32_t address, game::recomp::Function entry) {
    if (!entry) return false;
    std::lock_guard<std::mutex> guard(g_lock);
    ++g_slot_generation;
    if (!game::recomp::set_override(address, entry)) return false;
    g_overridden.push_back(address);
    return true;
}

bool game_row_matches(uint32_t address, xkrnl::NativeEntry entry, const xkrnl::CallShape& shape) {
    std::lock_guard<std::mutex> guard(g_lock);
    const auto current = game::recomp::find_function(address);
    for (size_t i = 0; i < g_used; ++i) {
        const Override& row = g_overrides[i];
        if (row.address != address || current != row.installed) continue;
        return row.game_row && row.entry == entry && row.shape.stack_bytes == shape.stack_bytes &&
               row.shape.callee_pops == shape.callee_pops && row.shape.result_in_eax == shape.result_in_eax &&
               row.shape.result_in_edx == shape.result_in_edx;
    }
    return false;
}

void set_trap_handler(TrapHandler handler) {
    g_trap = handler ? handler : &default_trap;
}

bool pops_like_original(uint32_t address, const xkrnl::CallShape& shape, std::string& err) {
    const uint32_t original = game::recomp::original_ret_bytes(address);
    if (original == game::recomp::kRetUnknown || original == shape.popped()) return true;
    err = "pops " + std::to_string(shape.popped()) + " argument bytes where the original's RET pops " +
          std::to_string(original);
    return false;
}

const uint32_t* slot_generation() {
    return &g_slot_generation;
}

void clear_overrides() {
    std::lock_guard<std::mutex> guard(g_lock);
    ++g_slot_generation;
    for (uint32_t address : g_overridden) game::recomp::set_override(address, nullptr);
    g_overridden.clear();
    g_overrides.fill(Override{});
    g_used = 0;
}

}  // namespace native
