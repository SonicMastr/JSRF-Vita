// A host-only microbenchmark of how the recompiled code finds and calls an indirect call's target
// (game/recomp/runtime.h), not a test. It compares the three lookups the runtime has used: the binary search over the
// whole table (before M16), the page index (M16 survey item 5, until M18 T5.3) and the indirect-call table (spec
// M18-D7, Task T5.3), and times a whole call with each of the last two: the page index's lookup and a call from one
// shared function, as call_indirect made it, against call_indirect_at_site's check of the home bucket and its call at
// the site.
//
// The table comes from the translation of the user's own XBE, which is never committed (AGENTS rule 3): pass the
// recomp_dispatch.cpp a build with -Xbe wrote (build/<preset>/recomp/recomp_dispatch.cpp). Only its addresses and flags
// are read. A file of call weights may follow: one `<target, hex> <calls>` per line, such as the indirect calls a
// counting build saw in one window (also game-derived: keep it outside the repository). Without one the weighted runs
// are skipped. Build with `cmake --build build/<preset> --target dispatch_bench`; it is not part of the default build.
//
//   dispatch_bench <recomp_dispatch.cpp> [calls] [weights]
#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "game/recomp/runtime.h"

namespace rc = game::recomp;

namespace {

// Every entry's translation in the bench: counts its calls, so no call can be left out.
void translated(rc::Cpu& c) {
    ++c.eax;
}

// One entry of the generated kDispatch[]: "    {0x00011000u, f_00011000, 3u, &f_00011000_slot, 0u, 107u},": the
// address, then the flags after the function's name.
bool parse_entry(const std::string& line, uint32_t* address, uint32_t* flags) {
    const size_t open = line.find("{0x");
    if (open == std::string::npos) return false;
    const size_t name_end = line.find(',', open);
    if (name_end == std::string::npos) return false;
    const size_t flags_start = line.find(',', name_end + 1);
    if (flags_start == std::string::npos) return false;
    *address = uint32_t(std::strtoul(line.c_str() + open + 1, nullptr, 16));
    *flags = uint32_t(std::strtoul(line.c_str() + flags_start + 1, nullptr, 10));
    return true;
}

// The lookup call_indirect made before the page index: std::lower_bound over the whole sorted table, on pointers as
// it was (vector iterators would add MSVC's debug checks to the timing).
const rc::DispatchEntry* binary_search(const std::vector<rc::DispatchEntry>& table, uint32_t address) {
    const rc::DispatchEntry* begin = table.data();
    const rc::DispatchEntry* end = begin + table.size();
    const rc::DispatchEntry* it =
        std::lower_bound(begin, end, address, [](const rc::DispatchEntry& e, uint32_t a) { return e.address < a; });
    return it != end && it->address == address ? it : nullptr;
}

// The page index call_indirect searched from M16 until M18 T5.3 (game/src/recomp/runtime.cpp keeps it for
// set_override and original_ret_bytes): the table's span in 256-byte pages counted from the first entry, each page's
// first entry, and a scan of the entries in the address's page. The game's span needs no wider pages.
struct PageIndex {
    const rc::DispatchEntry* entries = nullptr;
    uint32_t first = 0, last = 0;
    std::vector<uint32_t> first_entry;

