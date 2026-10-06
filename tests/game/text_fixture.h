#pragma once
// Guest memory for the text printer's tests (game/src/text/): from 0x001C4000 (the .rdata constants) past the printer
// at 0x00300000 (0x4B134 bytes). The fonts and character tables at 0x001F7088-0x001F8BA0 are the test's own, not the
// game's: small tables whose numbers make a wrong offset, a wrong order of operations or an off-by-one visible.
//
//   font 0 (double-byte): 3 pages of 64 cells, 8 columns; cells 26 x 30; steps 0.1 and 0.3
//   font 1 (single-byte): 3 pages of 48 cells, 6 columns; cells 21 x 34; steps 0.07 and 0.3; 352 texels across
//   double-byte codes: 0-119 kanji 0x8890 + i, 120-123 hiragana 0x82A0 + ..., 124-127 katakana 0x8340 + ...,
//                      128-131 letters 0x8250 + ..., 132-199 symbols 0x8140 + ...
//   single-byte glyphs: 0-88 ASCII 0x21 + i, 89-155 kana 0xA1 + ...; cell i + 1; x -1, except 'B' (x 1, width 7)
//   the printer: layer 1 current; layer 1 colour 0x11223344, scale (1.5, 2.5), pen (100.5, 200.25), alpha 0x80;
//                layer 0 colour 0xAABBCCDD, scale (3, 5), pen (1, 2), alpha 0xFF
#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "text/text.h"

namespace test_support {

class TextFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kPrinter = 0x00300000;
    static constexpr xmem::GuestAddr kSpare = 0x002F0000;   // texts and output glyphs

    TextFixture() : GuestMemory(0x001C4000, 0x00350000) {
        namespace tx = game::text;
        at<float>(tx::kZero) = 0.0f;
        at<float>(tx::kOne) = 1.0f;
        at<float>(tx::kNarrow) = 0.76f;
        at<float>(tx::kSingleByteGap) = 4.0f;
        at<float>(tx::kDoubleByteGap) = 2.0f;

        font(0) = tx::Font{3, 0, 512.0f, 64, 26.0f, 30.0f, 8, 8, 0.1f, 0.3f};
        font(1) = tx::Font{3, 0, 352.0f, 48, 21.0f, 34.0f, 6, 8, 0.07f, 0.3f};

        const uint16_t bounds[5] = {0x8100, 0x8240, 0x829F, 0x8340, 0x8890};
        for (int i = 0; i < 5; ++i) at<uint16_t>(tx::kKindBounds + 2 * i) = bounds[i];
        const int32_t starts[5] = {132, 128, 120, 124, 150};   // kinds 0-3, and the dword after them
        for (int i = 0; i < 5; ++i) at<int32_t>(tx::kKindStarts + 4 * i) = starts[i];
        for (int i = 0; i < 200; ++i) {
            uint16_t code;
            if (i < 120) code = uint16_t(0x8890 + i);
            else if (i < 124) code = uint16_t(0x82A0 + (i - 120));
            else if (i < 128) code = uint16_t(0x8340 + (i - 124));
            else if (i < 132) code = uint16_t(0x8250 + (i - 128));
            else code = uint16_t(0x8140 + (i - 132));
            double_byte(i).code = code;
        }

        for (int i = 0; i < tx::kSingleByteGlyphCount; ++i) {
            const uint16_t code = uint16_t(i < 89 ? 0x21 + i : 0xA1 + (i - 89));
            single_byte(i) = tx::SingleByteGlyph{code, uint16_t(i + 1), -1, -1};
        }
        single_byte('B' - 0x21).x = 1;
        single_byte('B' - 0x21).width = 7;
        at<uint16_t>(tx::kFirstAscii) = 0x21;
        at<uint16_t>(tx::kFirstKana) = 0xA1;
        at<int32_t>(tx::kFirstKanaIndex) = 89;

        tx::TextPrinter& p = printer();
        p.layer = 1;
        p.colour[0] = 0xAABBCCDD;
        p.colour[1] = 0x11223344;
        p.depth[0] = 0x40000000;
        p.depth[1] = 0x3FC00000;
        p.scale[0] = {3.0f, 5.0f};
        p.scale[1] = {1.5f, 2.5f};
        p.pen[0] = {1.0f, 2.0f};
        p.pen[1] = {100.5f, 200.25f};
        p.alpha[0] = 0xFF;
        p.alpha[1] = 0x80;
    }

    game::text::Font& font(int i) { return at<game::text::Font>(game::text::kFonts + 0x28 * i); }
    game::text::DoubleByteCode& double_byte(int i) {
        return at<game::text::DoubleByteCode>(game::text::kDoubleByteCodes + 4 * uint32_t(i));
    }
    game::text::SingleByteGlyph& single_byte(int i) {
        return at<game::text::SingleByteGlyph>(game::text::kSingleByteGlyphs + 8 * uint32_t(i));
    }
    game::text::TextPrinter& printer() { return at<game::text::TextPrinter>(kPrinter); }
    game::text::GlyphList& list(uint32_t layer, uint32_t font) { return printer().layers[layer].fonts[font]; }

    // A NUL-terminated text at kSpare + offset, returned as the host pointer the functions take.
    const uint8_t* text(const char* bytes, uint32_t offset = 0) {
        write(kSpare + offset, bytes, std::strlen(bytes) + 1);
        return xmem::host<uint8_t>(kSpare + offset);
    }
};

inline uint32_t float_bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}
inline uint64_t double_bits(double v) {
    uint64_t b;
    std::memcpy(&b, &v, 8);
    return b;
}

}  // namespace test_support
