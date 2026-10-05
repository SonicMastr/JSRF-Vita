#include "lockstep/regions.h"

#include <algorithm>
#include <cstring>

#include "lockstep/hasher/hasher.h"

namespace host::lockstep {
namespace {

// The region's zeroed ranges that fall inside `run`, as byte offsets from its start.
std::vector<ZeroedRange> zeroed_in(const Region& region, const GuestRun& run) {
    std::vector<ZeroedRange> out;
    const uint64_t run_end = uint64_t(run.address) + run.size;
    for (const GuestRange& z : region.zeroed) {
        const uint64_t begin = std::max<uint64_t>(z.begin, run.address);
        const uint64_t end = std::min<uint64_t>(z.end, run_end);
        if (begin < end) out.push_back({size_t(begin - run.address), size_t(end - run.address)});
    }
    return out;
}

// Copies the run's bytes into `out` with the stack pointers normalised (spec M4b-D12); the zeroed ranges are not applied
// here. The hash and the dump both start from this, so they see the same bytes. Unreadable memory comes out as zeros.
void copy_normalized(const Region& region, const GuestRun& run, const GuestBytes& memory, std::vector<uint8_t>& out) {
    out.assign(run.size, 0);
    if (const uint8_t* bytes = memory(run.address, run.size)) std::memcpy(out.data(), bytes, run.size);
    if (region.normalize_stack_pointers) normalize_stack_pointers(out.data(), out.size());
}

}  // namespace

uint32_t normalize_stack_pointer(uint32_t dword) {
    if (dword - kStackWindowLow >= kStackWindowHigh - kStackWindowLow) return dword;
    const uint32_t depth = (0x10000u - (dword & 0xFFFFu)) & 0xFFFFu;   // distance below the next 64 KB boundary
    return depth <= kStackBand ? (0xC0000000u | depth) : dword;
}

void normalize_stack_pointers(uint8_t* bytes, size_t size) {
    for (size_t offset = 0; offset + 4 <= size; offset += 4) {
        uint32_t dword;
        std::memcpy(&dword, bytes + offset, 4);
        const uint32_t normalized = normalize_stack_pointer(dword);
        if (normalized != dword) std::memcpy(bytes + offset, &normalized, 4);
    }
}

uint32_t read_guest_dword(const GuestBytes& memory, uint32_t address) {
    uint32_t value = 0;
    if (const uint8_t* p = memory(address, 4)) std::memcpy(&value, p, 4);
    return value;
}

std::vector<Region> frame_regions(const GuestBytes& memory, const std::vector<xkrnl::MemoryRun>& heap) {
    std::vector<Region> regions(3);
    for (Region& region : regions) region.normalize_stack_pointers = true;
    regions[0].name = "game_globals";
    regions[0].runs = {{kGameGlobalsBegin, kGameGlobalsEnd - kGameGlobalsBegin}};
    regions[0].zeroed = {{kDebugObjectCount, kDebugObjectCount + 4}};
    regions[1].name = "game_object";
    if (const uint32_t game = read_guest_dword(memory, kGameObjectPointer)) {
        regions[1].runs = {{game, kGameObjectSize}};
        // Fps, Tps, Tpf (+0x7C, +0x80, +0x84) and Exec, Draw (two 64-bit counts at +0x87B8, +0x87C0): survey §9.4.
        regions[1].zeroed = {{game + 0x7C, game + 0x88}, {game + 0x87B8, game + 0x87C8}};
    }
    regions[2].name = "heap";
    for (const xkrnl::MemoryRun& r : heap) regions[2].runs.push_back({r.base, r.size});
    // Pre-flight P3: the game object lives in the heap, so its profiling words are excluded there too (hash_region and
    // run_bytes apply a range only to the runs that cover it).
    regions[2].zeroed = regions[1].zeroed;
    return regions;
}

uint64_t hash_region(const Region& region, const GuestBytes& memory) {
    Hasher h;
    std::vector<uint8_t> normalized;   // reused for every run; only filled when the region normalises stack pointers
    for (const GuestRun& run : region.runs) {
        h.add_word(run.address);
        h.add_word(run.size);
        const uint8_t* bytes = memory(run.address, run.size);
        if (!bytes) continue;   // unreadable (never in jsrf.exe): only its address and size count
        if (region.normalize_stack_pointers) {
            copy_normalized(region, run, memory, normalized);   // the bytes run_bytes starts from, before the zeroing
            bytes = normalized.data();
        }
        const std::vector<ZeroedRange> zeroed = zeroed_in(region, run);
        h.add_words_zeroing(bytes, run.size, zeroed.data(), zeroed.size());
    }
    return h.finish();
}

std::vector<uint8_t> run_bytes(const Region& region, const GuestRun& run, const GuestBytes& memory) {
    std::vector<uint8_t> out;
    copy_normalized(region, run, memory, out);
    for (const ZeroedRange& z : zeroed_in(region, run)) {
        std::fill(out.begin() + ptrdiff_t(z.begin), out.begin() + ptrdiff_t(z.end), uint8_t(0));
    }
    return out;
}

uint32_t game_tick(const GuestBytes& memory) {
    const uint32_t game = read_guest_dword(memory, kGameObjectPointer);
    return game ? read_guest_dword(memory, game + kGameTickOffset) : 0;
}

}  // namespace host::lockstep
