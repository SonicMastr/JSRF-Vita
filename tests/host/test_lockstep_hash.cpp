// The per-frame state hash (spec M4b-D8; plan ruling R7) and its regions (amendment A4). The reference values come
// from an independent Python model of ruling R7 (it is in the plan's Task 7, Step 1).
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "lockstep/hasher/hasher.h"
#include "lockstep/regions.h"

using namespace host::lockstep;

namespace {

// A fake guest: the game_globals range and one 64 KB heap block, as host buffers.
struct FakeGuest {
    static constexpr uint32_t kHeapBase = 0x12000000;
    std::vector<uint8_t> globals = std::vector<uint8_t>(kGameGlobalsEnd - kGameGlobalsBegin);
    std::vector<uint8_t> heap = std::vector<uint8_t>(0x10000);
    uint8_t* at(uint32_t address, uint32_t size) {
        if (address >= kGameGlobalsBegin && address + size <= kGameGlobalsEnd) return &globals[address - kGameGlobalsBegin];
        if (address >= kHeapBase && address + size <= kHeapBase + heap.size()) return &heap[address - kHeapBase];
        return nullptr;
    }
    GuestBytes bytes() {
        return [this](uint32_t address, uint32_t size) -> const uint8_t* { return at(address, size); };
    }
    void put32(uint32_t address, uint32_t value) { std::memcpy(at(address, 4), &value, 4); }
};

}  // namespace

TEST_CASE("the hasher matches the reference model (plan ruling R7)") {
    CHECK(Hasher{}.finish() == 0x9ca066f1a4ab2eeaull);
    Hasher one;
    one.add_word(1);
    CHECK(one.finish() == 0x1251d38ba4675c68ull);
    uint8_t counting[16];
    for (int i = 0; i < 16; ++i) counting[i] = uint8_t(i);
    Hasher h;
    h.add_words(counting, 16);
    CHECK(h.finish() == 0xdc80c6cc184713f9ull);
    const uint8_t zeros[8] = {};
    Hasher z;
    z.add_words(zeros, 8);
    CHECK(z.finish() == 0x0b4088db6c88ae9eull);
}

TEST_CASE("zeroed ranges hash as zero bytes, wherever they fall in a word") {
    std::vector<uint8_t> data(64);
    for (size_t i = 0; i < data.size(); ++i) data[i] = uint8_t(0x11 + i);
    const ZeroedRange ranges[] = {{4, 12}, {20, 24}, {60, 64}};
    std::vector<uint8_t> copy = data;
    for (const ZeroedRange& r : ranges) std::fill(copy.begin() + ptrdiff_t(r.begin), copy.begin() + ptrdiff_t(r.end), uint8_t(0));
    Hasher zeroing;
    zeroing.add_words_zeroing(data.data(), data.size(), ranges, 3);
    Hasher plain;
    plain.add_words(copy.data(), copy.size());
    CHECK(zeroing.finish() == plain.finish());
    Hasher unmasked;
    unmasked.add_words(data.data(), data.size());
    CHECK(unmasked.finish() != zeroing.finish());
    data[5] = 0xEE;   // inside a zeroed range: no effect
    Hasher again;
    again.add_words_zeroing(data.data(), data.size(), ranges, 3);
    CHECK(again.finish() == zeroing.finish());
}

TEST_CASE("a size that is not a multiple of 8 ends in a zero-padded word (the widened game_globals is 0x92914 bytes)") {
    std::vector<uint8_t> twelve(12, 0x5A);
    std::vector<uint8_t> sixteen = twelve;
    sixteen.resize(16, 0);
    Hasher a;
    a.add_words(twelve.data(), twelve.size());
    Hasher b;
    b.add_words(sixteen.data(), sixteen.size());
    CHECK(a.finish() == b.finish());
    const ZeroedRange last[] = {{8, 12}};
    Hasher c;
    c.add_words_zeroing(twelve.data(), twelve.size(), last, 1);
    std::vector<uint8_t> cleared = sixteen;
    std::fill(cleared.begin() + 8, cleared.end(), uint8_t(0));
    Hasher d;
    d.add_words(cleared.data(), cleared.size());
    CHECK(c.finish() == d.finish());
}

