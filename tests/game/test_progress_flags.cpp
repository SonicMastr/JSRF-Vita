// The progress object's event flags and status bits (spec M12 §3, game/src/progress/flags.cpp): flag ids that pack a
// kind, an index and a value, the four 512-bit flag sets they select, and the 32 status bits at +0x14.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "progress_fixture.h"

namespace pg = game::progress;
using test_support::ProgressFixture;

namespace {

// A flag id: kind in bits 0-2, index in bits 3-18, value in bit 19 (0x00039DB0 and 0x00039DE0 build them so).
constexpr uint32_t id(uint32_t kind, uint32_t index, uint32_t value) {
    return (value << 19) | (index << 3) | kind;
}

}  // namespace

TEST_CASE("progress: a flag id selects flag set 0 (outside the save) or sets 1-3, by dword and bit of its index") {
    ProgressFixture f;
    // Index 37 is bit 5 of dword 1 in every set.
    f.progress().flag_set_0[1] = 1u << 5;
    f.progress().flag_sets[0][1] = 0;
    f.progress().flag_sets[1][1] = 1u << 5;
    f.progress().flag_sets[2][1] = 0;
    CHECK(pg::flag_matches(f.self(), id(0, 37, 1)) == 1u);
    CHECK(pg::flag_matches(f.self(), id(0, 37, 0)) == 0u);
    CHECK(pg::flag_matches(f.self(), id(1, 37, 1)) == 0u);
    CHECK(pg::flag_matches(f.self(), id(1, 37, 0)) == 1u);
    CHECK(pg::flag_matches(f.self(), id(2, 37, 1)) == 1u);
    CHECK(pg::flag_matches(f.self(), id(3, 37, 0)) == 1u);
    CHECK(pg::flag_matches(f.self(), id(0, 36, 1)) == 0u);   // the neighbouring bit
    CHECK(pg::flag_matches(f.self(), id(0, 37 - 32, 1)) == 0u);   // the same bit of dword 0
    // Bits above 19 are not part of the id.
    CHECK(pg::flag_matches(f.self(), id(0, 37, 1) | 0xFFF00000u) == 1u);
}

TEST_CASE("progress: an id with kind 4-7 or an index of 0x200 or more matches nothing, whatever its value") {
    ProgressFixture f;
    for (uint32_t kind = 4; kind < 8; ++kind) {
        CHECK(pg::flag_matches(f.self(), id(kind, 0, 0)) == 0u);
        CHECK(pg::flag_matches(f.self(), id(kind, 0, 1)) == 0u);
    }
    CHECK(pg::flag_matches(f.self(), id(1, 0x200, 0)) == 0u);
    CHECK(pg::flag_matches(f.self(), id(1, 0x1FF, 0)) == 1u);   // the last bit of the set, clear
    f.progress().flag_sets[0][15] = 0x80000000u;
    CHECK(pg::flag_matches(f.self(), id(1, 0x1FF, 1)) == 1u);
}

TEST_CASE("progress: write_flag sets or clears one bit and leaves the others; an invalid id writes nothing") {
    ProgressFixture f;
    f.progress().flag_sets[2][3] = 0x00F0000Fu;
    pg::write_flag(f.self(), id(3, 3 * 32 + 8, 1));
    CHECK(f.progress().flag_sets[2][3] == 0x00F0010Fu);
    pg::write_flag(f.self(), id(3, 3 * 32 + 1, 0));
    CHECK(f.progress().flag_sets[2][3] == 0x00F0010Du);
    pg::write_flag(f.self(), id(0, 511, 1));
    CHECK(f.progress().flag_set_0[15] == 0x80000000u);
    pg::write_flag(f.self(), id(1, 0, 1));
    CHECK(f.progress().flag_sets[0][0] == 1u);

    const pg::Progress before = f.progress();
    pg::write_flag(f.self(), id(4, 0, 1));
    pg::write_flag(f.self(), id(7, 0, 1));
    pg::write_flag(f.self(), id(1, 0x200, 1));
    CHECK(std::memcmp(&before, &f.progress(), sizeof before) == 0);
}

