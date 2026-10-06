// The text printer's glyph layout (game/src/text/text.h): a character becomes a glyph record, either appended to the
// current layer's list for its font and page, or written to a caller's record.
//
// The floating point is the original's x87 code at 53-bit precision (spec M9-D6): a product or sum kept on the x87
// stack is a double, and a value stored as a dword is rounded to float there. Where the original stores a texture
// coordinate and then adds the step to the stored float (FLD; FADD [mem]), the float is used; where it keeps the value
// on the stack (FST; FADD), the double is.
#include "game/global.h"
#include "game/kernel.h"
#include "text/printer_memory.h"
#include "text/text.h"

namespace game::text {
namespace {

using detail::copy_bits;
using detail::set_bits;

// The fields every appended glyph copies from the current layer, in the original's order: the colour (read with the
// layer the record's address came from), then the pen's x and y and the depth (each reading the layer again).
void copy_layer_settings(TextPrinter* self, uint32_t layer, Glyph& g) {
    g.colour = detail::colour_of(self, layer);
    copy_bits(g.x, detail::pen_of(self, self->layer).x);
    copy_bits(g.y, detail::pen_of(self, self->layer).y);
    g.depth = detail::depth_of(self, self->layer);
}

// The start of a single-byte character's search in font 1's table: ASCII from the table's first ASCII character, and
// from 0x80 (the half-width kana) from the first kana's index. MOVZX of the low word, then 32-bit arithmetic.
int32_t single_byte_start(uint32_t code) {
    const uint32_t c = uint16_t(code);
    if (c < 0x80) return int32_t(c - global<uint16_t>(kFirstAscii));
    return int32_t(c - global<uint16_t>(kFirstKana) + global<uint32_t>(kFirstKanaIndex));
}

// A glyph number's page, row and column in `font` (CDQ; IDIV, twice).
struct CellPosition {
    int32_t page;
    int32_t cell;
    int32_t row;
    int32_t column;
};
CellPosition split_glyph_number(int32_t number, const Font& font) {
    CellPosition p;
    p.page = number / font.cells_per_page;
    p.cell = number % font.cells_per_page;
    p.row = p.cell / font.columns;
    p.column = p.cell % font.columns;
    return p;
}

// Font 0's glyph number for a double-byte code (0x0003CA28-0x0003CA67, and 0x0003D4F8-0x0003D521): kanji are searched
// whole (0x0003CA20 inlines the search 0x0003C830 makes), the other kinds by part, and a code below every kind is -1.
int32_t double_byte_glyph_number(uint32_t code) {
    const int32_t kind = double_byte_kind(code);
    if (kind == 4) return find_kanji(code);
    if (kind == -1) return -1;
    return find_double_byte(kind, code);
}

// The texture rectangle of a font 0 glyph: u0 and v0 are stored, and the steps are added to the stored floats.
void double_byte_rectangle(Glyph& g, const Font& font, int32_t row, int32_t column) {
    g.u0 = float(double(column) * double(font.u_step));
    g.v0 = float(double(row) * double(font.v_step));
    g.u1 = float(double(font.u_step) + double(g.u0));
    g.v1 = float(double(font.v_step) + double(g.v0));
}

}  // namespace

// 0x0003CA20 (thiscall, RET 4). Its callers (0x0003CE8A, 0x0003CF61) ignore EAX.
void add_double_byte_glyph(TextPrinter* self, uint32_t code) {
    const Font& font = detail::font(kDoubleByteFont);
    int32_t number = double_byte_glyph_number(code);
    CellPosition at = {0, 0, 0, 0};
    if (number != -1) at = split_glyph_number(number, font);
    if (at.page >= font.pages) {   // a page past the font's: a blank cell on page 0
        number = -1;
        at.page = 0;
    }

    const uint32_t layer = self->layer;
    const uint32_t count = detail::page_count(self, layer, kDoubleByteFont, at.page);
    if (int32_t(count) >= kPageFull) return;
    Glyph& g = detail::page_glyph(self, layer, kDoubleByteFont, at.page, count);
    copy_layer_settings(self, layer, g);
    g.width = float(double(font.cell_width) * double(detail::scale_of(self, self->layer).x));
    const double height = double(font.cell_height) * double(detail::scale_of(self, self->layer).y);
    g.page = at.page;   // stored between the height's FMUL and its FSTP
    g.height = float(height);
    g.font = kDoubleByteFont;
    if (number != -1) {
        double_byte_rectangle(g, font, at.row, at.column);
    } else {
        set_bits(g.u0, 0);
        set_bits(g.v0, 0);
        set_bits(g.u1, detail::kOneBits);
        set_bits(g.v1, detail::kOneBits);
    }
    detail::page_count(self, self->layer, kDoubleByteFont, at.page) += 1;
}

// 0x0003CBC0 (thiscall, RET 4). The constant at 0x001C43D0 (0.0) is loaded on entry and is the result when the page is
// full; otherwise it is popped and the result is the glyph's width, loaded back from the record (FLD [EAX+0x10]).
//
// A character the table lacks leaves the search's start as the cell (EDI), and unless that is -1 (a space: ' ' is one
// below '!') or the font has no pages, the original then lays it out from entry -1 of the table with a row and column
// it never wrote: two uninitialised stack dwords (0x0003CBCA: SUB ESP,8), which hold whatever the stack held. That
// cannot be reproduced, so the path stops the game (spec M11-D4). The texts reach it only with a character the font
// lacks: font 1's table has every ASCII character from '!' but '\', '{', '|', '}' and '~'.
float add_single_byte_glyph(TextPrinter* self, uint32_t code) {
    const float page_full_result = global<float>(kZero);
    const Font& font = detail::font(kSingleByteFont);
    const int32_t start = single_byte_start(code);
    const int32_t entry = find_single_byte(start, code);
    CellPosition at = {0, start, 0, 0};
    if (entry != -1) at = split_glyph_number(int32_t(detail::single_byte_glyph(entry).cell) - 1, font);
    if (at.page >= font.pages) {
        at.cell = -1;
        at.page = 0;
    }

    const uint32_t layer = self->layer;
    const uint32_t count = detail::page_count(self, layer, kSingleByteFont, at.page);
    if (int32_t(count) >= kPageFull) return page_full_result;
    Glyph& g = detail::page_glyph(self, layer, kSingleByteFont, at.page, count);
    copy_layer_settings(self, layer, g);
    g.page = at.page;
    g.font = kSingleByteFont;

    const double narrow = double(global<float>(kNarrow));
    if (at.cell == -1) {   // blank: the rectangle (0, 1) to (0, 1), as the original stores it
        g.width = float(double(font.cell_width) * double(detail::scale_of(self, self->layer).x) * narrow);
        const double height = double(font.cell_height) * double(detail::scale_of(self, self->layer).y);
        set_bits(g.u0, 0);
        set_bits(g.u1, 0);
        set_bits(g.v0, detail::kOneBits);
        set_bits(g.v1, detail::kOneBits);
        g.height = float(height * narrow);
    } else {
        if (entry == -1) {
            unreachable("text: 0x0003CBC0 lays out a character font 1's table lacks from two uninitialised stack "
                        "dwords (its row and column)");
        }
        const SingleByteGlyph& glyph = detail::single_byte_glyph(entry);
        if (glyph.x == -1) {   // a whole cell
            g.width = float(double(font.cell_width) * double(detail::scale_of(self, self->layer).x) * narrow);
            const double u0 = double(at.column) * double(font.u_step);   // FST: kept on the stack
            g.u0 = float(u0);
            g.u1 = float(u0 + double(font.u_step));
        } else {   // its own position and width, in texels
            const double per_texel = double(global<float>(kOne)) / double(font.texture_size);
            const double u0 = double(glyph.x) * per_texel;
            const float span = float(double(glyph.width) * per_texel);   // FSTP to a stack dword
            g.width = float(double(glyph.width) * double(detail::scale_of(self, self->layer).x) * narrow);
            g.u0 = float(u0);
            g.u1 = float(double(span) + u0);
        }
        g.height = float(double(font.cell_height) * double(detail::scale_of(self, self->layer).y) * narrow);
        const double v0 = double(at.row) * double(font.v_step);
        g.v0 = float(v0);
        g.v1 = float(v0 + double(font.v_step));
    }
    detail::page_count(self, self->layer, kSingleByteFont, at.page) += 1;
    return g.width;
}

// 0x0003D370 (thiscall, RET 8): the first character of `text` laid out into `out`: its font, page, size and texture
// rectangle (the position, depth and colour are left alone). Nothing for an empty text. Only the single-byte width
// with a glyph position is scaled by the layer. Its one caller (0x0003D650) ignores EAX.
//
// The row and column live in stack slots the original fills only when the character is found: the row in the dword
// its PUSH ECX saved (the printer's address) and the column in its first argument's (the text's address). A character
// font 1's table lacks therefore uses those addresses, which this reproduces.
void layout_glyph(TextPrinter* self, const uint8_t* text, Glyph* out) {
    const uint8_t first = text[0];
    if (first == 0) return;
    const double narrow = double(global<float>(kNarrow));

    if (first < 0x80) {   // font 1, from the first ASCII character (no kana split here)
        const Font& font = detail::font(kSingleByteFont);
        const int32_t start = int32_t(uint32_t(first) - global<uint16_t>(kFirstAscii));
        const int32_t entry = find_single_byte(start, first);
        CellPosition at = {0, start, int32_t(xmem::guest(self)), int32_t(xmem::guest(text))};
        if (entry != -1) at = split_glyph_number(int32_t(detail::single_byte_glyph(entry).cell) - 1, font);
        if (at.page >= font.pages) {
            at.cell = -1;
            at.page = 0;
        }
        out->page = at.page;
        out->font = kSingleByteFont;
        if (at.cell == -1) {
            out->width = float(double(font.cell_width) * narrow);
            set_bits(out->u1, 0);   // the original's order: +0x20, +0x18, +0x1C, +0x24
            set_bits(out->u0, 0);
            set_bits(out->v0, detail::kOneBits);
            set_bits(out->v1, detail::kOneBits);
            out->height = float(double(font.cell_height) * narrow);
            return;
        }
        const SingleByteGlyph& glyph = detail::single_byte_glyph(entry);   // entry -1 when not found
        if (glyph.x == -1) {
            out->width = float(double(font.cell_width) * narrow);
            const double u0 = double(at.column) * double(font.u_step);
            out->u0 = float(u0);
            out->u1 = float(u0 + double(font.u_step));
        } else {
            const double per_texel = double(global<float>(kOne)) / double(font.texture_size);
            const double u0 = double(glyph.x) * per_texel;
            const float span = float(double(glyph.width) * per_texel);
            out->width = float(double(glyph.width) * double(detail::scale_of(self, self->layer).x) * narrow);
            out->u0 = float(u0);
            out->u1 = float(double(span) + u0);
        }
        out->height = float(double(font.cell_height) * narrow);
        const double v0 = double(at.row) * double(font.v_step);
        out->v0 = float(v0);
        out->v1 = float(v0 + double(font.v_step));
        return;
    }

    // Font 0. The code is built in ECX from the two bytes (MOVZX CX,[ECX]; MOV CH,AL), so its upper word is the upper
    // word of the second byte's address; only the kind's default search would see it (find_double_byte).
    const Font& font = detail::font(kDoubleByteFont);
    const uint32_t code = ((xmem::guest(text) + 1) & 0xFFFF0000u) | (uint32_t(first) << 8) | text[1];
    int32_t number = double_byte_glyph_number(code);
    CellPosition at = {0, 0, int32_t(xmem::guest(self)), int32_t(xmem::guest(text))};
    if (number != -1) at = split_glyph_number(number, font);
    if (at.page >= font.pages) {
        number = -1;
        at.page = 0;
    }
    out->width = font.cell_width;   // FLD; FSTP of the float
    copy_bits(out->height, font.cell_height);
    out->page = at.page;
    out->font = kDoubleByteFont;
    if (number != -1) {
        double_byte_rectangle(*out, font, at.row, at.column);
    } else {
        set_bits(out->v0, 0);
        set_bits(out->u1, detail::kOneBits);
        set_bits(out->u0, 0);
        set_bits(out->v1, detail::kOneBits);
    }
}

// 0x0003D650 (cdecl): layout_glyph on the game's printer, if it exists. Its callers ignore EAX.
void layout_glyph_in_game(const uint8_t* text, Glyph* out) {
    TextPrinter* printer = detail::game_printer();
    if (printer != nullptr) layout_glyph(printer, text, out);
}

}  // namespace game::text
