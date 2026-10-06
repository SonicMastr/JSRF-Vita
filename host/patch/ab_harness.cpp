#include "patch/ab_harness.h"

#include <xkrnl/kernel.h>
#include <xmem/guest.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>

#include "lockstep/regions.h"
#include "patch/exec_arena.h"
#include "patch/game_replacements.h"
#include "symbols/csv.h"

namespace host::patch {
namespace {

constexpr uint32_t kJmpBytes = 5;

struct Row {
    const game::Replacement* replacement = nullptr;
    uint8_t* site = nullptr;
    uint8_t original[kJmpBytes] = {};   // the original's first bytes (the row's own)
    uint8_t jmp[kJmpBytes] = {};        // the JMP to its A/B entry, as patched
    uint64_t calls = 0;                 // touched only by the guest thread that calls the function
    std::atomic<uint32_t> comparisons{0};   // read by ab_summary on whichever thread ends the process
    bool compared = false;              // listed with --ab
    bool original_only = false;         // the stack scrub runs this row's original (it is not replaced)
};

// Memory compared for one call: its regions and their contents before the original ran and after it.
struct Snapshot {
    std::vector<std::vector<uint8_t>> before, after_original;   // per region
};

struct Harness {
    AbConfig config;
    std::map<const void*, Row> rows;   // by the replacement's function address (game::AbServices' key)
    Snapshot globals;                  // config.regions: the game globals
    std::vector<AbRegion> call_regions;   // the current comparison's footprint (spec M9-D7)
    Snapshot call;
    std::atomic<uint64_t> comparisons{0};
    game::AbServices services;
};
Harness* g_harness = nullptr;

void snapshot(const std::vector<AbRegion>& regions, std::vector<std::vector<uint8_t>>& into) {
    into.resize(regions.size());
    for (size_t i = 0; i < into.size(); ++i) into[i].assign(regions[i].host, regions[i].host + regions[i].size);
}

void restore(const std::vector<AbRegion>& regions, const std::vector<std::vector<uint8_t>>& from) {
    for (size_t i = 0; i < from.size(); ++i) std::memcpy(regions[i].host, from[i].data(), from[i].size());
}

// The regions `row`'s footprint names for this call (spec M9-D7), computed before the original runs: what a call
// writes can depend on state the call itself changes (a push writes the slot after the current one, then moves it).
bool footprint_regions(const Row& row, const uint32_t* args, uint32_t count, const xkrnl::GuestRegs& in,
                       std::vector<AbRegion>& out) {
    out.clear();
    if (!row.replacement->footprint) return true;
    game::Footprint footprint;
    row.replacement->footprint(game::FootprintCall{in.ecx, in.edx, args, count}, footprint);
    if (footprint.overflowed) return false;
    for (uint32_t i = 0; i < footprint.count; ++i) {
        const game::Footprint::Region& r = footprint.regions[i];
        out.push_back(AbRegion{r.address, xmem::host<uint8_t>(r.address), r.size});
    }
    return true;
}

void write_site(uint8_t* site, const uint8_t* bytes) {
    std::memcpy(site, bytes, kJmpBytes);
    flush_icache(site, kJmpBytes);
}

// A row's first call and then every nth one (spec M9-D7), so a function the run reaches at all is compared.
bool due(const void* key) {
    const auto found = g_harness->rows.find(key);
    if (found == g_harness->rows.end() || !found->second.compared) return false;
    return (found->second.calls++ % g_harness->config.every) == 0;
}

// The stack scrub (spec M11-D8). A row that is not replaced runs its original with its bytes back for the call, as A/B
// runs one, but nothing is compared or restored. Another guest thread running meanwhile could call the row and miss
// its scrub, so that stops the run, as in A/B (spec M7-D4).
bool runs_original(const void* key) {
    const auto found = g_harness->rows.find(key);
    return found != g_harness->rows.end() && found->second.original_only;
}

xkrnl::GuestRegs call_original(const void* key, const uint32_t* args, uint32_t count, xkrnl::GuestRegs in) {
    Row& row = g_harness->rows.at(key);
    const auto& activity = g_harness->config.kernel_activity;
    const uint64_t activity_before = activity ? activity() : 0;
    write_site(row.site, row.original);
    const xkrnl::GuestRegs regs =
        xkrnl::call_guest_regs(reinterpret_cast<const void*>(uintptr_t(row.replacement->address)), args, count, in);
    write_site(row.site, row.jmp);
    if (activity && activity() != activity_before) {
        g_harness->config.stop(std::string("stack scrub: ") + row.replacement->name +
                               "'s original let other code run, which could call it unscrubbed (spec M11-D8)");
    }
    return regs;
}

// After every call of a scrubbed row: zero the guest stack below the call, from the entry's save area down by
// scrub_bytes (or to the stack's bottom). The original wrote its frame there and the replacement wrote nothing, so a
// later read of stack the game never wrote finds zeros in both runs.
void after_call(const void*) {
    uint32_t low = 0, top = 0;
    if (!xkrnl::guest_stack_below_entry(&low, &top)) return;
    const uint32_t bytes = g_harness->config.scrub_bytes;
    const uint32_t start = top - low > bytes ? top - bytes : low;
    std::memset(reinterpret_cast<void*>(uintptr_t(start)), 0, top - start);
}

xkrnl::GuestRegs run_original(const void* key, const uint32_t* args, uint32_t count, xkrnl::GuestRegs in) {
    Row& row = g_harness->rows.at(key);
    Harness& h = *g_harness;
    if (!footprint_regions(row, args, count, in, h.call_regions)) {
        h.call_regions.clear();
        h.config.stop(std::string("A/B: ") + row.replacement->name + "'s footprint has more than " +
                      std::to_string(game::Footprint::kMaxRegions) + " regions (spec M9-D7)");
    }
    snapshot(h.config.regions, h.globals.before);
    snapshot(h.call_regions, h.call.before);
    // Spec M7-D4: while the run token stays with this thread no other guest thread runs, so the original can have its
    // bytes back for this one call. The kernel's activity count tells whether it stayed: an original that waits,
    // reaches a preemption point or moves the virtual clock (which runs due DPCs, the vblank among them) lets other
    // code run, and then this comparison means nothing.
    // Known limit: an exception that guest SEH catches inside the original unwinds past this frame, so the JMP is not
    // written back and A/B stays off. None of M7's functions can raise.
    const auto& activity = g_harness->config.kernel_activity;
    const uint64_t activity_before = activity ? activity() : 0;
    write_site(row.site, row.original);
    const xkrnl::GuestRegs regs =
        xkrnl::call_guest_regs(reinterpret_cast<const void*>(uintptr_t(row.replacement->address)), args, count, in);
    write_site(row.site, row.jmp);
    if (activity && activity() != activity_before) {
        g_harness->config.stop(std::string("A/B: ") + row.replacement->name + "'s original let other code run at call " +
                               std::to_string(row.calls) +
                               " (the run token or the virtual clock moved), so A/B cannot compare it (spec M7-D4)");
    }
    snapshot(h.config.regions, h.globals.after_original);
    snapshot(h.call_regions, h.call.after_original);
    // The globals first, then the footprint: both snapshots were taken together, so where they overlap they agree.
    restore(h.config.regions, h.globals.before);
    restore(h.call_regions, h.call.before);
    return regs;
}

std::string hex32(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", v);
    return text;
}

template <typename T>
uint64_t bits_of(T value) {
    uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof value);
    return bits;
}

// The first difference between the original's result and the replacement's, as the caller sees it (spec M7-D5), or
// "". Only the result's own bytes count: an original returning a bool or a short leaves EAX's upper bytes undefined.
std::string register_difference(const game::Replacement& r, const xkrnl::GuestRegs& o, const xkrnl::GuestRegs& n) {
    char text[160] = "";
    switch (r.returns) {
        case game::Returns::Nothing:
            break;
        case game::Returns::Eax: {
            const uint32_t mask = r.result_bytes >= 4 ? 0xFFFFFFFFu : (1u << (8 * r.result_bytes)) - 1;
            if ((o.eax & mask) != (n.eax & mask))
                std::snprintf(text, sizeof text, "EAX: original %s, replacement %s", hex32(o.eax & mask).c_str(),
                              hex32(n.eax & mask).c_str());
            break;
        }
        case game::Returns::EaxEdx:
            if (o.eax != n.eax || o.edx != n.edx)
                std::snprintf(text, sizeof text, "EDX:EAX: original %s:%s, replacement %s:%s", hex32(o.edx).c_str(),
                              hex32(o.eax).c_str(), hex32(n.edx).c_str(), hex32(n.eax).c_str());
            break;
        case game::Returns::Float:
            // ST0 holds the x87's extended value; the caller stores a float (checked per function: rng.cpp). Bits are
            // compared, so two equal NaNs match.
            if (bits_of(float(o.st0)) != bits_of(float(n.st0)))
                std::snprintf(text, sizeof text, "ST0: original %.9g, replacement %.9g", double(float(o.st0)),
                              double(float(n.st0)));
            break;
        case game::Returns::Double:
            if (bits_of(o.st0) != bits_of(n.st0))
                std::snprintf(text, sizeof text, "ST0: original %.17g, replacement %.17g", o.st0, n.st0);
            break;
    }
    return text;
}

std::string memory_difference(const std::vector<AbRegion>& regions, const Snapshot& snapshot) {
    for (size_t i = 0; i < regions.size(); ++i) {
        const AbRegion& r = regions[i];
        const std::vector<uint8_t>& want = snapshot.after_original[i];
        if (std::memcmp(r.host, want.data(), r.size) == 0) continue;   // the usual case, and much faster than a scan
        for (uint32_t off = 0; off < r.size; ++off) {
            if (r.host[off] == want[off]) continue;
            const uint32_t dword = off & ~3u;
            uint32_t o = 0, n = 0;
            std::memcpy(&o, &want[dword], std::min<uint32_t>(4, r.size - dword));
            std::memcpy(&n, &r.host[dword], std::min<uint32_t>(4, r.size - dword));
            return "memory at " + hex32(r.va + dword) + ": original " + hex32(o) + ", replacement " + hex32(n);
        }
    }
    return "";
}

void compare(const void* key, const xkrnl::GuestRegs& original, const xkrnl::GuestRegs& replacement) {
    Row& row = g_harness->rows.at(key);
    ++row.comparisons;
    ++g_harness->comparisons;
    std::string what = register_difference(*row.replacement, original, replacement);
    if (what.empty()) what = memory_difference(g_harness->config.regions, g_harness->globals);
    if (what.empty()) what = memory_difference(g_harness->call_regions, g_harness->call);
    if (what.empty()) return;
    g_harness->config.stop(std::string("A/B: ") + row.replacement->name + " differs from the original at call " +
                           std::to_string(row.calls) + ": " + what);
}

// Why `r` cannot be compared, or "".
std::string refusal(const game::Replacement& r, const Harness& h) {
    const std::string name = std::string("A/B: ") + r.name;
    if (r.lockstep_only_reason)
        return name + " is checked by lockstep only: " + r.lockstep_only_reason + " (spec M11-D3)";
    // Spec M7-D5: only the regions are snapshotted and compared, so a write through a pointer would be applied twice
    // (by the original, then by the replacement) and never compared, unless the row declares it (M9-D7).
    if (r.takes_pointers && !r.footprint)
        return name + " takes a pointer or `this` and declares no footprint, so its writes through it would not be " +
               "compared (spec M7-D5, M9-D7)";
    if (h.rows.count(r.function)) return name + " shares its function with another row";
    if (!h.config.code.ptr(r.address, kJmpBytes)) return name + " at " + symbols::hex8(r.address) + " is outside the image";
    if (parse_hex(r.bytes).size() < kJmpBytes) return name + "'s bytes do not cover the JMP";
    return "";
}

}  // namespace

