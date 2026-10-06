#pragma once
// How the printer's functions reach its fields and tables: through guest addresses computed as the original computes
// them, in 32-bit arithmetic. The layer (+0x4B130), the page and the count are the game's own values and the original
// indexes with them unchecked, so an index out of its array reaches the memory the original would reach, not undefined
// C++ behaviour. Private to game/src/text.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "game/global.h"
#include "task/task.h"
#include "text/text.h"

namespace game::text::detail {

// sizeof as a 32-bit guest quantity, so the address arithmetic stays in uint32_t on 64-bit hosts too.
template <typename T>
constexpr uint32_t size_of = uint32_t(sizeof(T));

// The offsets of the per-layer settings and of the glyph lists.
constexpr uint32_t kColourOffset = uint32_t(offsetof(TextPrinter, colour));
constexpr uint32_t kDepthOffset = uint32_t(offsetof(TextPrinter, depth));
constexpr uint32_t kAlphaOffset = uint32_t(offsetof(TextPrinter, alpha));
constexpr uint32_t kScaleOffset = uint32_t(offsetof(TextPrinter, scale));
constexpr uint32_t kPenOffset = uint32_t(offsetof(TextPrinter, pen));
constexpr uint32_t kLayersOffset = uint32_t(offsetof(TextPrinter, layers));
constexpr uint32_t kGlyphsOffset = uint32_t(offsetof(GlyphList, glyphs));

inline const Font& font(uint32_t index) {
    return global<Font>(kFonts + index * size_of<Font>);
}

// Entry `index` of font 1's table; -1 is the 8 bytes before it (0x001F8638), which the original reads for a character
// the table lacks (printer_layout.cpp, printer_measure.cpp).
inline const SingleByteGlyph& single_byte_glyph(int32_t index) {
    return global<SingleByteGlyph>(kSingleByteGlyphs + uint32_t(index) * size_of<SingleByteGlyph>);
}

// A field of the current layer's settings: the array at `offset` in the printer, element `layer`.
template <typename T>
T& layer_field(TextPrinter* self, uint32_t offset, uint32_t layer) {
    return *xmem::host<T>(xmem::guest(self) + offset + layer * size_of<T>);
}

inline uint32_t& colour_of(TextPrinter* self, uint32_t layer) {
    return layer_field<uint32_t>(self, kColourOffset, layer);
}
inline uint32_t& depth_of(TextPrinter* self, uint32_t layer) {
    return layer_field<uint32_t>(self, kDepthOffset, layer);
}
inline uint32_t& alpha_of(TextPrinter* self, uint32_t layer) {
    return layer_field<uint32_t>(self, kAlphaOffset, layer);
}
inline Vector2& scale_of(TextPrinter* self, uint32_t layer) {
    return layer_field<Vector2>(self, kScaleOffset, layer);
}
inline Vector2& pen_of(TextPrinter* self, uint32_t layer) {
    return layer_field<Vector2>(self, kPenOffset, layer);
}

// The guest address of `font`'s glyph list in `layer`: +0x48 + layer * 0x25850 + font * 0x12C28.
inline xmem::GuestAddr list_address(TextPrinter* self, uint32_t layer, uint32_t font) {
    return xmem::guest(self) + kLayersOffset + layer * size_of<TextLayer> + font * size_of<GlyphList>;
}
// Its count of glyphs on `page` (0x0003CAAB: [ESI + (layer * 0x9614 + page) * 4 + 0x48]).
inline uint32_t& page_count(TextPrinter* self, uint32_t layer, uint32_t font, int32_t page) {
    return *xmem::host<uint32_t>(list_address(self, layer, font) + uint32_t(page) * 4);
}
// Its glyph `count` on `page` (0x0003CABB: ((page * 5 * 64 + count) * 3 * 16) + 0x70 + layer * 0x25850).
inline Glyph& page_glyph(TextPrinter* self, uint32_t layer, uint32_t font, int32_t page, uint32_t count) {
    const uint32_t index = uint32_t(page) * kGlyphsPerPage + count;
    return *xmem::host<Glyph>(list_address(self, layer, font) + kGlyphsOffset + index * size_of<Glyph>);
}

// A dword copied as the original copies it, with an integer MOV: its bits, whatever float they are.
inline void copy_bits(float& to, const float& from) {
    std::memcpy(&to, &from, 4);
}
inline void set_bits(float& to, uint32_t bits) {
    std::memcpy(&to, &bits, 4);
}

// The game's text printer: the task 0x1166 (PUSH 0x1166; CALL 0x000128C0), or null.
inline TextPrinter* game_printer() {
    const xmem::GuestAddr address = task::find_in_game(kTextPrinterTask);
    return address != 0 ? xmem::host<TextPrinter>(address) : nullptr;
}

constexpr uint32_t kOneBits = 0x3F800000;   // 1.0f, which the original stores with an integer MOV

}  // namespace game::text::detail
