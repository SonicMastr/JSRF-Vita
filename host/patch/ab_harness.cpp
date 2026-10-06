#include "patch/ab_harness.h"

#include <xkrnl/kernel.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>

#include "patch/exec_arena.h"
#include "patch/game_replacements.h"
#include "symbols/csv.h"

namespace host::patch {
namespace {

constexpr uint32_t kJmpBytes = 5;
constexpr uint32_t kGameGlobalsBegin = 0x001EB760, kGameGlobalsEnd = 0x0027E074;   // spec M4b-D8

struct Row {
    const game::Replacement* replacement = nullptr;
    uint8_t* site = nullptr;
    uint8_t original[kJmpBytes] = {};   // the original's first bytes (the row's own)
    uint8_t jmp[kJmpBytes] = {};        // the JMP to its A/B entry, as patched
    uint64_t calls = 0;
};

struct Harness {
    AbConfig config;
    std::map<const void*, Row> rows;   // by the replacement's function address (game::AbServices' key)
    std::vector<std::vector<uint8_t>> before, after_original;   // per region
    std::atomic<uint64_t> comparisons{0};   // read by ab_summary on whichever thread ends the process
    game::AbServices services;
};
Harness* g_harness = nullptr;

void snapshot(std::vector<std::vector<uint8_t>>& into) {
    into.resize(g_harness->config.regions.size());
    for (size_t i = 0; i < into.size(); ++i) {
        const AbRegion& r = g_harness->config.regions[i];
        into[i].assign(r.host, r.host + r.size);
    }
}

void restore(const std::vector<std::vector<uint8_t>>& from) {
    for (size_t i = 0; i < from.size(); ++i) std::memcpy(g_harness->config.regions[i].host, from[i].data(), from[i].size());
}

void write_site(uint8_t* site, const uint8_t* bytes) {
    std::memcpy(site, bytes, kJmpBytes);
    flush_icache(site, kJmpBytes);
}

bool due(const void* key) {
    const auto found = g_harness->rows.find(key);
    if (found == g_harness->rows.end()) return false;
    return ++found->second.calls % g_harness->config.every == 0;
}

xkrnl::GuestRegs run_original(const void* key, const uint32_t* args, uint32_t count, xkrnl::GuestRegs in) {
    Row& row = g_harness->rows.at(key);
    snapshot(g_harness->before);
    // Spec M7-D4: under the run token no other guest thread runs, so the original can have its bytes back for this
    // one call. (An original that waits in the kernel gives the token away; such functions cannot be A/B-tested this
    // way, and none of M7's can wait.)
    write_site(row.site, row.original);
    const xkrnl::GuestRegs regs =
        xkrnl::call_guest_regs(reinterpret_cast<const void*>(uintptr_t(row.replacement->address)), args, count, in);
    write_site(row.site, row.jmp);
    snapshot(g_harness->after_original);
    restore(g_harness->before);
    return regs;
}

std::string hex32(uint32_t v) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", v);
    return text;
}

// The first difference between the original's result and the replacement's, as the caller sees it (spec M7-D5), or
// "".
std::string register_difference(const game::Replacement& r, const xkrnl::GuestRegs& o, const xkrnl::GuestRegs& n) {
    char text[160] = "";
    switch (r.returns) {
        case game::Returns::Nothing:
            break;
        case game::Returns::Eax:
            if (o.eax != n.eax) std::snprintf(text, sizeof text, "EAX: original %s, replacement %s", hex32(o.eax).c_str(),
                                              hex32(n.eax).c_str());
            break;
        case game::Returns::EaxEdx:
            if (o.eax != n.eax || o.edx != n.edx)
                std::snprintf(text, sizeof text, "EDX:EAX: original %s:%s, replacement %s:%s", hex32(o.edx).c_str(),
                              hex32(o.eax).c_str(), hex32(n.edx).c_str(), hex32(n.eax).c_str());
            break;
        case game::Returns::Float:
            // ST0 holds the x87's extended value; the caller stores a float.
            if (float(o.st0) != float(n.st0))
                std::snprintf(text, sizeof text, "ST0: original %.9g, replacement %.9g", double(float(o.st0)),
                              double(float(n.st0)));
            break;
        case game::Returns::Double:
            if (o.st0 != n.st0) std::snprintf(text, sizeof text, "ST0: original %.17g, replacement %.17g", o.st0, n.st0);
            break;
    }
    return text;
}

std::string memory_difference() {
    for (size_t i = 0; i < g_harness->config.regions.size(); ++i) {
        const AbRegion& r = g_harness->config.regions[i];
        const std::vector<uint8_t>& want = g_harness->after_original[i];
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
    ++g_harness->comparisons;
    std::string what = register_difference(*row.replacement, original, replacement);
    if (what.empty()) what = memory_difference();
    if (what.empty()) return;
    g_harness->config.stop(std::string("A/B: ") + row.replacement->name + " differs from the original at call " +
                           std::to_string(row.calls) + ": " + what);
}

}  // namespace

bool start_ab(AbConfig config, std::string& err) {
    stop_ab();
    auto* h = new Harness;
    h->config = std::move(config);
    if (h->config.every == 0) h->config.every = 1;
    for (const game::Replacement* r : h->config.rows) {
        Row row;
        row.replacement = r;
        row.site = h->config.code.ptr(r->address, kJmpBytes);
        if (!row.site) {
            err = std::string("A/B: ") + r->name + " at " + symbols::hex8(r->address) + " is outside the image";
            delete h;
            return false;
        }
        // The row's bytes are the original's first ones (checked when the row was patched).
        const std::vector<uint8_t> original = parse_hex(r->bytes);
        if (original.size() < kJmpBytes) {
            err = std::string("A/B: ") + r->name + "'s bytes do not cover the JMP";
            delete h;
            return false;
        }
        std::memcpy(row.original, original.data(), kJmpBytes);
        std::memcpy(row.jmp, row.site, kJmpBytes);
        h->rows[r->function] = row;
    }
    h->services = game::AbServices{&due, &run_original, &compare};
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
    return "A/B: " + std::to_string(g_harness->comparisons.load()) + " comparisons";
}

std::vector<AbRegion> game_global_regions() {
    return {AbRegion{kGameGlobalsBegin, reinterpret_cast<uint8_t*>(uintptr_t(kGameGlobalsBegin)),
                     kGameGlobalsEnd - kGameGlobalsBegin}};
}

}  // namespace host::patch
