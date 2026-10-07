// The progress object's single values, stage values, options, bit sets, tallies and spot maps (spec M12 §3,
// game/src/progress/values.cpp), and the folded getter 0x00039CA0 (game/src/common/read_dword_at_0c.cpp).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "common/read_dword_at_0c.h"
#include "progress_fixture.h"

namespace pg = game::progress;
using test_support::ProgressFixture;

TEST_CASE("progress: the counter, the values at +8 and +0xC and the frame count") {
    ProgressFixture f;
    f.progress().counter = 0xFFFFFFFFu;
    pg::increment_counter(f.self());
    CHECK(f.progress().counter == 0u);   // wraps
    pg::increment_counter(f.self());
    CHECK(f.progress().counter == 1u);
    pg::set_value_08(f.self(), 0x12345678u);
    pg::set_value_0c(f.self(), 0x9ABCDEF0u);
    CHECK(f.field(0x08) == 0x12345678u);
    CHECK(f.field(0x0C) == 0x9ABCDEF0u);
    CHECK(game::common::read_dword_at_0c(f.self()) == 0x9ABCDEF0u);
    CHECK(game::common::read_dword_at_0c(&f.field(0x08)) == f.field(0x14));
    f.progress().frame_count = 41;
    pg::count_frame(f.self());
    CHECK(f.progress().frame_count == 42u);
    CHECK(pg::save_file_size() == 0x3560u);
}

TEST_CASE("progress: get_counter_and_seconds reports the counter and the frame count / 60, rounded down") {
    ProgressFixture f;
    uint32_t* out = &f.at<uint32_t>(ProgressFixture::kSpare);
    out[2] = 0xAAAAAAAAu;
    f.progress().counter = 7;
    f.progress().frame_count = 119;
    pg::get_counter_and_seconds(f.self(), out);
    CHECK(out[0] == 7u);
    CHECK(out[1] == 1u);
    CHECK(out[2] == 0xAAAAAAAAu);
    f.progress().frame_count = 0xFFFFFFFFu;   // MUL by 0x88888889 and SHR 5 is exact for every dword
    pg::get_counter_and_seconds(f.self(), out);
    CHECK(out[1] == 0xFFFFFFFFu / 60);
    f.progress().frame_count = 120;
    pg::get_counter_and_seconds(f.self(), out);
    CHECK(out[1] == 2u);
    pg::get_counter_and_seconds(f.self(), nullptr);   // writes nothing
}

TEST_CASE("progress: set_stage_bit ors bit (bit & 31) into the stage number's dword at +0x138") {
    ProgressFixture f;
    const uint32_t stage = f.stage_id(4, 2, 5);
    pg::set_stage_bit(f.self(), stage, 3);
    pg::set_stage_bit(f.self(), stage, 35);   // SHL's count is taken modulo 32: bit 3 again
    pg::set_stage_bit(f.self(), stage, 31);
    CHECK(f.progress().stage_bits[5] == 0x80000008u);
    CHECK(f.progress().stage_bits[4] == 0u);
    pg::set_stage_bit(f.self(), f.stage_id(4, 3, 16), 0);   // stage number 16: the first stage slot dword
    CHECK(f.field(0x178) == 1u);
}

TEST_CASE("progress: stage slots: two dwords per slot, 80 slots per stage; -1 and 80 or more are invalid") {
    ProgressFixture f;
    const uint32_t stage = f.stage_id(1, 3, 2);
    pg::set_stage_slot(f.self(), stage, 7, 1, 0xCAFE);
    CHECK(f.progress().stage_slots[2][7][1] == 0xCAFEu);
    CHECK(f.field(0x178 + (2 * 80 + 7) * 8 + 4) == 0xCAFEu);
    CHECK(pg::stage_slot(f.self(), stage, 7, 1) == 0xCAFEu);
    CHECK(pg::stage_slot(f.self(), stage, 7, 0) == 0u);
    pg::set_stage_slot(f.self(), stage, 7, 2, 0xBEEF);   // the half is not checked: slot 8's first dword
    CHECK(f.progress().stage_slots[2][8][0] == 0xBEEFu);
    CHECK(pg::stage_slot(f.self(), stage, 0xFFFFFFFFu, 0) == 0xFFFFFFFFu);
    CHECK(pg::stage_slot(f.self(), stage, 80, 0) == 0xFFFFFFFFu);
    CHECK(pg::stage_slot(f.self(), stage, 79, 0) == 0u);
    const pg::Progress before = f.progress();
    pg::set_stage_slot(f.self(), stage, 80, 0, 1);
    pg::set_stage_slot(f.self(), stage, 0xFFFFFFFFu, 0, 1);
    CHECK(std::memcmp(&before, &f.progress(), sizeof before) == 0);
}

