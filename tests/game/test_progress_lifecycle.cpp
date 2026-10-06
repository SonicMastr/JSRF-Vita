// The progress object's reset, its variants that keep part of the old state, its backup, and its destructor (spec
// M12 §3, game/src/progress/lifecycle.cpp).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "crt/malloc.h"
#include "heap_fixture.h"
#include "progress_fixture.h"
#include "xapi/heap.h"

namespace pg = game::progress;
using test_support::ProgressFixture;

namespace {

uint8_t* block(ProgressFixture& f) {
    return reinterpret_cast<uint8_t*>(f.self()) + pg::kSaveBlock;
}
void fill_block(ProgressFixture& f, uint8_t* bytes, uint32_t seed) {
    for (uint32_t i = 0; i < pg::kSaveBlockBytes; ++i) bytes[i] = uint8_t(i * seed + (i >> 8) + seed);
    (void)f;
}
std::vector<uint8_t> copy_of(const uint8_t* bytes, uint32_t size) {
    return std::vector<uint8_t>(bytes, bytes + size);
}
// Whether `got` equals `want` in [from, to) of the object (offsets into the object, which the block starts 4 into).
bool same_range(const uint8_t* object, const std::vector<uint8_t>& want_block, uint32_t from, uint32_t to) {
    return std::memcmp(object + from, want_block.data() + (from - pg::kSaveBlock), to - from) == 0;
}

// What every test's reset sees: the default records go to stage number 15 (the stage id 0 their zeroed tables give),
// and these start and open spots.
void reset_tables(ProgressFixture& f) {
    f.at<uint32_t>(pg::kStageNumbers) = 15;
    const uint32_t start[4] = {1, 40, 255, 0};   // the other 16 entries are 0 as well
    for (uint32_t i = 0; i < 4; ++i) f.at<uint32_t>(pg::kStartSpots + i * 4) = start[i];
    f.at<uint32_t>(pg::kOpenSpots + 0) = 7;
    f.at<uint32_t>(pg::kOpenSpots + 39 * 4) = 100;   // the last of the 40
}

void check_reset_spots(ProgressFixture& f) {
    const pg::Progress& p = f.progress();
    CHECK(p.spots_open[0] == (1u << 0 | 1u << 1 | 1u << 7));
    CHECK(p.spots_open[1] == 1u << 8);
    CHECK(p.spots_open[3] == 1u << 4);
    CHECK(p.spots_open[7] == 0x80000000u);
    for (const uint32_t* set : {p.spots_done, p.spots_done_recently}) {
        CHECK(set[0] == 3u);
        CHECK(set[1] == 1u << 8);
        CHECK(set[3] == 0u);
        CHECK(set[7] == 0x80000000u);
    }
}

void check_reset_records(ProgressFixture& f) {
    for (uint32_t s = 0; s < 15; ++s)
        for (uint32_t kind = 0; kind < 4; ++kind)
            for (uint32_t k = 0; k < 5; ++k) {
                const pg::RecordEntry& e = f.progress().records[s][kind][k];
                const uint32_t want = kind == 1 ? 5 - k : 198000 + 3600 * k;
                if (e.value != want || e.detail[0] != k || e.detail[1] != 0 || e.detail[2] != 0 || e.unused != 0)
                    FAIL("record ", s, " ", kind, " ", k);
            }
}

void make_process_heap(test_support::HeapFixture& f) {
    constexpr xmem::GuestAddr kParameters = 0x00230000;
    for (uint32_t i = 0; i < 0x30; i += 4) f.at<uint32_t>(kParameters + i) = 0;
    f.at<uint32_t>(kParameters) = 0x30;
    REQUIRE(game::xapi::create_heap(game::xapi::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters) != 0);
    f.at<uint32_t>(game::xapi::kProcessHeap) = 0x00600000;
}

}  // namespace