TEST_CASE("progress: flags_all_match is 1 for no ids and while every id matches; write_flags writes each id") {
    ProgressFixture f;
    uint32_t* ids = &f.at<uint32_t>(ProgressFixture::kSpare);
    CHECK(pg::flags_all_match(f.self(), ids, 0) == 1u);
    ids[0] = id(1, 2, 1);
    ids[1] = id(2, 40, 1);
    ids[2] = id(0, 7, 0);
    CHECK(pg::flags_all_match(f.self(), ids, 3) == 0u);
    pg::write_flags(f.self(), ids, 2);
    CHECK(f.progress().flag_sets[0][0] == 4u);
    CHECK(f.progress().flag_sets[1][1] == 1u << 8);
    CHECK(pg::flags_all_match(f.self(), ids, 3) == 1u);
    f.progress().flag_set_0[0] = 1u << 7;
    CHECK(pg::flags_all_match(f.self(), ids, 3) == 0u);   // the last one fails
    CHECK(pg::flags_all_match(f.self(), ids, 2) == 1u);   // and is not read when the count stops before it
    pg::write_flags(f.self(), ids + 2, 1);
    CHECK(f.progress().flag_set_0[0] == 0u);
    pg::write_flags(f.self(), ids, 0);                    // nothing
    CHECK(f.progress().flag_sets[0][0] == 4u);
}

TEST_CASE("progress: flag_is_set and set_flag build an id from the low 3 bits of the kind and 16 bits of the index") {
    ProgressFixture f;
    pg::set_flag(f.self(), 2, 33, 1);
    CHECK(f.progress().flag_sets[1][1] == 2u);
    CHECK(pg::flag_is_set(f.self(), 2, 33) == 1u);
    CHECK(pg::flag_is_set(f.self(), 2 + 8, 33 + 0x10000) == 1u);   // the kind's bit 3 and the index's bit 16 drop
    CHECK(pg::flag_is_set(f.self(), 2, 32) == 0u);
    pg::set_flag(f.self(), 2, 33, 2);                                // the value's bit 0 only: clear
    CHECK(f.progress().flag_sets[1][1] == 0u);
    pg::set_flag(f.self(), 2, 33, 3);
    CHECK(f.progress().flag_sets[1][1] == 2u);
    pg::set_flag(f.self(), 2 + 8, 33 + 0x10000, 0);
    CHECK(f.progress().flag_sets[1][1] == 0u);
    pg::set_flag(f.self(), 5, 0, 1);                                 // kind 5: nothing
    CHECK(pg::flag_is_set(f.self(), 5, 0) == 0u);
    pg::set_flag(f.self(), 0, 0x1FF, 1);
    CHECK(pg::flag_is_set(f.self(), 0, 0x1FF) == 1u);
    CHECK(pg::flag_is_set(f.self(), 0, 0x200) == 0u);
}

TEST_CASE("progress: clear_flag_set zeroes one 64-byte set and nothing around it") {
    ProgressFixture f;
    for (uint32_t offset = 0x14; offset < 0xDC; offset += 4) f.field(offset) = 0xFFFFFFFFu;
    for (uint32_t offset = 0x6A10; offset < 0x6A58; offset += 4) f.field(offset) = 0xFFFFFFFFu;
    pg::clear_flag_set(f.self(), 2);
    for (uint32_t offset = 0x14; offset < 0xDC; offset += 4)
        CHECK(f.field(offset) == (offset >= 0x58 && offset < 0x98 ? 0u : 0xFFFFFFFFu));
    pg::clear_flag_set(f.self(), 1);
    CHECK(f.field(0x14) == 0xFFFFFFFFu);
    CHECK(f.field(0x18) == 0u);
    CHECK(f.field(0x54) == 0u);
    pg::clear_flag_set(f.self(), 3);
    CHECK(f.field(0x98) == 0u);
    CHECK(f.field(0xD4) == 0u);
    CHECK(f.field(0xD8) == 0xFFFFFFFFu);
    pg::clear_flag_set(f.self(), 0);
    CHECK(f.field(0x6A10) == 0xFFFFFFFFu);
    CHECK(f.field(0x6A14) == 0u);
    CHECK(f.field(0x6A50) == 0u);
    CHECK(f.field(0x6A54) == 0xFFFFFFFFu);
}

TEST_CASE("progress: the status bits at +0x14 are bits 0-31; a larger bit number does nothing") {
    ProgressFixture f;
    f.progress().status_bits = 0x80000046u;
    CHECK(pg::status_bit(f.self(), 1) == 1u);
    CHECK(pg::status_bit(f.self(), 0) == 0u);
    CHECK(pg::status_bit(f.self(), 31) == 1u);
    CHECK(pg::status_bit(f.self(), 32) == 0u);   // not bit 0 of a wrapped shift
    CHECK(pg::status_bit(f.self(), 33) == 0u);
    pg::clear_status_bit(f.self(), 2);
    CHECK(f.progress().status_bits == 0x80000042u);
    pg::clear_status_bit(f.self(), 33);           // would be bit 1 if the shift wrapped
    CHECK(f.progress().status_bits == 0x80000042u);
    pg::clear_status_bit(f.self(), 31);
    CHECK(f.progress().status_bits == 0x00000042u);
}
