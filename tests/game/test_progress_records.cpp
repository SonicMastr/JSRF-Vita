// The progress object's record tables (spec M12 §3, game/src/progress/records.cpp): reading an entry, submitting a
// record (kinds 0, 2 and 3 rank lower values first, kind 1 higher values first) and the default records 0x00077400
// inserts.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "progress_fixture.h"

namespace pg = game::progress;
using test_support::ProgressFixture;

namespace {

void set_entry(pg::RecordEntry& e, uint32_t value, uint8_t d0, uint8_t d1, uint8_t d2, uint8_t unused = 0) {
    e.value = value;
    e.detail[0] = d0;
    e.detail[1] = d1;
    e.detail[2] = d2;
    e.unused = unused;
}

bool entry_is(const pg::RecordEntry& e, uint32_t value, uint8_t d0, uint8_t d1, uint8_t d2) {
    return e.value == value && e.detail[0] == d0 && e.detail[1] == d1 && e.detail[2] == d2 && e.unused == 0;
}

uint32_t marks(const pg::Progress& p) {
    uint32_t n = 0;
    for (const auto& stage : p.new_record)
        for (const auto& kind : stage)
            for (uint32_t mark : kind) n += mark;
    return n;
}

}  // namespace

TEST_CASE("progress: get_record zeroes the view, copies the entry's value and detail bytes, returns its mark") {
    ProgressFixture f;
    const uint32_t stage = f.stage_id(5, 1, 6);
    set_entry(f.progress().records[6][2][3], 0x01020304u, 0x81, 0x82, 0x83, 0x84);
    f.progress().new_record[6][2][3] = 0x77;
    pg::RecordView& out = f.at<pg::RecordView>(ProgressFixture::kSpare);
    std::memset(&out, 0xEE, sizeof out);
    CHECK(pg::get_record(f.self(), stage, 2, 3, &out) == 0x77u);
    CHECK(out.value == 0x01020304u);
    CHECK(out.detail[0] == 0x81u);   // zero-extended bytes
    CHECK(out.detail[1] == 0x82u);
    CHECK(out.detail[2] == 0x83u);
    for (uint32_t word : out.unused) CHECK(word == 0u);
    // Kind 1 reads the same way.
    set_entry(f.progress().records[6][1][0], 9, 1, 2, 3);
    CHECK(pg::get_record(f.self(), stage, 1, 0, &out) == 0u);
    CHECK(out.value == 9u);
    CHECK(out.detail[2] == 3u);
}

TEST_CASE("progress: get_record with a kind above 3 leaves the value 0 but reads the details and mark it indexes") {
    ProgressFixture f;
    const uint32_t stage = f.stage_id(0, 2, 1);
    // Stage 1, kind 4, rank 2 is entry 5 * (4 + 4 * 1) + 2 = 42: stage 2, kind 0, rank 2.
    set_entry(f.progress().records[2][0][2], 0x55555555u, 7, 8, 9);
    f.progress().new_record[2][0][2] = 1;
    pg::RecordView& out = f.at<pg::RecordView>(ProgressFixture::kSpare);
    out.value = 0xEEEEEEEEu;
    CHECK(pg::get_record(f.self(), stage, 4, 2, &out) == 1u);
    CHECK(out.value == 0u);
    CHECK(out.detail[0] == 7u);
    CHECK(out.detail[1] == 8u);
    CHECK(out.detail[2] == 9u);
    // Rank 5 is the next kind's rank 0, unchecked.
    set_entry(f.progress().records[1][3][0], 0x66, 1, 1, 1);
    CHECK(pg::get_record(f.self(), stage, 2, 5, &out) == 0u);
    CHECK(out.value == 0x66u);
}

