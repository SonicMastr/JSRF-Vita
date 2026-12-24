// The kept draws' entries as a draw reads them (kept_table.h): what is found for which key, what leaves the table, and
// that the frames it was drawn in reach the full entries.
#include "doctest.h"

#include <stdint.h>

#include <atomic>
#include <vector>

#include "generation_memo.h"
#include "kept_table.h"
#include "verify.h"

using jet2::device::KeptHot;
using jet2::device::KeptTable;

namespace {

// As host/device.cpp's GeometryKey: 32 bytes on the Vita.
struct Key {
    uint32_t indices, vertices;
    uint64_t layout;
    uint32_t count, first, stride, type;
    bool operator==(const Key & o) const {
        return indices == o.indices && vertices == o.vertices && layout == o.layout && count == o.count &&
               first == o.first && stride == o.stride && type == o.type;
    }
};

struct Full {
    unsigned frame = 0;
};

using Table = KeptTable<Key, Full>;

Key key_of(unsigned n) { return { 0x81000000u + n * 64, 0x82000000u, 7, 36, 0, 32, 5 }; }

KeptHot hot_of(unsigned n, unsigned frame) {
    KeptHot hot = {};
    hot.vertex_count = uint16_t(n);
    hot.frame = frame;
    return hot;
}

}  // namespace

TEST_CASE("what was filled is found again, and only for the whole key") {
    static Table table;
    Full full;
    CHECK(table.find(key_of(1)) == Table::kNone);
    jet2::device::GeometrySample samples;
    table.fill(key_of(1), hot_of(1, 10), &full, samples);
    const unsigned slot = table.find(key_of(1));
    REQUIRE(slot != Table::kNone);
    CHECK(table.hot(slot).vertex_count == 1);
    CHECK(table.full(slot) == &full);
    for (int field = 0; field < 7; field++) {
        Key other = key_of(1);
        uint32_t * words[] = { &other.indices, &other.vertices, nullptr, &other.count, &other.first, &other.stride,
                               &other.type };
        if (words[field]) (*words[field])++;
        else other.layout += uint64_t(1) << 32;
        CHECK(table.find(other) == Table::kNone);
    }
}

TEST_CASE("the words of every slot are looked at in one of two frames, and half the slots in each") {
    for (const uint32_t frame : { 0u, 1u, 1000u, 0xFFFFFFFFu }) {
        unsigned in_first_ways = 0, in_second_ways = 0;
        for (unsigned slot = 0; slot < Table::kSlots; slot++) {
            const bool now = Table::looks_in(slot, frame);
            CHECK(now != Table::looks_in(slot, frame + 1));
            (slot % Table::kWays ? in_second_ways : in_first_ways) += now;
        }
        // most sets hold one entry, in the first way: these too are spread over both frames
        CHECK(in_first_ways == Table::kSets / 2);
        CHECK(in_second_ways == Table::kSets / 2);
    }
}

TEST_CASE("an entry is two lines of 32 bytes on the Vita") {
    // the PC's pointers are twice as long: the Vita build holds the header's static_assert
    CHECK((sizeof(void *) != 4 || (sizeof(KeptHot) == 32 && Table::kEntryBytes == 64)));
}

TEST_CASE("two keys of one set are both found, and a third takes the place of the one drawn longest ago") {
    static Table table;
    Full a, b, c;
    jet2::device::GeometrySample samples;
    // keys of one set: found by trying
    std::vector<Key> same;
    for (unsigned n = 0; same.size() < 3 && n < 100000; n++)
        if (Table::set_of(key_of(n)) == Table::set_of(key_of(0))) same.push_back(key_of(n));
    REQUIRE(same.size() == 3);
    table.fill(same[0], hot_of(1, 5), &a, samples);
    table.fill(same[1], hot_of(2, 9), &b, samples);
    CHECK(table.find(same[0]) != Table::kNone);
    CHECK(table.find(same[1]) != Table::kNone);
    table.fill(same[2], hot_of(3, 10), &c, samples);
    CHECK(table.find(same[2]) != Table::kNone);
    CHECK(table.find(same[1]) != Table::kNone);
    CHECK(table.find(same[0]) == Table::kNone);
    CHECK(a.frame == 5);   // its frame goes back to its full entry as it leaves
    // filled again under its own key: it keeps its place
    table.fill(same[1], hot_of(4, 11), &b, samples);
    CHECK(table.hot(table.find(same[1])).vertex_count == 4);
    CHECK(table.find(same[2]) != Table::kNone);
}

TEST_CASE("forgetting a key and clearing the table give every full entry the frame it was last drawn in") {
    static Table table;
    Full full[100];
    jet2::device::GeometrySample samples;
    for (unsigned n = 0; n < 100; n++) table.fill(key_of(n), hot_of(n, 100 + n), &full[n], samples);
    for (unsigned n = 0; n < 100; n++) {
        const unsigned slot = table.find(key_of(n));
        if (slot != Table::kNone) table.hot(slot).frame = 500 + n;   // drawn since
    }
    table.forget(key_of(3));
    CHECK(table.find(key_of(3)) == Table::kNone);
    CHECK(full[3].frame == 503);
    table.clear();
    for (unsigned n = 0; n < 100; n++) {
        CHECK(table.find(key_of(n)) == Table::kNone);
        CHECK(full[n].frame >= 100 + n);
    }
    CHECK(full[99].frame == 599);
}

