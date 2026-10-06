// The text printer's character lookups and its colour codes (game/src/text/printer_codes.cpp,
// printer_colour.cpp), on the test's own tables (text_fixture.h).
#include <doctest/doctest.h>

#include <cstdint>

#include "text_fixture.h"

namespace tx = game::text;
using test_support::TextFixture;

TEST_CASE("text: double_byte_kind compares the code's low word with the five bounds in turn") {
    TextFixture f;
    CHECK(tx::double_byte_kind(0x80FF) == -1);
    CHECK(tx::double_byte_kind(0x8100) == 0);
    CHECK(tx::double_byte_kind(0x823F) == 0);
    CHECK(tx::double_byte_kind(0x8240) == 1);
    CHECK(tx::double_byte_kind(0x829E) == 1);
    CHECK(tx::double_byte_kind(0x829F) == 2);
    CHECK(tx::double_byte_kind(0x833F) == 2);
    CHECK(tx::double_byte_kind(0x8340) == 3);
    CHECK(tx::double_byte_kind(0x888F) == 3);
    CHECK(tx::double_byte_kind(0x8890) == 4);
    CHECK(tx::double_byte_kind(0xFFFF) == 4);
    // Only the low word counts (MOV AX,[ESP+4]), and the bounds are unsigned.
    CHECK(tx::double_byte_kind(0xABCD8240) == 1);
    CHECK(tx::double_byte_kind(0x000080FF) == -1);
}

TEST_CASE("text: find_double_byte searches its kind's part of the table") {
    TextFixture f;
    // Kind 2 is entries 120-123 (from the start of kind 2 to the start of kind 3).
    CHECK(tx::find_double_byte(2, 0x82A1) == 121);
    CHECK(tx::find_double_byte(2, 0x82A3) == 123);
    CHECK(tx::find_double_byte(2, 0x8340) == -1);   // entry 124 is kind 3's
    // Kind 3 is 124-127, kind 1 128-131, kind 0 from 132 to 0x56E.
    CHECK(tx::find_double_byte(3, 0x8343) == 127);
    CHECK(tx::find_double_byte(1, 0x8250) == 128);
    CHECK(tx::find_double_byte(1, 0x8254) == -1);
    CHECK(tx::find_double_byte(0, 0x8140 + 60) == 192);
    CHECK(tx::find_double_byte(0, 0x7777) == -1);
    // The code's upper word is ignored in the comparison.
    CHECK(tx::find_double_byte(2, 0x123482A2) == 122);
}

TEST_CASE("text: find_double_byte's other kinds take the count from the code and the start after kind 3's") {
    TextFixture f;
    // Kind 4: the start is the dword after the four (150), the count the code itself.
    f.double_byte(152).code = 3;
    CHECK(tx::find_double_byte(4, 3) == 152);   // searches 150, 151, 152
    f.double_byte(152).code = 2;
    f.double_byte(151).code = 0x9999;
    CHECK(tx::find_double_byte(4, 2) == -1);    // searches 150 and 151 only
    // A count that is not positive finds nothing: kind 1's count is kind 0's start minus kind 1's.
    f.at<int32_t>(tx::kKindStarts) = 100;
    CHECK(tx::find_double_byte(1, 0x8250) == -1);
}

TEST_CASE("text: find_kanji searches the table's first entries, as many as kind 2's start") {
    TextFixture f;
    CHECK(tx::find_kanji(0x8890) == 0);
    CHECK(tx::find_kanji(0x88FE) == 110);
    CHECK(tx::find_kanji(0x8907) == 119);
    CHECK(tx::find_kanji(0x82A0) == -1);   // entry 120: past the kanji
    CHECK(tx::find_kanji(0xFFFF8891) == 1);
    f.at<int32_t>(tx::kKanjiCount) = 0;
    CHECK(tx::find_kanji(0x8890) == -1);
}

TEST_CASE("text: find_single_byte searches outward from the start, forward first at each distance") {
    TextFixture f;
    CHECK(tx::find_single_byte(0x41 - 0x21, 'A') == 32);
    CHECK(tx::find_single_byte(30, 'A') == 32);    // 2 forward
    CHECK(tx::find_single_byte(35, 'A') == 32);    // 3 back
    f.single_byte(28).code = 'A';
    CHECK(tx::find_single_byte(30, 'A') == 32);    // 2 forward wins over 2 back
    CHECK(tx::find_single_byte(29, 'A') == 28);    // 1 back is nearer
    CHECK(tx::find_single_byte(30, 0x12340041) == 32);   // the low word
    CHECK(tx::find_single_byte(10, '~') == -1);   // the table's ASCII ends at 'y'
    // Going back stops above entry 0; going forward stops below 0x9C.
    f.single_byte(0).code = '~';
    CHECK(tx::find_single_byte(5, '~') == -1);
    CHECK(tx::find_single_byte(0, '~') == 0);
    f.at<uint16_t>(tx::kSingleByteGlyphs + 0x9C * 8) = '|';   // the entry after the table's last
    CHECK(tx::find_single_byte(0x9B, '|') == -1);
    // A negative start looks before the table, as the original's addresses do.
    f.at<uint16_t>(tx::kSingleByteGlyphs - 2 * 8) = '}';
    CHECK(tx::find_single_byte(-3, '}') == -2);
}

TEST_CASE("text: set_colour puts the layer's alpha over one of eight colours, white for any other code") {
    TextFixture f;
    tx::TextPrinter& p = f.printer();
    const uint32_t want[8] = {0x80000000, 0x80FFFFFF, 0x80FF0000, 0x8000FF00,
                              0x800000FF, 0x80FFFF00, 0x80FF00FF, 0x8000FFFF};
    for (uint32_t code = 0; code < 8; ++code) {
        tx::set_colour(&p, code);
        CHECK(p.colour[1] == want[code]);
    }
    tx::set_colour(&p, 8);
    CHECK(p.colour[1] == 0x80FFFFFF);
    tx::set_colour(&p, 0xFFFFFFFE);   // '.' - '0': unsigned, so above 7
    CHECK(p.colour[1] == 0x80FFFFFF);
    CHECK(p.colour[0] == 0xAABBCCDD);

    // Layer 0, and an alpha whose bits above 8 fall off the shift.
    p.layer = 0;
    p.alpha[0] = 0x1C3;
    tx::set_colour(&p, 2);
    CHECK(p.colour[0] == 0xC3FF0000);
    CHECK(p.colour[1] == 0x80FFFFFF);
}
