// Printing text (game/src/text/printer_text.cpp): print_spots_left (0x0003CE10), print_text (0x0003CF20), print
// (0x0003D170) and print_in_game (0x0003D5D0), on the text fixture (text_fixture.h: layer 1 current, scale (1.5, 2.5),
// pen (100.5, 200.25); font 0's cells 26 x 30, font 1's 21 x 34) with a C-locale ctype table for _atol, the progress
// object's recent spots, the language, and a task table of the test's own.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "crt/atol.h"
#include "progress/progress.h"
#include "task/task.h"
#include "text_fixture.h"

namespace tx = game::text;
using test_support::float_bits;
using test_support::TextFixture;

namespace {

class PrintFixture : public TextFixture {
  public:
    static constexpr xmem::GuestAddr kCtype = 0x00240000;   // a ctype table of 2-byte entries
    static constexpr xmem::GuestAddr kTable = 0x00230000;   // the task table (the manager's tasks at +0x98)

    PrintFixture() {
        at<uint32_t>(game::crt::kCtypeTable) = kCtype;
        at<uint32_t>(game::crt::kMbCurMax) = 1;
        for (uint32_t c : {0x09u, 0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x20u}) at<uint16_t>(kCtype + c * 2) = 0x08;
        at<float>(tx::kSpaceWidth) = 0.532f;
        at<uint32_t>(tx::kLanguage) = 0;
        at<uint32_t>(game::task::kManagerPointer) = kTable;
        at<uint32_t>(kTable + 0x98 + 4 * uint32_t(tx::kTextPrinterTask)) = kPrinter;
        printer().line_start[0] = 7.0f;
        printer().line_start[1] = 12.5f;
    }
    // Sets `count` bits of the progress object's spots done recently (0x00039FD0 counts them).
    void set_recent_spots(uint32_t count) {
        game::progress::Progress& p = at<game::progress::Progress>(game::progress::kProgress);
        for (uint32_t i = 0; i < 8; ++i) p.spots_done_recently[i] = 0;
        for (uint32_t i = 0; i < count; ++i) p.spots_done_recently[i / 32] |= 1u << (i % 32);
    }
    tx::Vector2& pen(uint32_t layer = 1) { return printer().pen[layer]; }
    uint32_t count(uint32_t font, uint32_t page = 0, uint32_t layer = 1) { return list(layer, font).counts[page]; }
    tx::Glyph& glyph(uint32_t font, uint32_t index, uint32_t page = 0, uint32_t layer = 1) {
        return list(layer, font).glyphs[page][index];
    }
    uint32_t address_of(const uint8_t* text) { return xmem::guest(text); }
};

// font 1's whole-cell glyph width at scale 1.5: float(21 * 1.5 * 0.76f), computed in double.
constexpr float kSingleWidth = 23.940000534057617f;

}  // namespace

TEST_CASE("text: print_text of an empty text changes nothing and returns EAX on entry, the text's address") {
    PrintFixture f;
    const uint8_t* text = f.text("", 0x1234);
    CHECK(tx::print_text(&f.printer(), text) == ((TextFixture::kSpare + 0x1234) & 0xFFFFFF00u));
    CHECK(f.pen().x == 100.5f);
    CHECK(f.count(1) == 0u);
}

TEST_CASE("text: print_text lays out a single-byte character and moves the pen by its width less 4 * scale") {
    PrintFixture f;
    CHECK(tx::print_text(&f.printer(), f.text("A")) == 0u);   // EAX: the layer (1), its low byte cleared
    REQUIRE(f.count(1) == 1u);
    CHECK(f.glyph(1, 0).font == 1u);
    CHECK(f.glyph(1, 0).x == 100.5f);   // laid out at the pen before it moved
    CHECK(f.glyph(1, 0).width == kSingleWidth);
    // float(23.94f + 100.5), then float(that - 1.5 * 4.0): 124.44000244140625, then 118.44000244140625.
    CHECK(float_bits(f.pen().x) == 0x42ECE148u);
    CHECK(f.pen().y == 200.25f);
    CHECK(f.count(0) == 0u);
}

TEST_CASE("text: print_text lays out a Shift-JIS pair from font 0 and moves the pen by 26 * scale less 2 * scale") {
    PrintFixture f;
    f.pen().x = 0.1f;
    CHECK(tx::print_text(&f.printer(), f.text("\x88\x91")) == 0u);
    REQUIRE(f.count(0) == 1u);
    CHECK(f.glyph(0, 0).font == 0u);
    CHECK(f.glyph(0, 0).u0 == float(1 * 0.1f));   // 0x8891 is table entry 1: row 0, column 1
    // float(26 * 1.5 + 0.1f) = 39.1f, then float(39.1f - (1.5 + 1.5)).
    CHECK(f.pen().x == float(double(float(39.0 + double(0.1f))) - 3.0));
    CHECK(f.count(1) == 0u);
}

TEST_CASE("text: print_text moves the pen for a full-width space (0x8140) without a glyph") {
    PrintFixture f;
    tx::print_text(&f.printer(), f.text("\x81\x40"));
    CHECK(f.count(0) == 0u);
    CHECK(f.pen().x == 136.5f);   // 100.5 + 39 - 3
}