TEST_CASE("progress: reset clears the save block and flag set 0, then sets the defaults") {
    ProgressFixture f;
    reset_tables(f);
    std::memset(f.self(), 0xAB, sizeof(pg::Progress));
    pg::reset(f.self());
    const pg::Progress& p = f.progress();
    CHECK(p.vtable == 0xABABABABu);   // not the constructor: it leaves the vtable
    CHECK(p.counter == 0u);
    CHECK(p.value_08 == 0u);
    CHECK(p.value_0c == 0u);
    CHECK(p.frame_count == 0u);
    CHECK(p.status_bits == 0x46u);
    for (const auto& set : p.flag_sets)
        for (uint32_t word : set) CHECK(word == 0u);
    for (uint32_t word : p.flag_set_0) CHECK(word == 0u);
    check_reset_spots(f);
    for (uint32_t word : p.stage_bits) CHECK(word == 0u);
    for (const auto& stage : p.stage_slots)
        for (const auto& slot : stage) {
            if (slot[0] != 0xFFFFFFFFu || slot[1] != 0xFFFFFFFFu) FAIL("a stage slot is not -1");
        }
    CHECK(p.option_a == 0x3F59999Au);   // 0.85f
    CHECK(p.option_b == 0x3F800000u);   // 1.0f
    CHECK(p.option_c == 1u);
    CHECK(p.unknown_0x2984[0] == 0u);
    CHECK(p.value_29f8 == 0x1Eu);
    for (uint32_t word : p.bits_29fc) CHECK(word == 0u);
    for (uint32_t word : p.bits_2a1c) CHECK(word == 0u);
    check_reset_records(f);
    CHECK(p.tally_1 == 0u);
    CHECK(p.tally_2 == 0u);
    CHECK(p.saved_spot_map[0] == 0u);
    CHECK(p.bits_34cc[15] == 0u);
    // Outside the block and flag set 0, only the new-record marks change (each default submission clears them).
    CHECK(p.backup[0] == 0xABu);
    CHECK(p.backup[sizeof p.backup - 1] == 0xABu);
    CHECK(p.tally_0 == 0xABABABABu);
    CHECK(p.new_record[0][0][0] == 0u);
    CHECK(p.spot_map[0][0][0] == 0xABABABABu);
    CHECK(p.spot_map_values[1][3][4] == 0xABABABABu);
}

TEST_CASE("progress: reset_spot_maps fills both halves of the spot map from 0x001EFE68 and zeroes the values") {
    ProgressFixture f;
    for (uint32_t i = 0; i < 20; ++i) f.at<uint32_t>(pg::kSpotMapDefaults + i * 4) = 0x10 + i;
    std::memset(f.self(), 0xCD, sizeof(pg::Progress));
    pg::reset_spot_maps(f.self());
    for (uint32_t h = 0; h < 2; ++h)
        for (uint32_t r = 0; r < 4; ++r)
            for (uint32_t c = 0; c < 5; ++c) {
                CHECK(f.progress().spot_map[h][r][c] == 0x10 + r * 5 + c);
                CHECK(f.progress().spot_map_values[h][r][c] == 0u);
            }
    CHECK(f.progress().new_record[15][3][4] == 0xCDCDCDCDu);
}

TEST_CASE("progress: back_up copies the block into the backup; restore puts it back and leaves the old in the scratch") {
    ProgressFixture f;
    fill_block(f, block(f), 3);
    const std::vector<uint8_t> a = copy_of(block(f), pg::kSaveBlockBytes);
    pg::back_up(f.self());
    CHECK(std::memcmp(f.progress().backup, a.data(), a.size()) == 0);
    fill_block(f, block(f), 5);
    const std::vector<uint8_t> b = copy_of(block(f), pg::kSaveBlockBytes);
    pg::restore(f.self());
    CHECK(std::memcmp(block(f), a.data(), a.size()) == 0);
    CHECK(std::memcmp(f.scratch(), b.data(), b.size()) == 0);
    CHECK(std::memcmp(f.progress().backup, a.data(), a.size()) == 0);
}

TEST_CASE("progress: restore_keeping_flag_set_3 and restore_keeping_records keep those and the frame count") {
    ProgressFixture f;
    fill_block(f, f.progress().backup, 7);
    const std::vector<uint8_t> backup = copy_of(f.progress().backup, pg::kSaveBlockBytes);
    fill_block(f, block(f), 11);
    const std::vector<uint8_t> current = copy_of(block(f), pg::kSaveBlockBytes);
    const uint8_t* object = reinterpret_cast<const uint8_t*>(f.self());

    pg::restore_keeping_flag_set_3(f.self());
    CHECK(std::memcmp(f.scratch(), current.data(), current.size()) == 0);
    CHECK(same_range(object, backup, 0x04, 0x10));
    CHECK(same_range(object, current, 0x10, 0x14));     // the frame count
    CHECK(same_range(object, backup, 0x14, 0x98));
    CHECK(same_range(object, current, 0x98, 0xD8));     // flag set 3
    CHECK(same_range(object, backup, 0xD8, 0x350C));

    fill_block(f, block(f), 11);
    pg::restore_keeping_records(f.self());
    CHECK(same_range(object, backup, 0x04, 0x10));
    CHECK(same_range(object, current, 0x10, 0x14));
    CHECK(same_range(object, backup, 0x14, 0x2A9C));
    CHECK(same_range(object, current, 0x2A9C, 0x349C));   // the records
    CHECK(same_range(object, backup, 0x349C, 0x350C));
}