TEST_CASE("progress: fill_stage_slot stores a 3-bit code ten times over; only slot -1 is refused") {
    ProgressFixture f;
    const uint32_t stage = f.stage_id(0, 5, 1);
    pg::fill_stage_slot(f.self(), stage, 3, 0, 5);
    CHECK(f.progress().stage_slots[1][3][0] == 0x2DB6DB6Du);   // 101 repeated ten times
    pg::fill_stage_slot(f.self(), stage, 3, 1, 0xF);           // the code's low 3 bits
    CHECK(f.progress().stage_slots[1][3][1] == 0x3FFFFFFFu);
    pg::fill_stage_slot(f.self(), stage, 80, 0, 1);            // slot 80 is stage 2's slot 0
    CHECK(f.progress().stage_slots[2][0][0] == 0x09249249u);
    const pg::Progress before = f.progress();
    pg::fill_stage_slot(f.self(), stage, 0xFFFFFFFFu, 0, 1);
    CHECK(std::memcmp(&before, &f.progress(), sizeof before) == 0);
}

TEST_CASE("progress: the options and the value at +0x29F8") {
    ProgressFixture f;
    pg::set_options_ab(f.self(), 0x7F800001u, 0x3F59999Au);   // a signalling NaN's bits are kept
    CHECK(f.progress().option_a == 0x7F800001u);
    CHECK(f.progress().option_b == 0x3F59999Au);
    uint32_t* out = &f.at<uint32_t>(ProgressFixture::kSpare);
    pg::get_options_ab(f.self(), out + 1, out);
    CHECK(out[1] == 0x7F800001u);
    CHECK(out[0] == 0x3F59999Au);
    pg::set_option_c(f.self(), 9);
    CHECK(pg::option_c(f.self()) == 9u);
    CHECK(f.field(0x2980) == 9u);
    pg::set_value_29f8(f.self(), 0x1E);
    CHECK(pg::value_29f8(f.self()) == 0x1Eu);
    CHECK(f.field(0x29F8) == 0x1Eu);
}

TEST_CASE("progress: the bit sets at +0x29FC (256), +0x2A1C (1,024) and +0x34CC (512)") {
    ProgressFixture f;
    pg::set_bit_29fc(f.self(), 33);
    CHECK(f.progress().bits_29fc[1] == 2u);
    pg::set_bit_29fc(f.self(), 256);   // refused: it would be +0x2A1C's bit 0
    CHECK(f.progress().bits_2a1c[0] == 0u);

    pg::set_bit_2a1c(f.self(), 1023);
    pg::set_bit_2a1c(f.self(), 64);
    pg::set_bit_2a1c(f.self(), 1024);   // refused
    CHECK(f.progress().bits_2a1c[31] == 0x80000000u);
    CHECK(f.progress().bits_2a1c[2] == 1u);
    CHECK(f.progress().records[0][0][0].value == 0u);
    CHECK(pg::bit_2a1c(f.self(), 1023) == 1u);
    CHECK(pg::bit_2a1c(f.self(), 1022) == 0u);
    f.progress().records[0][0][0].value = 1;
    CHECK(pg::bit_2a1c(f.self(), 1024) == 0u);
    CHECK(pg::count_bits_2a1c(f.self()) == 2u);
    for (uint32_t& word : f.progress().bits_2a1c) word = 0xFFFFFFFFu;
    CHECK(pg::count_bits_2a1c(f.self()) == 1024u);

    pg::set_bit_34cc(f.self(), 511);
    pg::set_bit_34cc(f.self(), 512);   // refused: the backup's first byte
    CHECK(f.progress().bits_34cc[15] == 0x80000000u);
    CHECK(f.progress().backup[0] == 0u);
    CHECK(pg::bit_34cc(f.self(), 511) == 1u);
    CHECK(pg::bit_34cc(f.self(), 0) == 0u);
    f.progress().backup[0] = 1;
    CHECK(pg::bit_34cc(f.self(), 512) == 0u);
}

