// The text printer's glyph layout (game/src/text/printer_layout.cpp): adding double-byte and single-byte glyphs to
// the current layer's lists, and laying out one character into a caller's glyph. The expected floats are worked by
// hand at the x87's 53 bits (text_fixture.h has the fonts); where the original rounds a value to float before using it
// again, or uses it unrounded, the numbers are chosen so that the other choice gives other bits.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "text_fixture.h"

namespace tx = game::text;
using test_support::float_bits;
using test_support::TextFixture;

namespace {

constexpr uint32_t kOneBits = 0x3F800000;

// The glyph's fields as bits, in record order.
struct GlyphBits {
    uint32_t font, page, x, y, width, height, u0, v0, u1, v1, depth, colour;
};
GlyphBits bits_of(const tx::Glyph& g) {
    GlyphBits b;
    static_assert(sizeof b == sizeof g, "twelve dwords");
    std::memcpy(&b, &g, sizeof b);
    return b;
}
void check_glyph(const tx::Glyph& g, const GlyphBits& want) {
    const GlyphBits got = bits_of(g);
    CHECK(got.font == want.font);
    CHECK(got.page == want.page);
    CHECK(got.x == want.x);
    CHECK(got.y == want.y);
    CHECK(got.width == want.width);
    CHECK(got.height == want.height);
    CHECK(got.u0 == want.u0);
    CHECK(got.v0 == want.v0);
    CHECK(got.u1 == want.u1);
    CHECK(got.v1 == want.v1);
    CHECK(got.depth == want.depth);
    CHECK(got.colour == want.colour);
}

// Layer 1's pen, depth and colour (text_fixture.h).
constexpr uint32_t kPenX = 0x42C90000, kPenY = 0x43484000;   // 100.5, 200.25
constexpr uint32_t kDepth = 0x3FC00000, kColour = 0x11223344;

}  // namespace

TEST_CASE("text: add_double_byte_glyph lays out a kanji at the pen and counts it on its page") {
    TextFixture f;
    f.list(1, 0).counts[1] = 7;
    tx::add_double_byte_glyph(&f.printer(), 0x88FE);   // kanji 110: page 1, cell 46: row 5, column 6
    CHECK(f.list(1, 0).counts[1] == 8);
    // width 26 * 1.5, height 30 * 2.5; u0 = 6 * 0.1 and v0 = 5 * 0.3, each rounded to float before the step is added
    // to it again (0x3F333333 and 0x3FE66667 if the unrounded products were used).
    check_glyph(f.list(1, 0).glyphs[1][7], {0, 1, kPenX, kPenY, 0x421C0000, 0x42960000, 0x3F19999A, 0x3FC00000,
                                            0x3F333334, 0x3FE66666, kDepth, kColour});
    CHECK(f.list(0, 0).counts[1] == 0);
    CHECK(f.list(1, 1).counts[1] == 0);
}

TEST_CASE("text: add_double_byte_glyph finds kana, letters and symbols by kind") {
    TextFixture f;
    tx::add_double_byte_glyph(&f.printer(), 0x82A1);   // hiragana: entry 121, page 1, cell 57: row 7, column 1
    CHECK(f.list(1, 0).counts[1] == 1);
    check_glyph(f.list(1, 0).glyphs[1][0], {0, 1, kPenX, kPenY, 0x421C0000, 0x42960000, 0x3DCCCCCD, 0x40066667,
                                            0x3E4CCCCD, 0x4019999A, kDepth, kColour});
}

TEST_CASE("text: add_double_byte_glyph draws a blank cell on page 0 for what it cannot place") {
    const GlyphBits blank = {0, 0, kPenX, kPenY, 0x421C0000, 0x42960000, 0, 0, kOneBits, kOneBits, kDepth, kColour};
    SUBCASE("a page past the font's") {
        TextFixture f;
        tx::add_double_byte_glyph(&f.printer(), 0x817C);   // symbol: entry 192, page 3 of 3
        CHECK(f.list(1, 0).counts[0] == 1);
        check_glyph(f.list(1, 0).glyphs[0][0], blank);
    }
    SUBCASE("a kanji not in the table") {
        TextFixture f;
        f.list(1, 0).counts[0] = 4;
        tx::add_double_byte_glyph(&f.printer(), 0x8A00);
        CHECK(f.list(1, 0).counts[0] == 5);
        check_glyph(f.list(1, 0).glyphs[0][4], blank);
    }
    SUBCASE("a code below every kind") {
        TextFixture f;
        tx::add_double_byte_glyph(&f.printer(), 0x8000);
        CHECK(f.list(1, 0).counts[0] == 1);
        check_glyph(f.list(1, 0).glyphs[0][0], blank);
    }
}

TEST_CASE("text: a page takes glyphs while its count is below 319") {
    TextFixture f;
    f.list(1, 0).counts[1] = 318;
    tx::add_double_byte_glyph(&f.printer(), 0x88FE);
    CHECK(f.list(1, 0).counts[1] == 319);
    CHECK(f.list(1, 0).glyphs[1][318].colour == kColour);
    f.list(1, 0).glyphs[1][318].colour = 0;
    tx::add_double_byte_glyph(&f.printer(), 0x88FE);
    CHECK(f.list(1, 0).counts[1] == 319);
    CHECK(f.list(1, 0).glyphs[1][318].colour == 0);
}