TEST_CASE("progress: reset_keeping_flag_set_3 keeps flag set 3, the spots, the frame count, the options, status bit 17") {
    ProgressFixture f;
    reset_tables(f);
    fill_block(f, block(f), 13);
    f.progress().status_bits = 0xFFFFFFFFu;
    const std::vector<uint8_t> old = copy_of(block(f), pg::kSaveBlockBytes);
    const uint8_t* object = reinterpret_cast<const uint8_t*>(f.self());
    pg::reset_keeping_flag_set_3(f.self());
    CHECK(std::memcmp(f.scratch(), old.data(), old.size()) == 0);
    CHECK(f.progress().counter == 0u);
    CHECK(same_range(object, old, 0x10, 0x14));
    CHECK(f.progress().status_bits == 0x20000u);
    CHECK(f.progress().flag_sets[0][0] == 0u);
    CHECK(f.progress().flag_sets[1][15] == 0u);
    CHECK(same_range(object, old, 0x98, 0x138));       // flag set 3 and the three spot sets
    CHECK(f.progress().stage_slots[0][0][0] == 0xFFFFFFFFu);
    CHECK(same_range(object, old, 0x2978, 0x29F8));    // the 32 option dwords
    CHECK(f.progress().value_29f8 == 0x1Eu);
    check_reset_records(f);
    // Status bit 17 is the only one kept: with it clear in the old block, the status is 0.
    f.progress().status_bits = 0xFFFDFFFFu;
    pg::reset_keeping_flag_set_3(f.self());
    CHECK(f.progress().status_bits == 0u);
}

TEST_CASE("progress: reset_keeping_records keeps the records, the frame count and the options") {
    ProgressFixture f;
    reset_tables(f);
    fill_block(f, block(f), 17);
    const std::vector<uint8_t> old = copy_of(block(f), pg::kSaveBlockBytes);
    const uint8_t* object = reinterpret_cast<const uint8_t*>(f.self());
    pg::reset_keeping_records(f.self());
    CHECK(f.progress().counter == 0u);
    CHECK(same_range(object, old, 0x10, 0x14));
    CHECK(f.progress().status_bits == 0x46u);
    check_reset_spots(f);
    CHECK(same_range(object, old, 0x2978, 0x29F8));
    CHECK(same_range(object, old, 0x2A9C, 0x349C));
    CHECK(f.progress().tally_1 == 0u);
}

TEST_CASE("progress: reset_keeping_options keeps only the options") {
    ProgressFixture f;
    reset_tables(f);
    fill_block(f, block(f), 19);
    const std::vector<uint8_t> old = copy_of(block(f), pg::kSaveBlockBytes);
    const uint8_t* object = reinterpret_cast<const uint8_t*>(f.self());
    pg::reset_keeping_options(f.self());
    CHECK(std::memcmp(f.scratch(), old.data(), old.size()) == 0);
    CHECK(f.progress().frame_count == 0u);
    CHECK(f.progress().status_bits == 0x46u);
    CHECK(same_range(object, old, 0x2978, 0x29F8));
    CHECK(f.progress().value_29f8 == 0x1Eu);
    check_reset_records(f);
}

TEST_CASE("progress: destroy stores the vtable and frees the object only when bit 0 of the flags is set") {
    test_support::HeapFixture f;
    make_process_heap(f);
    const xmem::GuestAddr object = game::crt::malloc(sizeof(pg::Progress));
    REQUIRE(object != 0);
    pg::Progress* p = xmem::host<pg::Progress>(object);
    p->vtable = 0;
    CHECK(pg::destroy(p, 2) == p);   // bit 0 clear: not freed
    CHECK(p->vtable == pg::kVtable);
    CHECK(game::crt::msize(object) == 0x70A0u);   // still allocated (malloc rounds to 16 bytes)
    CHECK(pg::destroy(p, 3) == p);
    // Freed (the heap's free-list links now overwrite the vtable): the next allocation of the size gets it back.
    CHECK(game::crt::malloc(sizeof(pg::Progress)) == object);
}