TEST_CASE("a region hashes each run's address and size, then its bytes (plan ruling R7)") {
    std::vector<uint8_t> buffer(16);
    for (int i = 0; i < 16; ++i) buffer[size_t(i)] = uint8_t(i);
    std::vector<uint8_t> ones(8, 0xFF);
    const GuestBytes memory = [&](uint32_t address, uint32_t) -> const uint8_t* {
        if (address == 0x10000000) return buffer.data();
        if (address == 0x10010000) return ones.data();
        return nullptr;
    };
    Region r{"test", {{0x10000000, 16}}, {}};
    CHECK(hash_region(r, memory) == 0x9fe39f547736aadcull);
    r.zeroed = {{0x10000004, 0x10000008}};
    CHECK(hash_region(r, memory) == 0x2a724d7d10cce951ull);
    r.zeroed.clear();
    r.runs.push_back({0x10010000, 8});
    CHECK(hash_region(r, memory) == 0xed64ce9551a23b41ull);
    CHECK(hash_region(Region{"empty", {}, {}}, memory) == 0x9ca066f1a4ab2eeaull);   // ruling R9: no game object yet
}

TEST_CASE("the frame regions follow spec M4b-D8 and amendment A4") {
    FakeGuest g;
    const std::vector<xkrnl::MemoryRun> heap = {{FakeGuest::kHeapBase, 0x10000}};
    std::vector<Region> regions = frame_regions(g.bytes(), heap);
    REQUIRE(regions.size() == 3);
    CHECK(regions[0].name == "game_globals");
    REQUIRE(regions[0].runs.size() == 1);
    CHECK(regions[0].runs[0].address == 0x001EB760);
    CHECK(regions[0].runs[0].size == 0x70000);
    REQUIRE(regions[0].zeroed.size() == 1);
    CHECK(regions[0].zeroed[0].begin == 0x00251D40);
    CHECK(regions[0].zeroed[0].end == 0x00251D44);
    CHECK(regions[1].name == "game_object");
    CHECK(regions[1].runs.empty());   // *(0x22FCE0) is still 0 (ruling R9)
    CHECK(game_tick(g.bytes()) == 0);
    CHECK(regions[2].name == "heap");
    REQUIRE(regions[2].runs.size() == 1);
    CHECK(regions[2].runs[0].address == FakeGuest::kHeapBase);

    const uint32_t game = FakeGuest::kHeapBase + 0x100;
    g.put32(kGameObjectPointer, game);
    g.put32(game + kGameTickOffset, 77);
    regions = frame_regions(g.bytes(), heap);
    REQUIRE(regions[1].runs.size() == 1);
    CHECK(regions[1].runs[0].address == game);
    CHECK(regions[1].runs[0].size == 0x8840);
    REQUIRE(regions[1].zeroed.size() == 2);
    CHECK(regions[1].zeroed[0].begin == game + 0x7C);
    CHECK(regions[1].zeroed[0].end == game + 0x88);
    CHECK(regions[1].zeroed[1].begin == game + 0x87B8);
    CHECK(regions[1].zeroed[1].end == game + 0x87C8);
    CHECK(game_tick(g.bytes()) == 77);

    // An excluded dword changes nothing; any other dword changes the hash.
    const uint64_t before = hash_region(regions[0], g.bytes());
    g.put32(kDebugObjectCount, 123);
    CHECK(hash_region(regions[0], g.bytes()) == before);
    g.put32(0x0022E58C, 0x12345678);   // RNG1's seed (survey §4.1)
    CHECK(hash_region(regions[0], g.bytes()) != before);
    const uint64_t game_before = hash_region(regions[1], g.bytes());
    const uint64_t heap_before = hash_region(regions[2], g.bytes());
    REQUIRE(regions[2].zeroed.size() == 2);   // the game object's exclusions apply to the heap too (pre-flight P3)
    g.put32(game + 0x80, 60);           // Tps: profiling
    g.put32(game + 0x87C0, 999);        // Draw: profiling
    CHECK(hash_region(regions[1], g.bytes()) == game_before);
    CHECK(hash_region(regions[2], g.bytes()) == heap_before);
    const std::vector<uint8_t> heap_dump = run_bytes(regions[2], regions[2].runs[0], g.bytes());
    uint32_t heap_tps = 1;
    std::memcpy(&heap_tps, &heap_dump[0x100 + 0x80], 4);   // the game object starts 0x100 into the heap block
    CHECK(heap_tps == 0);
    g.put32(game + 0x94, 1);            // the pacing mode: game state
    CHECK(hash_region(regions[1], g.bytes()) != game_before);
    // run_bytes is what the dump writes: the zeroed ranges come out as zeros.
    const std::vector<uint8_t> dumped = run_bytes(regions[1], regions[1].runs[0], g.bytes());
    REQUIRE(dumped.size() == 0x8840);
    uint32_t tps = 1;
    std::memcpy(&tps, &dumped[0x80], 4);
    CHECK(tps == 0);
    uint32_t mode = 0;
    std::memcpy(&mode, &dumped[0x94], 4);
    CHECK(mode == 1);
}

