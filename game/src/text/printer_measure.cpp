// The text printer's measuring (game/src/text/text.h): how wide a single-byte character and a whole text are drawn.
// The results are what the original leaves in ST0, unrounded (spec M10-D6): every caller of 0x0003D750 uses it with
// FMUL, FSUBR or FSTP.
#include <cstring>

#include "game/global.h"
#include "text/printer_memory.h"
#include "text/text.h"

namespace game::text {

// 0x0003D2D0 (thiscall, RET 4). The search starts from the table's first ASCII character for every code (no kana
// split). Found, the glyph number gives the page (EAX) and the cell (ESI); not found, EAX is the code itself and ESI
// the start, and the original goes on to read entry -1 of the table. The glyph's own width is used when the page is
// below the page count, the cell is not -1 and the glyph has a position; otherwise the cell's width.
double single_byte_width(TextPrinter* self, uint32_t character) {
    const Font& font = detail::font(kSingleByteFont);
    int32_t cell = int32_t(uint32_t(uint16_t(character)) - global<uint16_t>(kFirstAscii));
    const int32_t entry = find_single_byte(cell, character);
    int32_t page = int32_t(character);
    if (entry != -1) {
        const int32_t number = int32_t(detail::single_byte_glyph(entry).cell) - 1;
        page = number / font.cells_per_page;
        cell = number % font.cells_per_page;
    }
    const double narrow = double(global<float>(kNarrow));
    if (page < font.pages && cell != -1 && detail::single_byte_glyph(entry).x != -1) {
        const int16_t width = detail::single_byte_glyph(entry).width;
        return double(width) * double(detail::scale_of(self, self->layer).x) * narrow;
    }
    return double(font.cell_width) * double(detail::scale_of(self, self->layer).x) * narrow;
}

// 0x0003D680 (thiscall, RET 8: the scale, then the text). Layer 0's scale (+0x4B100, not the current layer's) is set
// to 1 while it measures and put back after, as dwords. The total is a float, and each step rounds it:
//   a lead byte 0x80-0x9F: the byte after it is skipped, total = (font 0's cell width + total) - 2;
//   '$': the byte after it is skipped, and the one after that too when it is 'c' (a colour code: "$c5"), even past
//        the end of the text;
//   ' ': total = (font 1's cell width * 0.76 + total) - 4;
//   any other byte: total = (single_byte_width + total) - 4.
// The result is the total times the scale.
double measure(TextPrinter* self, float scale, const uint8_t* text) {
    uint32_t saved[2];
    std::memcpy(saved, &self->scale[0], sizeof saved);
    detail::set_bits(self->scale[0].x, detail::kOneBits);
    detail::set_bits(self->scale[0].y, detail::kOneBits);

    float total = 0.0f;
    const uint8_t* p = text;
    for (uint8_t c = *p; c != 0; c = *p) {
        ++p;
        if (c >= 0x80 && c < 0xA0) {
            ++p;
            total = float(double(detail::font(kDoubleByteFont).cell_width) + double(total) -
                          double(global<float>(kDoubleByteGap)));
        } else if (c == '$') {
            const uint8_t next = *p;
            ++p;
            if (next == 'c') ++p;
        } else {
            const double width = c == ' ' ? double(detail::font(kSingleByteFont).cell_width) *
                                                double(global<float>(kNarrow))
                                          : single_byte_width(self, c);
            total = float(width + double(total) - double(global<float>(kSingleByteGap)));
        }
    }

    const double result = double(total) * double(scale);
    std::memcpy(&self->scale[0], saved, sizeof saved);
    return result;
}

// 0x0003D750 (cdecl): measure on the game's printer; without it, the 0.0 the original stored in its local dword and
// loads (FLD [ESP]).
double measure_in_game(float scale, const uint8_t* text) {
    TextPrinter* printer = detail::game_printer();
    if (printer == nullptr) return 0.0;
    return measure(printer, scale, text);
}

}  // namespace game::text