TEST_CASE("text: add_double_byte_glyph uses the current layer's lists and settings") {
    TextFixture f;
    f.printer().layer = 0;
    tx::add_double_byte_glyph(&f.printer(), 0x88FE);
    CHECK(f.list(0, 0).counts[1] == 1);
    CHECK(f.list(1, 0).counts[1] == 0);
    // width 26 * 3, height 30 * 5; pen (1, 2); layer 0's depth and colour
    check_glyph(f.list(0, 0).glyphs[1][0], {0, 1, kOneBits, 0x40000000, 0x429C0000, 0x43160000, 0x3F19999A,
                                            0x3FC00000, 0x3F333334, 0x3FE66666, 0x40000000, 0xAABBCCDD});
}

TEST_CASE("text: add_single_byte_glyph lays out a glyph with its own position and width, and returns its width") {
    TextFixture f;
    // 'B': entry 33, cell 34: page 0, row 5, column 3; x 1 and width 7 in a 352-texel page.
    const float width = tx::add_single_byte_glyph(&f.printer(), 'B');
    CHECK(f.list(1, 1).counts[0] == 1);
    // width 7 * 1.5 * 0.76, height 34 * 2.5 * 0.76; u0 = 1/352, u1 = float(7/352) + 1/352 (the second unrounded:
    // 0x3CBA2E8C otherwise); v1 = 5 * 0.3 + 0.3 unrounded (0x3FE66666 from the stored v0).
    check_glyph(f.list(1, 1).glyphs[0][0], {1, 0, kPenX, kPenY, 0x40FF5C29, 0x42813333, 0x3B3A2E8C, 0x3FC00000,
                                            0x3CBA2E8B, 0x3FE66667, kDepth, kColour});
    CHECK(float_bits(width) == 0x40FF5C29);
}

TEST_CASE("text: add_single_byte_glyph lays out a whole cell when the glyph has no position") {
    TextFixture f;
    // 'D': entry 35, cell 36: row 5, column 5. u1 = 5 * 0.07 + 0.07 unrounded (0x3ED70A3D from the stored u0).
    const float width = tx::add_single_byte_glyph(&f.printer(), 'D');
    check_glyph(f.list(1, 1).glyphs[0][0], {1, 0, kPenX, kPenY, 0x41BF851F, 0x42813333, 0x3EB33333, 0x3FC00000,
                                            0x3ED70A3E, 0x3FE66667, kDepth, kColour});
    CHECK(float_bits(width) == 0x41BF851F);
}

TEST_CASE("text: add_single_byte_glyph finds half-width kana from the kana's first index") {
    TextFixture f;
    // 0xA3: start 0xA3 - 0xA1 + 89 = 91, cell 92: page 1, cell 43: row 7, column 1.
    tx::add_single_byte_glyph(&f.printer(), 0xA3);
    CHECK(f.list(1, 1).counts[1] == 1);
    check_glyph(f.list(1, 1).glyphs[1][0], {1, 1, kPenX, kPenY, 0x41BF851F, 0x42813333, 0x3D8F5C29, 0x40066667,
                                            0x3E0F5C29, 0x4019999A, kDepth, kColour});
}

TEST_CASE("text: add_single_byte_glyph draws a blank cell for a space and for a page past the font's") {
    // The blank's texture rectangle is (0, 1) to (0, 1): +0x18 and +0x20 are 0, +0x1C and +0x24 are 1.
    const GlyphBits blank = {1, 0, kPenX, kPenY, 0x41BF851F, 0x42813333, 0, kOneBits, 0, kOneBits, kDepth, kColour};
    SUBCASE("a space: its start is -1 and it is not in the table") {
        TextFixture f;
        const float width = tx::add_single_byte_glyph(&f.printer(), ' ');
        CHECK(f.list(1, 1).counts[0] == 1);
        check_glyph(f.list(1, 1).glyphs[0][0], blank);
        CHECK(float_bits(width) == 0x41BF851F);
    }
    SUBCASE("0xD8: entry 144, page 3 of 3") {
        TextFixture f;
        tx::add_single_byte_glyph(&f.printer(), 0xD8);
        CHECK(f.list(1, 1).counts[0] == 1);
        check_glyph(f.list(1, 1).glyphs[0][0], blank);
    }
}

TEST_CASE("text: add_single_byte_glyph on a full page writes nothing and returns the constant at 0x001C43D0") {
    TextFixture f;
    f.list(1, 1).counts[0] = 319;
    f.at<float>(tx::kZero) = -7.5f;   // 0.0 in the game: the value it loaded on entry
    CHECK(tx::add_single_byte_glyph(&f.printer(), 'B') == -7.5f);
    CHECK(f.list(1, 1).counts[0] == 319);
    CHECK(f.list(1, 1).glyphs[0][0].colour == 0);
}