// ---- Stack-pointer normalisation (spec M4b-D12) ----
//
// Guest thread stacks come from the OS and sit at a different address on every run (M4b-R2). A value in the window
// 0x08000000-0x10000000 that lies at most 0x8000 below a 64 KB boundary (every stack top is one: the OS reserves
// whole 64 KB blocks) is replaced by 0xC0000000 | its distance below that boundary. The rule does not look at where
// this run's stacks are: game data that merely looks like such a pointer (a value read from a file) must hash the same
// in every run, whether or not a stack happens to sit there in this one.

namespace {

std::vector<uint8_t> words_to_bytes(const std::vector<uint32_t>& words) {
    std::vector<uint8_t> bytes(words.size() * 4);
    std::memcpy(bytes.data(), words.data(), bytes.size());
    return bytes;
}

}  // namespace

TEST_CASE("a stack pointer becomes its distance below the 64 KB boundary above it; other values stay") {
    CHECK(normalize_stack_pointer(0x0B0FFFFC) == 0xC0000004);   // 4 below the top 0x0B100000
    CHECK(normalize_stack_pointer(0x0A3FFFC0) == 0xC0000040);   // another layout, the same depth: the same result
    CHECK(normalize_stack_pointer(0x0B0F8000) == 0xC0008000);   // the deepest distance that counts (kStackBand)
    CHECK(normalize_stack_pointer(0x0B100000) == 0xC0000000);   // the top itself (a past-the-end pointer)
    CHECK(normalize_stack_pointer(0x0B0F7FFC) == 0x0B0F7FFC);   // deeper than the band: left alone
    CHECK(normalize_stack_pointer(0x0B0F0000) == 0xC0000000);   // every 64 KB boundary is the top of some stack-to-be
    CHECK(normalize_stack_pointer(0x0B0E0004) == 0x0B0E0004);
    // Outside the window, whatever the low bits.
    CHECK(normalize_stack_pointer(0x07FFFFFC) == 0x07FFFFFC);
    CHECK(normalize_stack_pointer(0x08000000) == 0xC0000000);       // the window starts at 0x08000000 (inclusive)
    CHECK(normalize_stack_pointer(0x10000000 - 4) == 0xC0000004);   // the last dword inside the window
    CHECK(normalize_stack_pointer(0x10000000) == 0x10000000);       // the window ends at the arena, 0x10000000 (exclusive)
    CHECK(normalize_stack_pointer(0x1000FFFC) == 0x1000FFFC);
    CHECK(normalize_stack_pointer(0) == 0);
    CHECK(normalize_stack_pointer(0x12160CCC) == 0x12160CCC);
    CHECK(normalize_stack_pointer(0xFFFFFFFF) == 0xFFFFFFFF);
}

TEST_CASE("normalize_stack_pointers rewrites aligned dwords of a buffer and leaves a trailing partial dword alone") {
    std::vector<uint8_t> bytes = words_to_bytes({0x0B0FFFF8, 0x0AFF8000, 0x00001234, 0x0A3FFF00});
    bytes.push_back(0xFD);   // a 17th byte: no dword
    normalize_stack_pointers(bytes.data(), bytes.size());
    std::vector<uint8_t> expected = words_to_bytes({0xC0000008, 0xC0008000, 0x00001234, 0xC0000100});
    expected.push_back(0xFD);
    CHECK(bytes == expected);
}