TEST_CASE("text: print_text treats only 0x80-0x9F as lead bytes; 0xA0 and above are single-byte characters") {
    PrintFixture f;
    // 0x8041 (below every kind) and 0x9F40 (a kanji the table lacks) are blank glyphs of font 0; 0xA1 is a kana.
    tx::print_text(&f.printer(), f.text("\x80\x41\x9F\x40\xA1"));
    CHECK(f.count(0) == 2u);
    CHECK(f.count(1, 1) == 1u);   // the kana is glyph 89: page 1 of 48-cell pages
}

TEST_CASE("text: print_text moves the pen for a space by font 1's cell width * scale * 0.532") {
    PrintFixture f;
    CHECK(tx::print_text(&f.printer(), f.text(" ")) == 0u);
    CHECK(f.count(1) == 0u);
    CHECK(float_bits(f.pen().x) == 0x42EA8419u);   // float(21 * 1.5 * 0.532f + 100.5) = 117.25800323486328
}

TEST_CASE("text: $$ prints a '$'; an unknown escape, or a byte of 0x80 or above after '$', prints nothing") {
    PrintFixture f;
    tx::print_text(&f.printer(), f.text("$$"));
    REQUIRE(f.count(1) == 1u);
    CHECK(f.glyph(1, 0).u0 == float(double(int32_t(('$' - 0x21) % 6)) * double(0.07f)));   // '$' is entry 3
    CHECK(float_bits(f.pen().x) != float_bits(100.5f));
    PrintFixture g;
    CHECK(tx::print_text(&g.printer(), g.text("$z$#$\x90")) == 0u);   // EAX: the escape byte, cleared
    CHECK(g.count(1) == 0u);
    CHECK(g.count(0) == 0u);
    CHECK(g.pen().x == 100.5f);
}

TEST_CASE("text: $c sets the colour code that follows (0-7), from the layer's alpha") {
    PrintFixture f;
    CHECK(tx::print_text(&f.printer(), f.text("$c3A$c9")) == 0u);
    CHECK(f.glyph(1, 0).colour == 0x8000FF00u);      // code 3, green, with layer 1's alpha 0x80
    CHECK(f.printer().colour[1] == 0x80FFFFFFu);     // code 9: white, as any code above 7
    CHECK(f.printer().colour[0] == 0xAABBCCDDu);
}

TEST_CASE("text: $n puts the pen's x back to the line start and moves y down by font 0's cell height * scale") {
    PrintFixture f;
    // EAX: the printer's address + layer * 8 (LEA EAX,[ESI+EDX*8]), its low byte cleared.
    CHECK(tx::print_text(&f.printer(), f.text("A$n")) == ((TextFixture::kPrinter + 8) & 0xFFFFFF00u));
    CHECK(f.pen().x == 12.5f);
    CHECK(f.pen().y == 275.25f);   // 30 * 2.5 + 200.25
    CHECK(f.pen(0).x == 1.0f);
    CHECK(f.pen(0).y == 2.0f);
}

TEST_CASE("text: $x sets the pen's x to the number in the next three characters (_atol)") {
    PrintFixture f;
    CHECK(tx::print_text(&f.printer(), f.text("$x999")) == 0x300u);   // EAX: _atol's 999, low byte cleared
    CHECK(f.pen().x == 999.0f);
    CHECK(f.count(1) == 0u);
    tx::print_text(&f.printer(), f.text("$x 7a"));   // spaces skipped; the number ends at the 'a'
    CHECK(f.pen().x == 7.0f);
    CHECK(f.count(1) == 0u);                          // the 'a' was one of the three characters
    CHECK(tx::print_text(&f.printer(), f.text("$x-12")) == 0xFFFFFF00u);
    CHECK(f.pen().x == -12.0f);
    // Only three characters are read: the fourth digit is printed. (The original's buffer has a fourth byte it never
    // writes, which the C++ takes as 0: printer_text.cpp.)
    tx::print_text(&f.printer(), f.text("$x1234"));
    CHECK(f.count(1) == 1u);
    CHECK(f.glyph(1, 0).x == 123.0f);
}

TEST_CASE("text: print_spots_left prints the number less the spots done recently, as full-width digits") {
    PrintFixture f;
    f.set_recent_spots(3);
    CHECK(tx::print_spots_left(&f.printer(), f.text("15x")) == 12u);
    CHECK(f.count(0) == 0u);
    // '1' is 0x8250 (entry 128: page 2, cell 0) and '2' 0x8251 (entry 129): font 0 of the fixture has 64 cells a page.
    CHECK(f.count(0, 2) == 2u);
    CHECK(f.glyph(0, 0, 2).x == 100.5f);
    CHECK(f.glyph(0, 1, 2).x == 136.5f);   // 100.5 + 26 * 1.5 - 3
    CHECK(f.pen().x == 172.5f);
}