TEST_CASE("text: layout_glyph lays out one single-byte character into the caller's glyph") {
    TextFixture f;
    tx::Glyph& out = f.at<tx::Glyph>(TextFixture::kSpare + 0x100);
    std::memset(&out, 0xEE, sizeof out);
    const uint32_t kept = 0xEEEEEEEE;
    SUBCASE("'B': its own width, scaled by the layer; the height and the rest are not scaled") {
        tx::layout_glyph(&f.printer(), f.text("B"), &out);
        check_glyph(out, {1, 0, kept, kept, 0x40FF5C29, 0x41CEB852, 0x3B3A2E8C, 0x3FC00000, 0x3CBA2E8B, 0x3FE66667,
                          kept, kept});
    }
    SUBCASE("'D': a whole cell, not scaled") {
        tx::layout_glyph(&f.printer(), f.text("D"), &out);
        check_glyph(out, {1, 0, kept, kept, 0x417F5C29, 0x41CEB852, 0x3EB33333, 0x3FC00000, 0x3ED70A3E, 0x3FE66667,
                          kept, kept});
    }
    SUBCASE("a space: blank") {
        tx::layout_glyph(&f.printer(), f.text(" "), &out);
        check_glyph(out, {1, 0, kept, kept, 0x417F5C29, 0x41CEB852, 0, kOneBits, 0, kOneBits, kept, kept});
    }
    SUBCASE("an empty text: nothing") {
        tx::layout_glyph(&f.printer(), f.text(""), &out);
        check_glyph(out, {kept, kept, kept, kept, kept, kept, kept, kept, kept, kept, kept, kept});
    }
    SUBCASE("only the first character counts") {
        tx::layout_glyph(&f.printer(), f.text("DB"), &out);
        CHECK(float_bits(out.width) == 0x417F5C29);
    }
}

TEST_CASE("text: layout_glyph of a character the table lacks reads the entry before the table") {
    // '|' starts at entry 91 and is not found. The original then reads entry -1 (0x001F8638), with the text's address
    // as the column and the printer's as the row: the stack slots it would have stored them in hold its argument and
    // the ECX it pushed.
    TextFixture f;
    tx::Glyph& out = f.at<tx::Glyph>(TextFixture::kSpare + 0x100);
    tx::SingleByteGlyph& before = f.single_byte(-1);
    SUBCASE("with a position: x 5, width 7") {
        before = tx::SingleByteGlyph{0, 0, 5, 7};
        tx::layout_glyph(&f.printer(), f.text("|"), &out);   // the text is at 0x002F0000, the printer at 0x00300000
        check_glyph(out, {1, 0, 0, 0, 0x40FF5C29, 0x41CEB852, 0x3C68BA2F, 0x49666667, 0x3D0BA2E9, 0x4966666C, 0, 0});
    }
    SUBCASE("without one") {
        before = tx::SingleByteGlyph{0, 0, -1, -1};
        tx::layout_glyph(&f.printer(), f.text("|"), &out);
        check_glyph(out, {1, 0, 0, 0, 0x417F5C29, 0x41CEB852, 0x48528F5C, 0x49666667, 0x48528F61, 0x4966666C, 0, 0});
    }
}

TEST_CASE("text: layout_glyph lays out a double-byte character in font 0") {
    TextFixture f;
    tx::Glyph& out = f.at<tx::Glyph>(TextFixture::kSpare + 0x100);
    std::memset(&out, 0xEE, sizeof out);
    const uint32_t kept = 0xEEEEEEEE;
    SUBCASE("a kanji: the cell's size, unscaled") {
        tx::layout_glyph(&f.printer(), f.text("\x88\xFE"), &out);
        check_glyph(out, {0, 1, kept, kept, 0x41D00000, 0x41F00000, 0x3F19999A, 0x3FC00000, 0x3F333334, 0x3FE66666,
                          kept, kept});
    }
    SUBCASE("hiragana, by kind") {
        tx::layout_glyph(&f.printer(), f.text("\x82\xA1"), &out);
        check_glyph(out, {0, 1, kept, kept, 0x41D00000, 0x41F00000, 0x3DCCCCCD, 0x40066667, 0x3E4CCCCD, 0x4019999A,
                          kept, kept});
    }
    SUBCASE("not in the table: blank, on page 0") {
        tx::layout_glyph(&f.printer(), f.text("\x8A\x01"), &out);
        check_glyph(out, {0, 0, kept, kept, 0x41D00000, 0x41F00000, 0, 0, kOneBits, kOneBits, kept, kept});
    }
    SUBCASE("below every kind") {
        tx::layout_glyph(&f.printer(), f.text("\x80\x41"), &out);
        check_glyph(out, {0, 0, kept, kept, 0x41D00000, 0x41F00000, 0, 0, kOneBits, kOneBits, kept, kept});
    }
    SUBCASE("a page past the font's") {
        tx::layout_glyph(&f.printer(), f.text("\x81\x7C"), &out);
        check_glyph(out, {0, 0, kept, kept, 0x41D00000, 0x41F00000, 0, 0, kOneBits, kOneBits, kept, kept});
    }
}
