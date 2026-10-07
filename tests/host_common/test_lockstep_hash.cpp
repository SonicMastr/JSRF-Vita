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
    CHECK(regions[0].runs[0].size == 0x92914);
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