    explicit PageIndex(const std::vector<rc::DispatchEntry>& table)
        : entries(table.data()), first(table.front().address), last(table.back().address) {
        const size_t pages = size_t((last - first) >> 8) + 1;
        first_entry.resize(pages + 1);
        size_t entry = 0;
        for (size_t page = 0; page <= pages; ++page) {
            const uint64_t page_start = uint64_t(first) + (uint64_t(page) << 8);
            while (entry < table.size() && table[entry].address < page_start) ++entry;
            first_entry[page] = uint32_t(entry);
        }
    }
    const rc::DispatchEntry* find(uint32_t address) const {
        if (address < first || address > last) return nullptr;
        const uint32_t page = (address - first) >> 8;
        for (uint32_t i = first_entry[page], end = first_entry[page + 1]; i < end; ++i)
            if (entries[i].address >= address) return entries[i].address == address ? &entries[i] : nullptr;
        return nullptr;
    }
};
const PageIndex* g_page_index = nullptr;

// call_indirect as it was until T5.3: out of line, so every site's call of its target is this one call.
#if defined(_MSC_VER)
__declspec(noinline)
#else
__attribute__((noinline))
#endif
void page_index_call(rc::Cpu& c, uint32_t target) {
    if (const rc::DispatchEntry* e = g_page_index->find(target)) {
        (e->slot ? *e->slot : e->function)(c);
        return;
    }
    rc::call_external(c, target);
}

// A target with no entry; the timed sequences have none, so a call here shows in the counts.
void external(rc::Cpu& c, uint32_t) {
    c.eax += 1000000;
}

// A fixed sequence of pseudo-random numbers (xorshift32), so every run looks up the same addresses.
uint32_t next_random(uint32_t* state) {
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

double seconds_since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// 65,536 targets drawn from `weights` (address, calls) in proportion to the calls.
std::vector<uint32_t> weighted_sequence(const std::vector<std::pair<uint32_t, uint64_t>>& weights) {
    uint64_t total = 0;
    for (const auto& w : weights) total += w.second;
    std::vector<uint32_t> sequence(1u << 16);
    uint32_t state = 0x6A09E667u;
    for (uint32_t& t : sequence) {
        uint64_t pick = ((uint64_t(next_random(&state)) << 32) | next_random(&state)) % total;
        for (const auto& w : weights) {
            if (pick < w.second) {
                t = w.first;
                break;
            }
            pick -= w.second;
        }
    }
    return sequence;
}

// Times `calls` calls of the targets in `sequence` (repeated) through the page index's shared call and through
// call_indirect_at_site, and prints both per call.
void time_calls(const char* name, const std::vector<uint32_t>& sequence, size_t calls) {
    const size_t mask = sequence.size() - 1;
    const uint32_t* targets = sequence.data();
    for (int round = 0; round < 3; ++round) {
        rc::Cpu c;
        auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < calls; ++i) page_index_call(c, targets[i & mask]);
        const double old_seconds = seconds_since(start);
        const uint32_t old_count = c.eax;

        c.eax = 0;
        start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < calls; ++i) rc::call_indirect_at_site(c, targets[i & mask]);
        const double new_seconds = seconds_since(start);
        if (c.eax != old_count || old_count != uint32_t(calls))
            std::printf("  (the runs made %u and %u calls of %zu)\n", unsigned(old_count), unsigned(c.eax), calls);
        std::printf("%s, round %d: page index and shared call %.2f ns/call, indirect-call table at the site %.2f "
                    "ns/call (%.2fx)\n",
                    name, round, old_seconds * 1e9 / double(calls), new_seconds * 1e9 / double(calls),
                    old_seconds / new_seconds);
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: dispatch_bench <recomp_dispatch.cpp> [calls] [weights]\n");
        return 2;
    }
    const size_t calls = argc > 2 ? size_t(std::strtoull(argv[2], nullptr, 10)) : size_t(20000000);

    std::ifstream file(argv[1]);
    std::vector<rc::DispatchEntry> table;
    std::vector<rc::Function> slots;
    std::string line;
    while (std::getline(file, line)) {
        uint32_t address = 0, flags = 0;
        if (parse_entry(line, &address, &flags)) table.push_back({address, &translated, flags, nullptr, 0});
    }
    if (table.empty()) {
        std::fprintf(stderr, "no dispatch entries in %s\n", argv[1]);
        return 2;
    }
    slots.assign(table.size(), &translated);
    for (size_t i = 0; i < table.size(); ++i) table[i].slot = &slots[i];
    rc::set_dispatch(table.data(), table.size(), "dispatch bench");
    const PageIndex page_index(table);
    g_page_index = &page_index;
    rc::Hooks hooks{};
    hooks.call_external = &external;
    rc::set_hooks(&hooks);

    std::vector<std::pair<uint32_t, uint64_t>> weights;
    if (argc > 3) {
        std::ifstream weight_file(argv[3]);
        while (std::getline(weight_file, line)) {
            char* end = nullptr;
            const uint32_t address = uint32_t(std::strtoul(line.c_str(), &end, 16));
            const uint64_t count = std::strtoull(end, nullptr, 10);
            if (count && rc::find_function(address)) weights.push_back({address, count});
        }
    }

    // The targets an indirect call reaches are function starts (virtual methods, callbacks); a few misses are mixed in
    // for the lookups (one in 16), which call_indirect hands to call_external.
    std::vector<uint32_t> starts;
    for (const rc::DispatchEntry& e : table)
        if (e.flags & rc::kEntryFunctionStart) starts.push_back(e.address);
    std::vector<uint32_t> targets(1u << 16);
    std::vector<uint32_t> start_targets(1u << 16);
    uint32_t state = 0x2545F491u;
    for (size_t i = 0; i < targets.size(); ++i) {
        start_targets[i] = targets[i] = starts[next_random(&state) % starts.size()];
        if ((next_random(&state) & 15) == 0) targets[i] += 1;
    }

