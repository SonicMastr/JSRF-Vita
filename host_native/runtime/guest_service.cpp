#include "guest_service.h"

#include <game/guest.h>
#include <game/recomp/cpu.h>

#include <xmem/thread_tag.h>

#include <atomic>
#include <cstdio>
#include <unordered_map>

#include "game_overrides.h"
#include "guest_calls.h"
#include "overrides.h"
#include "split/split.h"

namespace native {
namespace {

using game::recomp::Cpu;

struct Entry {
    GuestServiceRow row;
    game::recomp::Function* slot = nullptr;   // the target's dispatch slot, read at each call
};

// The registry: open addressing over the row addresses (a power of two, at most half full), probed linearly. Written
// at installation, before guest code runs; read-only afterwards.
std::vector<Entry> g_table;
uint32_t g_mask = 0;
uint32_t g_shift = 28;   // 32 - log2(the table's size)
// Statistics for the exit line, bumped with a plain load and store (no read-modify-write): an atomic add is an
// LDREXD/STREXD loop with barriers on the Cortex-A9, which cost the title's game thread more than the direct call it
// counted (p40 on the device, 2026-10-21). Calls on two threads at once may lose a count; a single thread's are exact.
std::atomic<uint32_t> g_direct{0};
std::atomic<uint32_t> g_translated{0};

void bump(std::atomic<uint32_t>& counter) {
    counter.store(counter.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
}

size_t home(uint32_t address) {
    return size_t((address * 0x9E3779B1u) >> g_shift);   // Fibonacci hashing: no division (the Cortex-A9 has none)
}

const Entry* find(uint32_t address) {
    if (g_table.empty()) return nullptr;
    for (size_t i = home(address);; i = (i + 1) & g_mask) {
        const Entry& e = g_table[i];
        if (e.row.address == address) return &e;
        if (e.row.address == 0) return nullptr;
    }
}

xkrnl::CallConv conv_of(game::guest::Convention c) {
    switch (c) {
        case game::guest::Convention::Cdecl: return xkrnl::CallConv::Cdecl;
        case game::guest::Convention::Stdcall: return xkrnl::CallConv::Stdcall;
        case game::guest::Convention::Fastcall: return xkrnl::CallConv::Fastcall;
        case game::guest::Convention::Thiscall: return xkrnl::CallConv::Thiscall;
    }
    return xkrnl::CallConv::None;
}

game::guest::Returned translated(const game::guest::Call& k) {
    Cpu& c = thread_cpu_fast();
    const uint32_t esp = c.esp;
    const uint32_t ebx = c.ebx, esi = c.esi, edi = c.edi, ebp = c.ebp;
    for (uint32_t i = k.count; i-- > 0;) {
        c.esp -= 4;
        game::recomp::store32(c.esp, k.args[i]);
    }
    c.esp -= 4;
    game::recomp::store32(c.esp, kHostReturnAddress);
    c.eax = k.target;
    c.ecx = k.ecx;
    c.edx = k.edx;
    c.ebx = c.esi = c.edi = c.ebp = 0;
    game::recomp::call_indirect(c, k.target);
    game::guest::Returned r;
    r.eax = c.eax;
    r.edx = c.edx;
    r.st0 = c.st0;
    // A stdcall, fastcall or thiscall callee popped its arguments and a cdecl one left them; either way the caller's
    // ESP comes back.
    c.esp = esp;
    c.ebx = ebx;
    c.esi = esi;
    c.edi = edi;
    c.ebp = ebp;
    bump(g_translated);
    return r;
}

// The registry entry a call of this shape may run directly: the target's row, selected in its slot, with the call's
// convention and stack dwords. Null otherwise.
const Entry* direct_entry(const game::guest::Call& k) {
    const Entry* e = find(k.target);
    if (e && e->slot && *e->slot == e->row.bridge && e->row.convention == conv_of(k.convention) &&
        e->row.stack_bytes == 4 * k.count)
        return e;
    return nullptr;
}

game::guest::Returned run_direct(const void* context, const game::guest::Call& k) {
    const Entry* e = static_cast<const Entry*>(context);
    // Spec M25-D3: as run_adapter, the split worker runs no XDK replacement.
    if (e->row.host_library && xmem::thread_tag() == xmem::kSplitWorkerTag) {
        char what[64];
        std::snprintf(what, sizeof what, "the XDK function at 0x%08X", unsigned(e->row.address));
        game::split::unsupported(what);
    }
    xkrnl::GuestFrame f;
    e->row.direct(k.ecx, k.edx, k.args, f);
    bump(g_direct);
    return game::guest::Returned{f.eax, f.edx, f.st0};
}

game::guest::Returned run_translated(const void*, const game::guest::Call& k) {
    return translated(k);
}

game::guest::Returned call(const game::guest::Call& k) {
    if (const Entry* e = direct_entry(k)) return run_direct(e, k);
    return translated(k);
}

// The fast path's answer for a shape (game/include/game/guest.h): run the row directly, or the translation. It holds
// while slot_generation() keeps its value: the entries never move (g_table is written only at installation, which
// clears the core's resolved calls).
bool resolve(const game::guest::Call& k, game::guest::Resolved& out) {
    if (const Entry* e = direct_entry(k)) {
        out.run = &run_direct;
        out.context = e;
    } else {
        out.run = &run_translated;
        out.context = nullptr;
    }
    return true;
}

// A scratch block (game::guest::Scratch) is carved off the thread's guest stack, 16-byte aligned, below everything the
// guest has there; the call's own arguments and return address go below it. The cookie is the ESP before the block.
xmem::GuestAddr scratch_reserve(uint32_t bytes, uint32_t* cookie) {
    Cpu& c = thread_cpu_fast();
    *cookie = c.esp;
    c.esp = (c.esp - bytes) & ~15u;
    return c.esp;
}

void scratch_release(uint32_t cookie) {
    thread_cpu_fast().esp = cookie;
}

game::guest::Services g_services_table{&call, &scratch_reserve, &scratch_release, &resolve, nullptr};

}  // namespace

void install_guest_service(const std::vector<GuestServiceRow>& rows) {
    size_t size = 16;
    uint32_t bits = 4;
    while (size < 2 * rows.size()) {
        size *= 2;
        ++bits;
    }
    g_table.assign(size, Entry{});
    g_mask = uint32_t(size - 1);
    g_shift = 32 - bits;
    std::unordered_map<uint32_t, game::recomp::Function*> slots;
    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i) slots[entries[i].address] = entries[i].slot;
    for (const GuestServiceRow& row : rows) {
        if (row.address == 0 || find(row.address)) continue;   // the first row at an address is the registry's
        size_t i = home(row.address);
        while (g_table[i].row.address != 0) i = (i + 1) & g_mask;
        g_table[i].row = row;
        const auto found = slots.find(row.address);
        g_table[i].slot = found == slots.end() ? nullptr : found->second;
    }
    g_direct = 0;
    g_translated = 0;
    g_services_table.generation = slot_generation();
    game::guest::set_services(&g_services_table);
}

void install_guest_service_for_game_rows(const std::vector<GuestServiceRow>& extra) {
    std::vector<GuestServiceRow> rows = extra;
    for (const GameOverride& r : game_overrides())
        rows.push_back(GuestServiceRow{r.address, r.bridge, r.direct, r.convention, r.shape.stack_bytes});
    install_guest_service(rows);
}

void uninstall_guest_service() {
    game::guest::set_services(nullptr);
    g_table.clear();
    g_mask = 0;
}

GuestServiceCounts guest_service_counts() {
    return GuestServiceCounts{g_direct.load(std::memory_order_relaxed), g_translated.load(std::memory_order_relaxed)};
}

}  // namespace native