TEST_CASE("progress: tallies 0-2 (+0x6A54, +0x349C, +0x34A0); other kinds read 0 and write nothing") {
    ProgressFixture f;
    pg::set_tally(f.self(), 0, 10);
    pg::set_tally(f.self(), 1, 20);
    pg::set_tally(f.self(), 2, 30);
    CHECK(f.field(0x6A54) == 10u);
    CHECK(f.field(0x349C) == 20u);
    CHECK(f.field(0x34A0) == 30u);
    pg::increment_tally(f.self(), 0);
    pg::increment_tally(f.self(), 1);
    pg::increment_tally(f.self(), 2);
    CHECK(pg::tally(f.self(), 0) == 11u);
    CHECK(pg::tally(f.self(), 1) == 21u);
    CHECK(pg::tally(f.self(), 2) == 31u);
    const pg::Progress before = f.progress();
    pg::set_tally(f.self(), 3, 99);
    pg::increment_tally(f.self(), 3);
    pg::clear_tally(f.self(), 3);
    pg::set_tally(f.self(), 0xFFFFFFFFu, 99);
    CHECK(std::memcmp(&before, &f.progress(), sizeof before) == 0);
    CHECK(pg::tally(f.self(), 3) == 0u);
    pg::clear_tally(f.self(), 1);
    CHECK(f.field(0x349C) == 0u);
    CHECK(f.field(0x34A0) == 31u);
    pg::clear_tally(f.self(), 0);
    pg::clear_tally(f.self(), 2);
    CHECK(f.field(0x6A54) == 0u);
    CHECK(f.field(0x34A0) == 0u);
}

TEST_CASE("progress: spot maps: [half][row][column] at +0x6F58 and +0x6FF8, the index unchecked") {
    ProgressFixture f;
    pg::set_spot_map(f.self(), 2, 3, 0x111, 1);
    CHECK(f.progress().spot_map[1][2][3] == 0x111u);
    CHECK(f.field(0x6F58 + (5 * (2 + 4 * 1) + 3) * 4) == 0x111u);
    CHECK(pg::spot_map(f.self(), 2, 3, 1) == 0x111u);
    CHECK(pg::spot_map(f.self(), 2, 3, 0) == 0u);
    pg::set_spot_map_value(f.self(), 0, 4, 0x222, 0);
    CHECK(f.progress().spot_map_values[0][0][4] == 0x222u);
    CHECK(pg::spot_map_value(f.self(), 0, 4, 0) == 0x222u);
    // Column 5 is the next row's column 0, half 2 is spot_map_values' first half.
    pg::set_spot_map(f.self(), 0, 5, 0x333, 0);
    CHECK(f.progress().spot_map[0][1][0] == 0x333u);
    CHECK(pg::spot_map(f.self(), 0, 0, 2) == f.progress().spot_map_values[0][0][0]);
    pg::set_spot_map_value(f.self(), 3, 4, 0x444, 1);
    CHECK(f.progress().spot_map_values[1][3][4] == 0x444u);
    // A row of -1 wraps the index below the table: spot_map[0][0][4] is 5 * (-1) + 9.
    pg::set_spot_map(f.self(), 0xFFFFFFFFu, 9, 0x555, 0);
    CHECK(f.progress().spot_map[0][0][4] == 0x555u);
    CHECK(pg::spot_map_value(f.self(), 0xFFFFFFFFu, 5, 0) == f.field(0x6FF8));
}