    // The longest scan the page index leaves: the most entries in one 256-byte page counted from the first entry.
    size_t longest = 0, run = 0;
    for (size_t i = 0; i < table.size(); ++i) {
        const bool same_page = i > 0 && ((table[i].address - table[0].address) >> 8) ==
                                            ((table[i - 1].address - table[0].address) >> 8);
        run = same_page ? run + 1 : 1;
        longest = std::max(longest, run);
    }
    std::printf("entries %zu (%zu function starts), span 0x%08" PRIX32 "-0x%08" PRIX32 ", index %zu bytes, "
                "longest page %zu entries\n",
                table.size(), starts.size(), table.front().address, table.back().address, rc::dispatch_index_bytes(),
                longest);

    // The indirect-call table: how many entries lie in their home bucket, and the longest search for one.
    size_t at_home = 0, longest_search = 0;
    for (const rc::DispatchEntry& e : table) {
        size_t probes = 1;
        for (uint32_t b = rc::indirect_home(e.address); rc::g_indirect_table[b].address != e.address;
             b = (b + 1) & (rc::kIndirectTableBuckets - 1))
            ++probes;
        at_home += probes == 1;
        longest_search = std::max(longest_search, probes);
    }
    std::printf("indirect-call table: %u buckets of %zu bytes, %.1f%% of the entries in their home bucket, longest "
                "search %zu buckets\n",
                unsigned(rc::kIndirectTableBuckets), sizeof(rc::IndirectBucket),
                100.0 * double(at_home) / double(table.size()), longest_search);
    if (!weights.empty()) {
        uint64_t total = 0, home = 0;
        for (const auto& w : weights) {
            total += w.second;
            if (rc::g_indirect_table[rc::indirect_home(w.first)].address == w.first) home += w.second;
        }
        std::printf("weights: %zu targets, %.1f%% of their calls find the target in its home bucket\n", weights.size(),
                    100.0 * double(home) / double(total));
    }

    // Every lookup must agree on every target before they are timed.
    for (uint32_t t : targets) {
        const rc::DispatchEntry* e = binary_search(table, t);
        const rc::Function expected = e ? *e->slot : nullptr;
        const rc::DispatchEntry* p = page_index.find(t);
        if ((p ? *p->slot : nullptr) != expected || rc::find_function(t) != expected) {
            std::fprintf(stderr, "the lookups disagree at 0x%08" PRIX32 "\n", t);
            return 1;
        }
    }

    uintptr_t sink = 0;   // what the lookups found, printed so the compiler keeps them
    const uint32_t* sequence = targets.data();
    const size_t mask = targets.size() - 1;
    for (int round = 0; round < 3; ++round) {
        auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < calls; ++i) {
            const rc::DispatchEntry* e = binary_search(table, sequence[i & mask]);
            sink += e ? reinterpret_cast<uintptr_t>(*e->slot) : 1;
        }
        const double binary_seconds = seconds_since(start);

        start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < calls; ++i) {
            const rc::DispatchEntry* e = page_index.find(sequence[i & mask]);
            sink += e ? reinterpret_cast<uintptr_t>(*e->slot) : 1;
        }
        const double page_seconds = seconds_since(start);

        start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < calls; ++i) sink += reinterpret_cast<uintptr_t>(rc::find_function(sequence[i & mask]));
        const double table_seconds = seconds_since(start);

        std::printf("lookups, round %d: binary search %.2f ns, page index %.2f ns, indirect-call table %.2f ns "
                    "(%.1fx the page index)\n",
                    round, binary_seconds * 1e9 / double(calls), page_seconds * 1e9 / double(calls),
                    table_seconds * 1e9 / double(calls), page_seconds / table_seconds);
    }

    // Whole calls. Random function starts are the worst case (each call another target, most of them out of the
    // caches); one target over and over is a site that always calls the same method; the weights are a window's mix.
    // A desktop processor predicts the shared call's target from the history of earlier branches, which the Cortex-A9
    // does not (it predicts an indirect branch from that branch's last target), so the shared call costs the A9 more
    // than these runs show.
    time_calls("random function starts", start_targets, calls);
    time_calls("one target", std::vector<uint32_t>(1u << 16, starts[starts.size() / 2]), calls);
    if (!weights.empty()) time_calls("the weights' mix", weighted_sequence(weights), calls);

    std::printf("(sink %zx)\n", size_t(sink));
    rc::set_hooks(nullptr);
    rc::set_dispatch(nullptr, 0, "");
    return 0;
}