TEST_CASE("progress: submit_record ranks kinds 0, 2 and 3 ascending; a tie keeps the older entry first") {
    ProgressFixture f;
    const uint32_t stage = f.stage_id(3, 0, 4);
    pg::RecordEntry* table = f.progress().records[4][2];
    for (uint32_t r = 0; r < 5; ++r) set_entry(table[r], (r + 1) * 100, uint8_t(r), 0, 0);
    f.progress().new_record[0][0][0] = 1;
    f.progress().new_record[15][3][4] = 1;
    pg::RecordSubmission& rec = f.at<pg::RecordSubmission>(ProgressFixture::kSpare);
    rec = {300, {0x1A1, 0x2B2, 0x3C3}};   // a tie with rank 2: inserted after it
    pg::submit_record(f.self(), stage, 2, &rec);
    CHECK(entry_is(table[0], 100, 0, 0, 0));
    CHECK(entry_is(table[1], 200, 1, 0, 0));
    CHECK(entry_is(table[2], 300, 2, 0, 0));
    CHECK(entry_is(table[3], 300, 0xA1, 0xB2, 0xC3));   // the details' low bytes
    CHECK(entry_is(table[4], 400, 3, 0, 0));            // 500 is dropped
    CHECK(f.progress().new_record[4][2][3] == 1u);
    CHECK(marks(f.progress()) == 1u);                   // every other mark is cleared

    rec = {50, {1, 2, 3}};
    pg::submit_record(f.self(), stage, 0, &rec);         // kind 0 of the same stage: an empty (zero) table
    CHECK(marks(f.progress()) == 0u);                   // 0 is not above 50: not inserted, and the marks are cleared
    rec = {50, {1, 2, 3}};
    pg::submit_record(f.self(), stage, 2, &rec);
    CHECK(entry_is(table[0], 50, 1, 2, 3));
    CHECK(entry_is(table[1], 100, 0, 0, 0));
    CHECK(f.progress().new_record[4][2][0] == 1u);
    // Now 50, 100, 200, 300, 300: 250 goes before the first 300 and pushes the second out.
    rec = {250, {4, 5, 6}};
    pg::submit_record(f.self(), stage, 2, &rec);
    CHECK(entry_is(table[3], 250, 4, 5, 6));
    CHECK(entry_is(table[4], 300, 2, 0, 0));
    CHECK(f.progress().new_record[4][2][3] == 1u);
    CHECK(marks(f.progress()) == 1u);
    // Unsigned: 0x80000000 ranks after every entry, so it is not inserted.
    rec = {0x80000000u, {0, 0, 0}};
    pg::submit_record(f.self(), stage, 2, &rec);
    CHECK(marks(f.progress()) == 0u);
    CHECK(table[4].value == 300u);
    // Kind 3 ranks the same way.
    set_entry(f.progress().records[4][3][0], 10, 0, 0, 0);
    rec = {5, {0, 0, 0}};
    pg::submit_record(f.self(), stage, 3, &rec);
    CHECK(f.progress().records[4][3][0].value == 5u);
    CHECK(f.progress().records[4][3][1].value == 10u);
}

TEST_CASE("progress: submit_record ranks kind 1 descending, and a kind above 3 only clears the marks") {
    ProgressFixture f;
    const uint32_t stage = f.stage_id(7, 7, 9);
    pg::RecordEntry* table = f.progress().records[9][1];
    for (uint32_t r = 0; r < 5; ++r) set_entry(table[r], 5 - r, uint8_t(r), 0, 0, 0);
    pg::RecordSubmission& rec = f.at<pg::RecordSubmission>(ProgressFixture::kSpare);
    rec = {3, {7, 8, 9}};
    pg::submit_record(f.self(), stage, 1, &rec);   // a tie with rank 2 (3): after it
    CHECK(table[0].value == 5u);
    CHECK(table[2].value == 3u);
    CHECK(entry_is(table[3], 3, 7, 8, 9));
    CHECK(table[4].value == 2u);
    CHECK(f.progress().new_record[9][1][3] == 1u);
    rec = {0xFFFFFFFFu, {1, 1, 1}};
    pg::submit_record(f.self(), stage, 1, &rec);
    CHECK(entry_is(table[0], 0xFFFFFFFFu, 1, 1, 1));
    CHECK(table[1].value == 5u);
    CHECK(marks(f.progress()) == 1u);
    rec = {1, {0, 0, 0}};
    pg::submit_record(f.self(), stage, 1, &rec);   // below every entry: not inserted
    CHECK(marks(f.progress()) == 0u);

    f.progress().new_record[9][1][0] = 1;
    const pg::RecordEntry before = table[0];
    rec = {0xFFFFFFFFu, {0, 0, 0}};
    pg::submit_record(f.self(), stage, 4, &rec);
    CHECK(marks(f.progress()) == 0u);
    CHECK(std::memcmp(&before, &table[0], sizeof before) == 0);
}

TEST_CASE("progress: submit_record keeps a stage number's records apart from another's") {
    ProgressFixture f;
    const uint32_t a = f.stage_id(1, 0, 0);
    const uint32_t b = f.stage_id(1, 1, 15);
    pg::RecordSubmission& rec = f.at<pg::RecordSubmission>(ProgressFixture::kSpare);
    for (uint32_t s = 0; s < 16; ++s)
        for (uint32_t r = 0; r < 5; ++r) f.progress().records[s][0][r].value = 1000;
    rec = {1, {0, 0, 0}};
    pg::submit_record(f.self(), b, 0, &rec);
    CHECK(f.progress().records[15][0][0].value == 1u);
    CHECK(f.progress().records[0][0][0].value == 1000u);
    pg::submit_record(f.self(), a, 0, &rec);
    CHECK(f.progress().records[0][0][0].value == 1u);
    CHECK(f.progress().new_record[0][0][0] == 1u);
    CHECK(f.progress().new_record[15][0][0] == 0u);
}

