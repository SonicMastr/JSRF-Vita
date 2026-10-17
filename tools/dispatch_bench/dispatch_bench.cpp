// A host-only microbenchmark of the recompiled code's dispatch lookup (game/recomp/runtime.h find_function), not a
// test: it compares the binary search over the whole table that call_indirect used to make with the page index
// set_dispatch builds now (M16 survey item 5), over the real table's addresses.
//
// The table comes from the translation of the user's own XBE, which is never committed (AGENTS rule 3): pass the
// recomp_dispatch.cpp a build with -Xbe wrote (build/<preset>/recomp/recomp_dispatch.cpp). Only its addresses and flags
// are read. Build with `cmake --build build/<preset> --target dispatch_bench`; it is not part of the default build.
//
//   dispatch_bench <recomp_dispatch.cpp> [lookups]
#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "game/recomp/runtime.h"

namespace rc = game::recomp;

namespace {

void translated(rc::Cpu&) {}

// One entry of the generated kDispatch[]: "    {0x00011000u, f_00011000, 3u, &f_00011000_slot, 0u},": the address,
// then the flags after the function's name.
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

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: dispatch_bench <recomp_dispatch.cpp> [lookups]\n");
        return 2;
    }
    const size_t lookups = argc > 2 ? size_t(std::strtoull(argv[2], nullptr, 10)) : size_t(20000000);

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

    // The targets an indirect call reaches are function starts (virtual methods, callbacks); a few misses are mixed in
    // (one lookup in 16), which call_indirect hands to call_external.
    std::vector<uint32_t> starts;
    for (const rc::DispatchEntry& e : table)
        if (e.flags & rc::kEntryFunctionStart) starts.push_back(e.address);
    std::vector<uint32_t> targets(1u << 16);
    uint32_t state = 0x2545F491u;
    for (uint32_t& t : targets) {
        t = starts[next_random(&state) % starts.size()];
        if ((next_random(&state) & 15) == 0) t += 1;
    }

    // The longest scan the index leaves: the most entries in one 256-byte page counted from the first entry.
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

    // Both lookups must agree on every target before they are timed.
    for (uint32_t t : targets) {
        const rc::DispatchEntry* e = binary_search(table, t);
        if ((e ? *e->slot : nullptr) != rc::find_function(t)) {
            std::fprintf(stderr, "the lookups disagree at 0x%08" PRIX32 "\n", t);
            return 1;
        }
    }

    uintptr_t sink = 0;   // what the lookups found, printed so the compiler keeps them
    const uint32_t* sequence = targets.data();
    const size_t mask = targets.size() - 1;
    for (int round = 0; round < 3; ++round) {
        auto start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < lookups; ++i) {
            const rc::DispatchEntry* e = binary_search(table, sequence[i & mask]);
            sink += e ? reinterpret_cast<uintptr_t>(*e->slot) : 1;
        }
        const double old_seconds = seconds_since(start);

        start = std::chrono::steady_clock::now();
        for (size_t i = 0; i < lookups; ++i)
            sink += reinterpret_cast<uintptr_t>(rc::find_function(sequence[i & mask]));
        const double new_seconds = seconds_since(start);

        std::printf("round %d: binary search %.2f ns/lookup, page index %.2f ns/lookup (%.1fx)\n", round,
                    old_seconds * 1e9 / double(lookups), new_seconds * 1e9 / double(lookups),
                    old_seconds / new_seconds);
    }
    std::printf("(sink %zx)\n", size_t(sink));
    rc::set_dispatch(nullptr, 0, "");
    return 0;
}