TEST_CASE("text: print_spots_left leaves out a leading zero, and prints 0 for a negative difference") {
    PrintFixture f;
    f.set_recent_spots(0);
    CHECK(tx::print_spots_left(&f.printer(), f.text("07")) == 7u);
    CHECK(f.count(0, 2) == 0u);   // 0x8256 is not in the fixture's table: one blank glyph on page 0
    CHECK(f.count(0, 0) == 1u);
    CHECK(f.pen().x == 136.5f);
    PrintFixture g;
    g.set_recent_spots(40);
    CHECK(tx::print_spots_left(&g.printer(), g.text("12")) == 0u);   // 12 - 40 < 0
    CHECK(g.count(0, 0) == 1u);                                       // one digit: 0x824F, blank
    CHECK(g.pen().x == 136.5f);
}

TEST_CASE("text: print_spots_left prints font 1 digits when the language is not 0") {
    PrintFixture f;
    f.set_recent_spots(1);
    f.at<uint32_t>(tx::kLanguage) = 0x00010002;   // the code's upper word is the language's: font 1 reads the low word
    CHECK(tx::print_spots_left(&f.printer(), f.text("43")) == 42u);
    REQUIRE(f.count(1) == 2u);
    CHECK(f.count(0) == 0u);
    // '4' is font 1's entry 19 (glyph 19: row 3, column 1), '2' entry 17 (glyph 17: row 2, column 5).
    CHECK(f.glyph(1, 0).u0 == float(1 * double(0.07f)));
    CHECK(f.glyph(1, 1).u0 == float(5 * double(0.07f)));
    CHECK(float_bits(f.glyph(1, 1).x) == 0x42ECE148u);   // after one single-byte advance
}

TEST_CASE("text: $g prints the spots left from the two characters after it, and printing goes on after them") {
    PrintFixture f;
    f.set_recent_spots(2);
    CHECK(tx::print_text(&f.printer(), f.text("$g05A")) == 0u);
    CHECK(f.count(0, 2) == 1u);   // 3: 0x8252, entry 130 (page 2)
    CHECK(f.count(0, 0) == 0u);
    CHECK(f.count(1) == 1u);      // the 'A'
    CHECK(f.glyph(1, 0).x == 136.5f);
}

TEST_CASE("text: print_text reads on past a terminator a lead byte or a '$' consumed, as the original does") {
    PrintFixture f;
    // 0x88 then the terminator (0x8800: a katakana the table lacks, blank), 'A', then '$' and the terminator, 'B'.
    f.write(TextFixture::kSpare, "\x88\0A$\0B\0", 7);
    tx::print_text(&f.printer(), xmem::host<uint8_t>(TextFixture::kSpare));
    CHECK(f.count(0) == 1u);
    CHECK(f.count(1) == 2u);   // 'A' and 'B'
}

TEST_CASE("text: print sets the current layer's pen, line start, depth, colour, alpha and scale, then prints") {
    PrintFixture f;
    const uint8_t* text = f.text("A");
    CHECK(tx::print(&f.printer(), 10.0f, 20.0f, 0.75f, 0x40112233u, 2.0f, 3.0f, text) == 0u);
    CHECK(f.printer().line_start[1] == 10.0f);
    CHECK(f.pen().y == 20.0f);
    CHECK(f.printer().depth[1] == float_bits(0.75f));
    CHECK(f.printer().colour[1] == 0x40112233u);
    CHECK(f.printer().alpha[1] == 0x40u);
    CHECK(f.printer().scale[1].x == 2.0f);
    CHECK(f.printer().scale[1].y == 3.0f);
    REQUIRE(f.count(1) == 1u);
    CHECK(f.glyph(1, 0).x == 10.0f);
    CHECK(f.glyph(1, 0).y == 20.0f);
    CHECK(f.glyph(1, 0).colour == 0x40112233u);
    CHECK(f.glyph(1, 0).width == float(21.0 * 2.0 * double(0.76f)));
    CHECK(f.printer().colour[0] == 0xAABBCCDDu);   // layer 0 is left alone
    CHECK(f.printer().line_start[0] == 7.0f);
    // An empty text: print_text returns EAX on entry, which print loads with the text's address.
    const uint8_t* empty = f.text("", 0x2345);
    CHECK(tx::print(&f.printer(), 1.0f, 2.0f, 0.5f, 0, 1.0f, 1.0f, empty) ==
          ((TextFixture::kSpare + 0x2345) & 0xFFFFFF00u));
}

TEST_CASE("text: print_in_game prints on the game's printer, or returns 0 without the task") {
    PrintFixture f;
    f.printer().layer = 0;
    CHECK(tx::print_in_game(5.0f, 6.0f, 0.5f, 0xFF000000u, 1.0f, 1.0f, f.text("$x300")) == 0x100u);
    CHECK(f.pen(0).x == 300.0f);
    CHECK(f.pen(0).y == 6.0f);
    CHECK(f.printer().line_start[0] == 5.0f);
    f.at<uint32_t>(PrintFixture::kTable + 0x98 + 4 * uint32_t(tx::kTextPrinterTask)) = 0;
    CHECK(tx::print_in_game(9.0f, 9.0f, 0.5f, 0, 1.0f, 1.0f, f.text("A")) == 0u);
    CHECK(f.pen(0).x == 300.0f);
    CHECK(f.count(1, 0, 0) == 0u);
}
