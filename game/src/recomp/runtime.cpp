// The recompiled code's runtime (game/include/game/recomp/runtime.h, spec M13-D7, D8, D11).
#include "game/recomp/runtime.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <vector>

#include "game/kernel.h"

namespace game::recomp {
namespace {

const Hooks* g_hooks = nullptr;
const char* g_xbe_sha1 = "";
uint64_t g_timestamp_reads = 0;
std::mutex g_atomic;

}  // namespace

void stop(uint32_t address, const char* what) {
    char message[256];
    std::snprintf(message, sizeof message, "recompiled code at 0x%08X: %s (spec M13-D12)", unsigned(address), what);
    unreachable(message);
}

void set_hooks(const Hooks* hooks) {
    g_hooks = hooks;
}

const Hooks* current_hooks() {
    return g_hooks;
}

namespace {

// The page index over the dispatch table (M16 survey item 5: call_indirect was 2.4% of the Vita's CPU samples, 82% of
// them in the binary search over the whole table). Since M18 T5.3 calls find their target through the indirect-call
// table (runtime.h) instead, and the index serves the lookups that need the entry itself: set_override and
// original_ret_bytes. The span from the first entry's address to the last is cut into pages of
// 2^shift bytes, counted from the first entry; first_entry[p] is the index of the first entry whose address is at or
// past page p's start, and first_entry[pages] is the entry count. An address's entry, if it has one, lies in
// [first_entry[p], first_entry[p + 1]), so a lookup is one index load and a scan of the few entries in its page.
//
// Pages are 256 bytes. The game's translation has 8,942 entries from 0x00011000 to 0x001C3EBD: 6,959 pages, a 27,840-byte
// index, and at most 21 entries in one page (tools/dispatch_bench measures them). A wider span (a test's table) gets
// larger pages, so that the index never passes kMaxPages; the scan is still exact, only longer.
constexpr unsigned kPageShift = 8;
constexpr uint64_t kMaxPages = 16384;   // at most 64 KiB of index

struct DispatchIndex {
    const DispatchEntry* entries = nullptr;
    size_t count = 0;
    uint32_t first_address = 0;   // the table's first and last addresses: outside them nothing is translated
    uint32_t last_address = 0;
    unsigned shift = kPageShift;
    std::vector<uint32_t> first_entry;   // pages + 1 entry indices, empty when there is no table
};

DispatchIndex g_index;

// Builds the index over a table already checked to be sorted. Called only by set_dispatch, never by translated code
// (it allocates).
void build_index(const DispatchEntry* entries, size_t count) {
    g_index.entries = entries;
    g_index.count = count;
    g_index.first_entry.clear();
    if (count == 0) return;
    g_index.first_address = entries[0].address;
    g_index.last_address = entries[count - 1].address;
    const uint64_t span = uint64_t(g_index.last_address - g_index.first_address);
    unsigned shift = kPageShift;
    while ((span >> shift) + 1 > kMaxPages) ++shift;
    g_index.shift = shift;
    const size_t pages = size_t(span >> shift) + 1;
    g_index.first_entry.resize(pages + 1);
    size_t entry = 0;
    for (size_t page = 0; page <= pages; ++page) {
        // 64-bit, so the start past the last page cannot wrap around.
        const uint64_t page_start = uint64_t(g_index.first_address) + (uint64_t(page) << shift);
        while (entry < count && entries[entry].address < page_start) ++entry;
        g_index.first_entry[page] = uint32_t(entry);
    }
}

// The bucket after `bucket`, the first after the last: linear probing wraps around the table.
uint32_t next_bucket(uint32_t bucket) {
    return (bucket + 1) & (kIndirectTableBuckets - 1);
}

// Builds the indirect-call table (runtime.h, spec M18-D7) over a table already checked to be sorted, each address once,
// and at most half as long as the table has buckets. Each entry goes into the first empty bucket from its home on, in
// address order. Called only by set_dispatch.
void build_indirect_table(const DispatchEntry* entries, size_t count) {
    std::fill(std::begin(g_indirect_table), std::end(g_indirect_table), IndirectBucket{});
    for (size_t i = 0; i < count; ++i) {
        const DispatchEntry& e = entries[i];
        // An entry with nothing to run is no target: the placeholder {0, null, no slot} that tools/recomp/recomp.py
        // writes for a translation with no bodies. A bucket for it would make a call of address 0 call through a null
        // Function; without one, the call reaches call_external, as it did through the page index.
        if (!e.slot && !e.function) continue;
        uint32_t bucket = indirect_home(e.address);
        while (g_indirect_table[bucket].function != nullptr) bucket = next_bucket(bucket);
        g_indirect_table[bucket].address = e.address;
        // The slot, which set_override writes and every call reads; an entry with none (the hybrid host's rows) can
        // only ever run its function.
        g_indirect_table[bucket].function = e.slot ? e.slot : &e.function;
    }
}

// The bucket of the entry at `address`, or null when no entry has that address: the search goes from its home bucket
// to the first empty one, which every search meets, since the table is never more than half full.
const IndirectBucket* find_bucket(uint32_t address) {
    for (uint32_t bucket = indirect_home(address); g_indirect_table[bucket].function != nullptr;
         bucket = next_bucket(bucket)) {
        if (g_indirect_table[bucket].address == address) return &g_indirect_table[bucket];
    }
    return nullptr;
}

}  // namespace

// 64-byte aligned, so that no bucket straddles a cache line (8 bytes on 32-bit targets, 16 on 64-bit ones).
alignas(64) IndirectBucket g_indirect_table[kIndirectTableBuckets];

void set_dispatch(const DispatchEntry* entries, size_t count, const char* xbe_sha1) {
    // The index needs the table sorted, each address once (so its indices fit 32 bits), and the indirect-call table
    // room to keep half its buckets empty. Checked before anything changes, so a table that stops leaves the one
    // registered before it in place.
    for (size_t i = 1; i < count; ++i)
        if (entries[i].address <= entries[i - 1].address)
            stop(entries[i].address, "a dispatch table not sorted by address, each address once");
    if (count > kIndirectTableBuckets / 2)
        stop(entries[kIndirectTableBuckets / 2].address,
             "a dispatch table with more entries than half the indirect-call table's buckets");
    build_index(entries, count);
    build_indirect_table(entries, count);
    g_xbe_sha1 = xbe_sha1;
}

const DispatchEntry* dispatch_entries(size_t* count) {
    *count = g_index.count;
    return g_index.entries;
}

const char* translation_xbe_sha1() {
    return g_xbe_sha1;
}

size_t dispatch_index_bytes() {
    return g_index.first_entry.size() * sizeof(uint32_t);
}

namespace {

// The entry at `address`, through the page index: nothing outside the table's first and last addresses (checked before
// the index is read), else the scan of the entries in the address's page, which stops at the first at or past it.
// Like the translated code that calls it, it holds no object with a destructor (the reason is at atomic_begin in
// runtime.h).
const DispatchEntry* find_entry(uint32_t address) {
    if (g_index.count == 0 || address < g_index.first_address || address > g_index.last_address) return nullptr;
    const uint32_t page = (address - g_index.first_address) >> g_index.shift;
    const uint32_t* first_entry = g_index.first_entry.data();
    const DispatchEntry* entries = g_index.entries;
    for (uint32_t i = first_entry[page], end = first_entry[page + 1]; i < end; ++i) {
        if (entries[i].address >= address) return entries[i].address == address ? &entries[i] : nullptr;
    }
    return nullptr;
}

}  // namespace

Function find_function(uint32_t address) {
    const IndirectBucket* bucket = find_bucket(address);
    return bucket ? *bucket->function : nullptr;
}

bool set_override(uint32_t address, Function override) {
    const DispatchEntry* e = find_entry(address);
    if (!e || !e->slot) return false;
    *e->slot = override ? override : e->function;
    return true;
}

uint32_t original_ret_bytes(uint32_t address) {
    const DispatchEntry* e = find_entry(address);
    return e ? e->ret_bytes : kRetUnknown;
}

void call_guest(Cpu& c, uint32_t target, uint32_t ret) {
    if (!g_hooks || !g_hooks->call_guest) stop(target, "a call to x86 code with no hybrid host");
    g_hooks->call_guest(c, target, ret);
}

void tail_guest(Cpu& c, uint32_t target) {
    if (!g_hooks || !g_hooks->tail_guest) stop(target, "a jump to x86 code with no hybrid host");
    g_hooks->tail_guest(c, target);
}

void call_external(Cpu& c, uint32_t target) {
    if (!g_hooks || !g_hooks->call_external) stop(target, "a call to code that is not translated");
    g_hooks->call_external(c, target);
}

void call_indirect(Cpu& c, uint32_t target) {
    if (const IndirectBucket* bucket = find_bucket(target)) {
        (*bucket->function)(c);
        return;
    }
    call_external(c, target);
}

uint64_t read_timestamp() {
    if (!g_hooks || !g_hooks->timestamp) stop(0, "RDTSC with no clock");
    ++g_timestamp_reads;
    return g_hooks->timestamp();
}

uint64_t timestamp_reads() {
    return g_timestamp_reads;
}

void atomic_begin() {
    g_atomic.lock();
}

void atomic_end() {
    g_atomic.unlock();
}

// The 80-bit format: a 64-bit significand with an explicit integer bit, a 15-bit exponent biased by 16383, and the
// sign in the top bit of the last two bytes.
double load_f80(uint32_t address) {
    const uint64_t significand = load64(address);
    const uint16_t top = load16(address + 8);
    const int exponent = top & 0x7FFF;
    const double sign = (top & 0x8000) ? -1.0 : 1.0;
    if (exponent == 0 && significand == 0) return sign * 0.0;
    if (exponent == 0x7FFF) {
        return (significand << 1) == 0 ? sign * INFINITY : NAN;
    }
    return sign * std::ldexp(double(significand), exponent - 16383 - 63);
}

void store_f80(uint32_t address, double value) {
    uint64_t significand = 0;
    uint16_t top = std::signbit(value) ? 0x8000 : 0;
    if (std::isnan(value)) {
        significand = 0xC000000000000000ull;
        top |= 0x7FFF;
    } else if (std::isinf(value)) {
        significand = 0x8000000000000000ull;
        top |= 0x7FFF;
    } else if (value != 0.0) {
        int exponent = 0;
        const double fraction = std::frexp(std::fabs(value), &exponent);   // in [0.5, 1)
        significand = uint64_t(std::ldexp(fraction, 64));
        top |= uint16_t(exponent - 1 + 16383);
    }
    store64(address, significand);
    store16(address + 8, top);
}

uint16_t x87_examine(double v) {
    const uint16_t sign = std::signbit(v) ? 0x0200 : 0;
    if (std::isnan(v)) return uint16_t(0x0100 | sign);            // NaN: C0
    if (std::isinf(v)) return uint16_t(0x0500 | sign);            // infinity: C2 C0
    if (v == 0.0) return uint16_t(0x4000 | sign);                 // zero: C3
    if (std::fpclassify(v) == FP_SUBNORMAL) return uint16_t(0x4400 | sign);   // denormal: C3 C2
    return uint16_t(0x0400 | sign);                               // normal: C2
}

}  // namespace game::recomp