TEST_CASE("a generation is asked for again after any announced write, and for another base") {
    static jet2::device::Generations generations;
    std::atomic<uint32_t> announced{0};
    const auto written = [&](uintptr_t base) {   // as hooks.h written
        generations.written(base);
        announced.fetch_add(1);
    };
    jet2::device::GenerationMemo memo;
    constexpr uintptr_t A = 0x81000000, B = 0x82000040;
    CHECK(memo.of(generations, announced, A) == generations.of(A));
    CHECK(memo.of(generations, announced, B) == generations.of(B));
    CHECK(memo.of(generations, announced, A) == generations.of(A));
    const uint32_t before = generations.of(A);
    written(A);
    CHECK(memo.of(generations, announced, A) != before);
    CHECK(memo.of(generations, announced, A) == generations.of(A));
    generations.everything_written();
    announced.fetch_add(1);
    CHECK(memo.of(generations, announced, A) == generations.of(A));
}

TEST_CASE("the generations of a draw's two buffers asked together are each one's own") {
    static jet2::device::Generations generations;
    std::atomic<uint32_t> announced{0};
    jet2::device::GenerationMemo indices, vertices;
    constexpr uintptr_t I = 0x83000010, A = 0x81000000, B = 0x82000040;
    const auto both = [&](bool indexed, uintptr_t vertex) {
        return jet2::device::BufferGenerations::of(generations, announced, indices, indexed, I, vertices, vertex);
    };
    CHECK(both(true, A).index == generations.of(I));
    CHECK(both(true, A).vertex == generations.of(A));
    CHECK(both(false, B).index == 1);
    CHECK(both(false, B).vertex == generations.of(B));
    for (const uintptr_t written : { I, B }) {
        const uint32_t before = generations.of(written);
        generations.written(written);
        announced.fetch_add(1);
        const jet2::device::BufferGenerations now = both(true, B);
        CHECK(now.index == generations.of(I));
        CHECK(now.vertex == generations.of(B));
        CHECK((written == I ? now.index : now.vertex) != before);
    }
    generations.everything_written();
    announced.fetch_add(1);
    CHECK(both(true, B).index == generations.of(I));
    CHECK(both(true, B).vertex == generations.of(B));
}

TEST_CASE("a turn told ahead is the one the schedule takes") {
    jet2::device::Schedule schedule(8, 64);
    jet2::device::Verify verify;
    schedule.start(verify);
    for (int frame = 0; frame < 600; frame++) {
        schedule.next_frame();
        const bool told = int32_t(schedule.frame() - schedule.next_turn(verify)) >= 0;
        CHECK(schedule.due(verify) == told);
    }
    jet2::device::Schedule never(0);
    jet2::device::Verify other;
    never.start(other);
    CHECK_FALSE(int32_t(never.frame() - never.next_turn(other)) >= 0);
    jet2::device::Schedule always(1);
    CHECK(int32_t(always.frame() - always.next_turn(other)) >= 0);
}

TEST_CASE("the words and the place of a slot's sample are those filled in, and make the sample again") {
    static Table table;
    Full full;
    std::vector<uint8_t> vertices(1200);
    for (unsigned i = 0; i < vertices.size(); i++) vertices[i] = uint8_t(i * 7);
    jet2::device::GeometrySample samples;
    samples.take(vertices.data(), vertices.size(), nullptr, 0);
    CHECK(samples.same_at_next_place(vertices.data(), vertices.size(), nullptr, 0));   // the second place is next
    table.fill(key_of(1), hot_of(1, 10), &full, samples);
    const unsigned slot = table.find(key_of(1));
    REQUIRE(slot != Table::kNone);
    CHECK(table.hot(slot).next_place == 1);
    jet2::device::GeometrySample again(table.words(slot), table.hot(slot).next_place);
    // the place filled in as next is the second: a change there is seen at once, one elsewhere not yet
    vertices[jet2::device::GeometrySample::place(vertices.size(), 1)] ^= 1;
    CHECK_FALSE(again.same_at_next_place(vertices.data(), vertices.size(), nullptr, 0));
    CHECK(jet2::device::GeometrySample::same_next(table.words(slot), table.hot(slot).next_place, vertices.data(),
                                                  vertices.size(), nullptr, 0) == false);
    CHECK(table.hot(slot).next_place == 2);
}

TEST_CASE("the set asked for ahead is the set the draw is found in") {
    static Table table;
    Full full;
    for (unsigned n = 0; n < 500; n++) {
        const Key key = { 0x81000000u + n * 34, 0x82000000u + n * 128, 7, 3 + n, n % 5, 32, 5 };
        const unsigned set = Table::set_of_words(key.indices, key.vertices, key.count, key.first);
        CHECK(set == Table::set_of(key));
        table.fill(key, hot_of(n, 1), &full, {});
        CHECK(table.find(key) / Table::kWays == set);
        table.ask(set);   // reads nothing: it only asks for the set's lines
        CHECK(table.find(key) != Table::kNone);
    }
    table.clear();
}