bool start_ab(AbConfig config, std::string& err) {
    stop_ab();
    auto* h = new Harness;
    h->config = std::move(config);
    if (h->config.every == 0) h->config.every = 1;
    const auto add_row = [&](const game::Replacement* r) -> Row* {
        if (!h->config.code.ptr(r->address, kJmpBytes) || parse_hex(r->bytes).size() < kJmpBytes) {
            err = std::string("A/B: ") + r->name + " at " + symbols::hex8(r->address) + " cannot be wrapped";
            return nullptr;
        }
        Row& row = h->rows[r->function];
        row.replacement = r;
        row.site = h->config.code.ptr(r->address, kJmpBytes);
        // The row's bytes are the original's first ones (checked when the row was patched).
        std::memcpy(row.original, parse_hex(r->bytes).data(), kJmpBytes);
        std::memcpy(row.jmp, row.site, kJmpBytes);
        return &row;
    };
    for (const game::Replacement* r : h->config.rows) {
        err = refusal(*r, *h);
        Row* row = err.empty() ? add_row(r) : nullptr;
        if (!row) {
            delete h;
            return false;
        }
        row->compared = true;
    }
    for (const game::Replacement* r : h->config.scrubbed) {
        if (h->rows.count(r->function)) continue;   // a compared row, already added
        if (!add_row(r)) {
            delete h;
            return false;
        }
    }
    for (const game::Replacement* r : h->config.originals) {
        const auto found = h->rows.find(r->function);
        if (found != h->rows.end()) found->second.original_only = true;
    }
    h->services = game::AbServices{&due, &run_original, &compare};
    if (h->config.scrub_bytes > 0) {
        h->services.runs_original = &runs_original;
        h->services.call_original = &call_original;
        h->services.after_call = &after_call;
    }
    g_harness = h;
    game::set_ab_services(&g_harness->services);
    return true;
}

void stop_ab() {
    game::set_ab_services(nullptr);
    delete g_harness;
    g_harness = nullptr;
}

uint64_t ab_comparisons() {
    return g_harness ? g_harness->comparisons.load() : 0;
}

std::string ab_summary() {
    if (!g_harness) return "";
    std::string rows;
    for (const game::Replacement* r : g_harness->config.rows) {
        rows += std::string(rows.empty() ? "" : ", ") + r->name + " " +
                std::to_string(g_harness->rows.at(r->function).comparisons.load());
    }
    return "A/B: " + std::to_string(g_harness->comparisons.load()) + " comparisons (" + rows + ")";
}

std::vector<AbRegion> game_global_regions() {
    using lockstep::kGameGlobalsBegin;
    using lockstep::kGameGlobalsEnd;
    return {AbRegion{kGameGlobalsBegin, reinterpret_cast<uint8_t*>(uintptr_t(kGameGlobalsBegin)),
                     kGameGlobalsEnd - kGameGlobalsBegin}};
}

}  // namespace host::patch
