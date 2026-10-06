// Printing text with the text printer (game/src/text/text.h): print_text walks a text and lays out each character with
// the glyph functions of printer_layout.cpp, moving the current layer's pen, and handles the `$` escapes; print sets
// the layer up first; print_in_game prints on the game's printer.
//
// The floating point is the original's x87 code at 53-bit precision (spec M9-D6): each pen move is computed in double
// from the floats it loads and stored to the float pen. The returned values are the original's EAX (text.h).
#include <cstring>

#include "common/event_folded.h"
#include "crt/atol.h"
#include "digits/digits.h"
#include "game/global.h"
#include "progress/progress.h"
#include "text/printer_memory.h"
#include "text/text.h"

namespace game::text {
namespace {

using detail::pen_of;
using detail::scale_of;

constexpr uint32_t kLineStartOffset = uint32_t(offsetof(TextPrinter, line_start));
constexpr uint32_t kFullWidthSpace = 0x8140;   // CMP AX,0x8140: a pair that moves the pen without a glyph
constexpr uint32_t kFullWidthDigitBias = 0x7DB1;   // SUB DX,0x7DB1: digit d becomes 0x824F + d (full-width '0' + d)
constexpr uint32_t kNoDigit = 0xFFFFFFFF;      // PUSH -1: write_digits' fill, a digit that is not printed

float& line_start_of(TextPrinter* self, uint32_t layer) {
    return detail::layer_field<float>(self, kLineStartOffset, layer);
}

// After a double-byte glyph (0x0003CE8F-0x0003CF08, 0x0003CF66-0x0003CF9D): the pen's x moves by font 0's cell width
// times the scale (FLD [0x001F8B30]; FMUL scale.x; FADD pen.x; FSTP), then back by twice the scale (FLD scale.x;
// FADD ST0,ST0; FSUBR pen.x; FSTP). The layer is read again for each.
void advance_double_byte(TextPrinter* self) {
    Vector2& pen = pen_of(self, self->layer);
    pen.x = float(double(detail::font(kDoubleByteFont).cell_width) * double(scale_of(self, self->layer).x) +
                  double(pen.x));
    const double scale = scale_of(self, self->layer).x;
    Vector2& pen_again = pen_of(self, self->layer);
    pen_again.x = float(double(pen_again.x) - (scale + scale));
}

// After a single-byte glyph (0x0003CED1-0x0003CF01, 0x0003D095-0x0003D0E2): the pen's x moves by the glyph's width
// (add_single_byte_glyph's ST0, a float: FADD [pen.x]; FSTP), then back by the scale times 4.0 (FLD scale.x; FMUL
// [0x001CA484]; FSUBR pen.x; FSTP).
void advance_single_byte(TextPrinter* self, float width) {
    Vector2& pen = pen_of(self, self->layer);
    pen.x = float(double(width) + double(pen.x));
    const double back = double(scale_of(self, self->layer).x) * double(global<float>(kSingleByteGap));
    Vector2& pen_again = pen_of(self, self->layer);
    pen_again.x = float(double(pen_again.x) - back);
}

// _atol (0x0017C6EB, crt::atol) on the bytes the original copies to its stack: the same algorithm on a host copy,
// since the C++ never writes the guest stack. It skips spaces (crt::is_space, the CRT's isspace), takes one sign, and
// accumulates digits with 32-bit wrap-around. The callers end the copy with a 0, which stops it.
int32_t atol_of_copy(const uint8_t* bytes) {
    const uint8_t* p = bytes;
    while (crt::is_space(*p) != 0) ++p;
    uint32_t c = *p++;
    const uint32_t sign = c;
    if (c == '-' || c == '+') c = *p++;
    uint32_t total = 0;
    while (c >= '0' && c <= '9') {
        total = total * 10 + (c - '0');
        c = *p++;
    }
    return int32_t(sign == '-' ? 0u - total : total);
}

// The progress object at 0x001EFFB0 (MOV ECX,0x1EFFB0; CALL 0x00039FD0).
progress::Progress* game_progress() {
    return &global<progress::Progress>(progress::kProgress);
}

}  // namespace

// 0x0003CE10. The two characters go into the argument's own stack slot, with a 0 after them (MOV [ESP+0x1C],CL; [ESP+
// 0x1D],DL; [ESP+0x1E],0), for _atol. The difference is kept when its sign is clear (SUB EBX,EAX; JNS), else 0, and
// split into two digit dwords (0x001087D0 with the fill -1). Each digit that is not -1 (TEST EAX,EAX; JL) is printed:
// the language is read for each (MOV ECX,0x001FC724; CALL 0x00043700), and when it is not 0 the code passed to
// add_single_byte_glyph is EAX after MOVSX AX,AL of digit + '0': the language's upper word and the character, of which
// the glyph function reads the low word. When it is 0 the code is the digit's low word less 0x7DB1, in EDX cleared
// first: the full-width digit. Returns the number (MOV EAX,EBX).
uint32_t print_spots_left(TextPrinter* self, const uint8_t* text) {
    const uint8_t number_text[3] = {text[0], text[1], 0};
    int32_t left = int32_t(uint32_t(atol_of_copy(number_text)) - progress::count_recent_spots(game_progress()));
    if (left < 0) left = 0;
    uint32_t digits[2];
    digits::write_digits(uint32_t(left), 2, digits, kNoDigit);
    for (uint32_t i = 0; i < 2; ++i) {
        const uint32_t digit = digits[i];
        if (int32_t(digit) < 0) continue;
        const uint32_t language = common::read_dword_at_0(&global<uint32_t>(kLanguage));
        if (language != 0) {
            const uint16_t character = uint16_t(int16_t(int8_t(uint8_t(digit + '0'))));
            advance_single_byte(self, add_single_byte_glyph(self, (language & 0xFFFF0000u) | character));
        } else {
            add_double_byte_glyph(self, uint16_t(uint16_t(digit) - kFullWidthDigitBias));
            advance_double_byte(self);
        }
    }
    return uint32_t(left);
}

// 0x0003CF20. Each byte is zero-extended (MOVSX AX,AL; AND EAX,0xFF) and taken as:
// - 0x80-0x9F (CMP AX,0x80; JC / CMP AX,0xA0; JNC): a Shift-JIS lead byte. The next byte is its pair, even the
//   terminator, which then is passed over. The code is built in ECX (MOVZX CX,CL; MOV CH,AL), whose upper word is what
//   ECX held; the glyph functions read only its low word, so the C++ passes the code alone. A pair other than 0x8140 is
//   laid out from font 0; the pen moves either way.
// - '$': an escape, from the byte after it (MOVSX: a byte of 0x80 or above is negative), through the byte table at
//   0x0003D114 for '$' to 'x' (0x55 entries) and the jump table at 0x0003D0FC; any other byte, the terminator included,
//   is passed over and does nothing.
// - ' ': the pen moves by font 1's cell width * scale * 0.532 (FLD [0x001F8B58]; FMUL scale.x; FMUL [0x001CA488];
//   FADD pen.x), with no glyph.
// - anything else: a single-byte glyph from font 1.
// The loop goes on until it reads a 0 (MOV AL,[EDI]; TEST AL,AL), which leaves EAX's upper 24 bits as the path before
// left them; `eax` follows them.
uint32_t print_text(TextPrinter* self, const uint8_t* text) {
    uint32_t eax = xmem::guest(text);   // EAX on entry: 0x0003D170 loads it with the text's address (MOV EAX,[ESP+0x1C])
    const uint8_t* p = text;
    while (*p != 0) {
        const uint32_t c = *p++;
        if (c >= 0x80 && c < 0xA0) {
            const uint32_t code = (c << 8) | *p++;
            if (code != kFullWidthSpace) add_double_byte_glyph(self, code);
            advance_double_byte(self);
            eax = self->layer;   // MOV EAX,[ESI+0x4B130] (0x0003CF87)
        } else if (c == '$') {
            const uint8_t escape = *p++;
            eax = escape;   // MOV AL,[EDI] over the zero-extended '$'
            switch (uint32_t(int32_t(int8_t(escape)) - 0x24)) {   // ADD ECX,-0x24; CMP ECX,0x54; JA
                case '$' - 0x24: {   // 0x0003D06B: the character itself
                    advance_single_byte(self, add_single_byte_glyph(self, escape));
                    eax = self->layer;
                    break;
                }
                case 'c' - 0x24: {   // 0x0003CFCC: a colour code (MOVSX of the digit, SUB 0x30); set_colour's EAX
                    set_colour(self, uint32_t(int32_t(int8_t(*p)) - '0'));
                    ++p;
                    eax = self->layer;
                    break;
                }
                case 'g' - 0x24: {   // 0x0003D05E: the spots left, from the next two characters
                    eax = print_spots_left(self, p);
                    p += 2;
                    break;
                }
                case 'n' - 0x24: {   // 0x0003CFE0: a new line
                    detail::copy_bits(pen_of(self, self->layer).x, line_start_of(self, self->layer));   // a MOV
                    const double height = detail::font(kDoubleByteFont).cell_height;
                    const uint32_t layer = self->layer;
                    Vector2& pen = pen_of(self, layer);
                    pen.y = float(height * double(scale_of(self, layer).y) + double(pen.y));
                    eax = xmem::guest(self) + layer * 8;   // LEA EAX,[ESI+EDX*8]
                    break;
                }
                case 'x' - 0x24: {   // 0x0003D01B: the pen's x from the next three characters
                    // The original copies them to the first three bytes of a stack dword and stores the 0 into the
                    // dword after it (MOV [ESP+0x10],0 after its PUSH), so the fourth byte is one it never writes.
                    // The C++ takes it as 0, what it holds in a run with --stack-scrub (spec M11-D8), which zeroes
                    // the stack below every row's call. Only "$x" with three digits (or a sign and two) reads it.
                    const uint8_t number_text[5] = {p[0], p[1], p[2], 0, 0};
                    p += 3;
                    const int32_t x = atol_of_copy(number_text);
                    pen_of(self, self->layer).x = float(double(x));   // FILD; FSTP
                    eax = uint32_t(x);
                    break;
                }
                default:   // 0x0003D0E9: passed over
                    break;
            }
        } else if (c == ' ') {
            const uint32_t layer = self->layer;
            Vector2& pen = pen_of(self, layer);
            pen.x = float(double(detail::font(kSingleByteFont).cell_width) * double(scale_of(self, layer).x) *
                              double(global<float>(kSpaceWidth)) +
                          double(pen.x));
            eax = layer;
        } else {
            advance_single_byte(self, add_single_byte_glyph(self, c));
            eax = self->layer;
        }
    }
    return eax & 0xFFFFFF00u;
}

// 0x0003D170. Each store reads the layer again (MOV EAX,[ECX+0x4B130]) and moves the float through the x87 (FLD;
// FSTP), exact for every float but a signalling NaN (spec M9-D6 g); the colour is a dword MOV and the alpha its top
// byte (SHR EAX,0x18). The order: pen x, line start, pen y, depth, colour, alpha, scale x, scale y.
uint32_t print(TextPrinter* self, float x, float y, float depth, uint32_t colour, float scale_x, float scale_y,
               const uint8_t* text) {
    pen_of(self, self->layer).x = x;
    line_start_of(self, self->layer) = x;
    pen_of(self, self->layer).y = y;
    std::memcpy(&detail::depth_of(self, self->layer), &depth, 4);
    detail::colour_of(self, self->layer) = colour;
    detail::alpha_of(self, self->layer) = colour >> 24;
    scale_of(self, self->layer).x = scale_x;
    scale_of(self, self->layer).y = scale_y;
    return print_text(self, text);
}

// 0x0003D5D0: PUSH 0x1166; CALL 0x000128C0, and with the task its seven arguments pushed again for 0x0003D170. Without
// it, EAX is the lookup's 0.
uint32_t print_in_game(float x, float y, float depth, uint32_t colour, float scale_x, float scale_y,
                       const uint8_t* text) {
    TextPrinter* printer = detail::game_printer();
    if (printer == nullptr) return 0;
    return print(printer, x, y, depth, colour, scale_x, scale_y, text);
}

}  // namespace game::text