TEST_CASE("progress: insert_default_records submits four groups of default records through their stage tables") {
    ProgressFixture f;
    // Stage ids: 0x0021C098[j] is stage id (j / 10) << 16 | j % 10, whose stage number is j (0 and 1 here).
    f.at<uint32_t>(0x0021C098) = f.stage_id(0, 0, 0);
    f.at<uint32_t>(0x0021C09C) = f.stage_id(0, 1, 1);
    // Group i of each kind picks its stage through these tables: stage 0 for i = 0, stage 1 for the others.
    for (uint32_t i = 1; i < 13; ++i) f.at<uint32_t>(0x0021C0F8 + i * 4) = 1;   // kind 0
    for (uint32_t i = 1; i < 13; ++i) f.at<uint32_t>(0x0021C12C + i * 4) = 1;   // kind 1
    for (uint32_t i = 1; i < 6; ++i) f.at<uint32_t>(0x0021C160 + i * 4) = 1;    // kind 2
    for (uint32_t i = 1; i < 7; ++i) f.at<uint32_t>(0x0021C194 + i * 4) = 1;    // kind 3
    // Group 0's values for ranks k = 0-3 (rank 4 is the kind's default): each table's rows are 0x34, 0x34, 0x18 and
    // 0x1C bytes apart, counting down from its base.
    const uint32_t kind0[4] = {400, 100, 300, 200}, kind1[4] = {5, 50, 500, 1};
    const uint32_t kind2[4] = {30, 10, 40, 20}, kind3[4] = {4, 3, 2, 1};
    for (uint32_t k = 0; k < 4; ++k) {
        f.at<uint32_t>(0x0021C6D4 - 0x34 * k) = kind0[k];
        f.at<uint32_t>(0x0021C840 - 0x34 * k) = kind1[k];
        f.at<uint32_t>(0x0021C8F0 - 0x18 * k) = kind2[k];
        f.at<uint32_t>(0x0021C98C - 0x1C * k) = kind3[k];
    }
    // Stage 0's tables of kinds 0, 2 and 3 start with values everything ranks before; all other tables are 0, which
    // nothing ranks before in kinds 0, 2 and 3 and everything but 0 ranks before in kind 1.
    for (uint32_t kind : {0u, 2u, 3u})
        for (uint32_t r = 0; r < 5; ++r) f.progress().records[0][kind][r].value = 0xFFFFFFFFu;

    pg::insert_default_records();

    // Each submission's details are (a, b, c) with a = 0, 1, 2, 3, 6 for k = 0-4, and 4 - k in b (kind 1) or c.
    const pg::RecordEntry* k0 = f.progress().records[0][0];
    CHECK(entry_is(k0[0], 100, 1, 0, 3));
    CHECK(entry_is(k0[1], 200, 3, 0, 1));
    CHECK(entry_is(k0[2], 300, 2, 0, 2));
    CHECK(entry_is(k0[3], 400, 0, 0, 4));
    CHECK(entry_is(k0[4], 0x2BF20, 6, 0, 0));
    const pg::RecordEntry* k1 = f.progress().records[0][1];
    CHECK(entry_is(k1[0], 500, 2, 2, 0));
    CHECK(entry_is(k1[1], 100, 6, 0, 0));
    CHECK(entry_is(k1[2], 50, 1, 3, 0));
    CHECK(entry_is(k1[3], 5, 0, 4, 0));
    CHECK(entry_is(k1[4], 1, 3, 1, 0));
    const pg::RecordEntry* k2 = f.progress().records[0][2];
    CHECK(entry_is(k2[0], 10, 1, 0, 3));
    CHECK(entry_is(k2[1], 20, 3, 0, 1));
    CHECK(entry_is(k2[2], 30, 0, 0, 4));
    CHECK(entry_is(k2[3], 40, 2, 0, 2));
    CHECK(entry_is(k2[4], 0xD2F0, 6, 0, 0));
    const pg::RecordEntry* k3 = f.progress().records[0][3];
    CHECK(entry_is(k3[0], 1, 3, 0, 1));
    CHECK(entry_is(k3[1], 2, 2, 0, 2));
    CHECK(entry_is(k3[2], 3, 1, 0, 3));
    CHECK(entry_is(k3[3], 4, 0, 0, 4));
    CHECK(entry_is(k3[4], 0x1A5E0, 6, 0, 0));
    // Stage 1: kind 1 took the default 100 from each of the 12 other groups; the rest stayed 0.
    for (uint32_t r = 0; r < 5; ++r) {
        CHECK(entry_is(f.progress().records[1][1][r], 100, 6, 0, 0));
        CHECK(f.progress().records[1][0][r].value == 0u);
        CHECK(f.progress().records[1][2][r].value == 0u);
        CHECK(f.progress().records[1][3][r].value == 0u);
    }
    // The last submission (kind 3, group 6, stage 1) inserted nothing, so no mark is left.
    CHECK(marks(f.progress()) == 0u);
}