TEST_CASE("run_bytes normalises stack pointers and keeps excluded bytes zero") {
    // dword 0: a stack pointer; 1: too deep; 2: outside the window; 3: a stack pointer in another 64 KB block;
    // 4: a stack pointer inside an excluded range, which must come out as 0; 5: a plain value.
    std::vector<uint8_t> buffer = words_to_bytes({0x0B0FFFF8, 0x0B0F7000, 0x10100000 - 4, 0x0A23FFF0, 0x0B0FFF00, 0x00001234});
    const GuestBytes memory = [&](uint32_t address, uint32_t) -> const uint8_t* {
        return address == 0x12000000 ? buffer.data() : nullptr;
    };
    Region region{"heap", {{0x12000000, 24}}, {{0x12000010, 0x12000014}}, true};
    CHECK(run_bytes(region, region.runs[0], memory) ==
          words_to_bytes({0xC0000008, 0x0B0F7000, 0x10100000 - 4, 0xC0000010, 0, 0x00001234}));
    // The memory itself is untouched.
    uint32_t first = 0;
    std::memcpy(&first, buffer.data(), 4);
    CHECK(first == 0x0B0FFFF8);
    // A region that does not ask for it is not normalised.
    Region plain{"heap", {{0x12000000, 24}}, {}, false};
    CHECK(run_bytes(plain, plain.runs[0], memory) == buffer);
}

TEST_CASE("two runs whose stacks sit at different addresses hash equal; a real difference still shows") {
    // The same game state in two runs: pointers at the same depths below the tops of stacks that the OS put at
    // different addresses (tops are 64 KB multiples).
    const auto build = [](uint32_t top_of_stack_a, uint32_t top_of_stack_b, uint32_t plain) {
        return words_to_bytes({top_of_stack_a - 0x40, top_of_stack_b - 0x1000, plain, top_of_stack_a - 4, 0});
    };
    std::vector<uint8_t> run_a = build(0x0B100000, 0x0B240000, 0x55);
    std::vector<uint8_t> run_b = build(0x0A600000, 0x0BF40000, 0x55);
    CHECK(run_a != run_b);   // the raw bytes differ
    const auto hash_of = [](std::vector<uint8_t>& bytes, bool normalize) {
        const GuestBytes memory = [&bytes](uint32_t address, uint32_t) -> const uint8_t* {
            return address == 0x12000000 ? bytes.data() : nullptr;
        };
        Region region{"heap", {{0x12000000, uint32_t(bytes.size())}}, {}, normalize};
        return hash_region(region, memory);
    };
    const uint64_t hash_a = hash_of(run_a, true);
    CHECK(hash_a == hash_of(run_b, true));
    CHECK(hash_of(run_a, false) != hash_of(run_b, false));   // without it they differ: the normalisation does the work
    // A non-stack difference changes the hash ...
    std::vector<uint8_t> run_c = build(0x0A600000, 0x0BF40000, 0x56);
    CHECK(hash_of(run_c, true) != hash_a);
    // ... and so does a different depth.
    std::vector<uint8_t> run_d = build(0x0A600000, 0x0BF40000, 0x55);
    const uint32_t shifted = 0x0A600000 - 0x44;
    std::memcpy(run_d.data(), &shifted, 4);
    CHECK(hash_of(run_d, true) != hash_a);
    // A constant that looks like a stack pointer (data read from a file) hashes the same in both runs, wherever
    // their stacks are.
    std::vector<uint8_t> file_a = words_to_bytes({0x0B21FBB0, 1});
    std::vector<uint8_t> file_b = words_to_bytes({0x0B21FBB0, 1});
    CHECK(hash_of(file_a, true) == hash_of(file_b, true));
    // The hash of a normalised region equals the hash of the bytes the dump writes (one normalisation for both).
    Region region{"heap", {{0x12000000, uint32_t(run_a.size())}}, {}, true};
    const GuestBytes memory = [&run_a](uint32_t address, uint32_t) -> const uint8_t* {
        return address == 0x12000000 ? run_a.data() : nullptr;
    };
    const std::vector<uint8_t> dumped = run_bytes(region, region.runs[0], memory);
    const GuestBytes dumped_memory = [&dumped](uint32_t address, uint32_t) -> const uint8_t* {
        return address == 0x12000000 ? dumped.data() : nullptr;
    };
    Region plain{"heap", {{0x12000000, uint32_t(run_a.size())}}, {}, false};
    CHECK(hash_region(plain, dumped_memory) == hash_a);
}

TEST_CASE("frame_regions normalises stack pointers in every region") {
    FakeGuest g;
    const std::vector<Region> regions = frame_regions(g.bytes(), {{FakeGuest::kHeapBase, 0x10000}});
    REQUIRE(regions.size() == 3);
    for (const Region& r : regions) CHECK(r.normalize_stack_pointers);
}
