// The text printer's measuring (game/src/text/printer_measure.cpp): a single-byte character's width, and a text's
// width. Both return the x87's unrounded result (spec M10-D6), so the expected values are doubles' bits, worked by hand
// (text_fixture.h has the fonts: cells 26 and 21 wide, the 0.76 narrowing at 0x001CA480).
#include <doctest/doctest.h>

#include <cstdint>

#include "text_fixture.h"

namespace tx = game::text;
using test_support::double_bits;
using test_support::float_bits;
using test_support::TextFixture;

TEST_CASE("text: single_byte_width is the glyph's width, or the cell's, times the layer's scale and 0.76") {
    TextFixture f;
    tx::TextPrinter& p = f.printer();
    CHECK(double_bits(tx::single_byte_width(&p, 'B')) == 0x401FEB8518000000);   // 7 * 1.5 * 0.76
    CHECK(double_bits(tx::single_byte_width(&p, 'D')) == 0x4037F0A3D2000000);   // 21 * 1.5 * 0.76 (no position)
    // A space is not in the table, and its code (32) is not below the page count, so: the cell.
    CHECK(double_bits(tx::single_byte_width(&p, ' ')) == 0x4037F0A3D2000000);
    // Layer 0's scale (3).
    p.layer = 0;
    CHECK(double_bits(tx::single_byte_width(&p, 'B')) == 0x402FEB8518000000);   // 7 * 3 * 0.76
}

TEST_CASE("text: single_byte_width uses the cell when the glyph's page is past the font's") {
    TextFixture f;
    f.font(1).pages = 0;
    CHECK(double_bits(tx::single_byte_width(&f.printer(), 'B')) == 0x4037F0A3D2000000);
}

TEST_CASE("text: single_byte_width of a character the table lacks compares its code with the page count") {
    // Not found, the original compares the code itself with the page count, and then reads entry -1.
    TextFixture f;
    f.single_byte(-1) = tx::SingleByteGlyph{0, 0, 5, 9};
    CHECK(double_bits(tx::single_byte_width(&f.printer(), 0x01)) == 0x4024851EB4000000);   // 9 * 1.5 * 0.76
    f.single_byte(-1).x = -1;
    CHECK(double_bits(tx::single_byte_width(&f.printer(), 0x01)) == 0x4037F0A3D2000000);
    // A start of -1 ('!' - 1 = ' ') counts as no cell, whatever the code.
    f.single_byte(-1).x = 5;
    f.font(1).pages = 100;
    CHECK(double_bits(tx::single_byte_width(&f.printer(), ' ')) == 0x4037F0A3D2000000);
}

TEST_CASE("text: measure adds the glyphs' widths less the gaps, skips codes, and scales the total") {
    TextFixture f;
    tx::TextPrinter& p = f.printer();
    // '#' (a cell), "$c5" (a colour code: skipped), 'B' (7 wide), a double-byte character (26, less 2), ' ' (21 * 0.76,
    // unscaled), "$x" (skipped), '#'. Each step rounds the total to float: ((width + total) - gap).
    const uint8_t* text = f.text("D$c5B\x88\xA4 $xD");
    SUBCASE("on layer 0, whose scale is 1 while it measures") {
        p.layer = 0;
        CHECK(double_bits(tx::measure(&p, 0.3f, text)) == 0x40325C28F2A3D700);
    }
    SUBCASE("on layer 1, whose scale (1.5) still applies") {
        CHECK(double_bits(tx::measure(&p, 0.3f, text)) == 0x4037F22D1CC39580);
    }
    // Layer 0's scale is put back, bit for bit.
    CHECK(float_bits(p.scale[0].x) == float_bits(3.0f));
    CHECK(float_bits(p.scale[0].y) == float_bits(5.0f));
    CHECK(float_bits(p.scale[1].x) == float_bits(1.5f));
}

TEST_CASE("text: measure restores layer 0's scale even when it is not a number") {
    TextFixture f;
    tx::TextPrinter& p = f.printer();
    f.at<uint32_t>(TextFixture::kPrinter + 0x4B100) = 0x7FA00001;   // a signalling NaN's bits
    f.at<uint32_t>(TextFixture::kPrinter + 0x4B104) = 0xFFC00002;
    p.layer = 0;
    CHECK(tx::measure(&p, 1.0f, f.text("")) == 0.0);
    CHECK(f.dword(TextFixture::kPrinter + 0x4B100) == 0x7FA00001);
    CHECK(f.dword(TextFixture::kPrinter + 0x4B104) == 0xFFC00002);
}

TEST_CASE("text: measure takes a lead byte from 0x80 to 0x9F with the byte after it") {
    TextFixture f;
    f.printer().layer = 0;
    // 0x9F 'A': a double-byte character; 0xA0 is a single byte (not in the table: the cell).
    CHECK(double_bits(tx::measure(&f.printer(), 0.3f, f.text("\x9F" "A\xA0"))) == 0x40259374C1958100);
}

TEST_CASE("text: measure's '$' skips the byte after it even when that byte ends the text") {
    TextFixture f;
    f.printer().layer = 0;
    // "$", the terminator, then "D" and a second terminator: the original reads on past the first.
    const uint8_t* text = f.text("$");
    f.text("D", 2);
    CHECK(double_bits(tx::measure(&f.printer(), 0.3f, text)) == 0x400CB4396CBC6A80);
}
