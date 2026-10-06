#pragma once
// The game's text printer and the two smaller classes compiled next to it (spec M12, S1): the functions at
// 0x0003BB10-0x0003E640. game/src/text/README.md lists them with what is not decompiled yet.
//
// The text printer (task 0x1166, vtable 0x001CA440, constructor 0x0003C150, 0x4B134 bytes from malloc at 0x0007BF5A)
// lays out text as glyphs: one 0x30-byte record per character, in lists the drawing code later turns into quads. It
// has two layers (the index at +0x4B130 picks one); each layer has its own colour, scale and pen position, and its own
// glyph lists. Two fonts are described by the globals at 0x001F8B20:
//   font 0: Shift-JIS double-byte characters (kanji, kana, full-width letters and symbols), 4 pages of 19 x 19 cells;
//   font 1: single-byte characters (ASCII from '!' and half-width katakana), 2 pages of 12 x 7 cells, each glyph with
//           its own position and width in the page (the table at 0x001F8640).
//
// Checkpoints (task 0x19B5, vtable 0x001CA3E8, constructor 0x0003B940) is a list of 0x5C-byte entries that are taken
// strictly in order: 0x0003BD80 takes the entry at the cursor and records two values in it. The name is ours, from that
// behaviour.
//
// The light (vtable 0x001CA4C8, constructor 0x0003E5F0, 0x68 bytes from malloc at 0x0004ED48) holds a direction
// (+0x4C), from which 0x0003E450 builds the two light vectors of the scene object at *(0x00251D7C).
//
// Conventions: the printer's and the checkpoints' methods are __thiscall (ECX is `this`); four lookups the printer
// calls as methods never read `this`, so they are free functions here and bind as __stdcall (same stack, same cleanup).
// The portable functions have no convention; game/hybrid binds them (spec M9-D3, M12-D4).
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "vector3.h"

namespace game::text {

// --- The fonts and their character tables (globals) ---

// One font's layout, 40 bytes, two of them at 0x001F8B20 (font 0, then font 1 at 0x001F8B48). The constructor
// 0x0003C150 walks them in 40-byte steps up to 0x001F8B70.
struct Font {
    int32_t pages;            // +0x00: glyph pages (textures); a glyph whose page is not below this is drawn blank
    int32_t first_texture;    // +0x04: not used by the functions here
    float texture_size;       // +0x08: texels across a page (font 1's 1 / texture_size scales its glyph positions)
    int32_t cells_per_page;   // +0x0C: a glyph number is page * cells_per_page + cell
    float cell_width;         // +0x10: a glyph's width on screen, before the layer's scale
    float cell_height;        // +0x14
    int32_t columns;          // +0x18: a cell is row * columns + column
    int32_t rows;             // +0x1C: not used by the functions here
    float u_step;             // +0x20: one cell's width in texture coordinates
    float v_step;             // +0x24
};
static_assert(sizeof(Font) == 0x28 && offsetof(Font, cells_per_page) == 0x0C && offsetof(Font, cell_width) == 0x10 &&
                  offsetof(Font, columns) == 0x18 && offsetof(Font, u_step) == 0x20,
              "the layout 0x0003CA20 and 0x0003CBC0 read");

constexpr xmem::GuestAddr kFonts = 0x001F8B20;   // Font[2]
constexpr uint32_t kDoubleByteFont = 0;
constexpr uint32_t kSingleByteFont = 1;

// Font 0's character table at 0x001F7088: 0x56E entries of 4 bytes, sorted by kind (kanji first, then hiragana,
// katakana, letters and digits, symbols). A character's glyph number is its index in this table.
struct DoubleByteCode {
    uint16_t code;   // the Shift-JIS code, lead byte high
    uint8_t unknown_0x02[2];
};
static_assert(sizeof(DoubleByteCode) == 4, "0x0003C790 steps through the table 4 bytes at a time");
constexpr xmem::GuestAddr kDoubleByteCodes = 0x001F7088;
// The five Shift-JIS codes (u16) at 0x001F8B70 where the kinds start; 0x0003C730 compares a code with them in turn.
constexpr xmem::GuestAddr kKindBounds = 0x001F8B70;
// The table index (dword) where each of the kinds 0-3 starts, at 0x001F8B80 (symbols, letters, kanji count, katakana).
constexpr xmem::GuestAddr kKindStarts = 0x001F8B80;
// The number of kanji (0x001F8B88, the third start): the kanji are the table's first entries.
constexpr xmem::GuestAddr kKanjiCount = 0x001F8B88;
// One past the table's last entry, the end of kind 0 (0x0003C7A6: MOV ECX,0x56E).
constexpr int32_t kDoubleByteCodeCount = 0x56E;

// Font 1's character table at 0x001F8640: 0x9C entries of 8 bytes, ASCII from '!' and then half-width katakana.
struct SingleByteGlyph {
    uint16_t code;   // the character
    uint16_t cell;   // the glyph number plus 1 (0x0003CC0B: MOVZX, DEC)
    int16_t x;       // the glyph's left edge in the page, in texels, or -1 for a whole cell
    int16_t width;   // its width in texels
};
static_assert(sizeof(SingleByteGlyph) == 8 && offsetof(SingleByteGlyph, x) == 4, "8 bytes, as 0x0003C860 steps");
constexpr xmem::GuestAddr kSingleByteGlyphs = 0x001F8640;
constexpr int32_t kSingleByteGlyphCount = 0x9C;
constexpr xmem::GuestAddr kFirstAscii = 0x001F8B7A;     // u16: the first ASCII character in the table ('!')
constexpr xmem::GuestAddr kFirstKana = 0x001F8B7C;      // u16: the first half-width katakana (0xA1)
constexpr xmem::GuestAddr kFirstKanaIndex = 0x001F8B98; // dword: its index in the table

// Constants in .rdata that the functions read, as the original does.
constexpr xmem::GuestAddr kZero = 0x001C43D0;          // 0.0f
constexpr xmem::GuestAddr kOne = 0x001C4578;           // 1.0f
constexpr xmem::GuestAddr kNarrow = 0x001CA480;        // 0.76f: font 1's glyphs are drawn at 76%
constexpr xmem::GuestAddr kSingleByteGap = 0x001CA484; // 4.0f: what 0x0003D680 takes off after a single-byte glyph
constexpr xmem::GuestAddr kDoubleByteGap = 0x001CA48C; // 2.0f: and after a double-byte one

// --- The text printer ---

struct Vector2 {
    float x, y;
};

// One laid-out character, 0x30 bytes.
struct Glyph {
    uint32_t font;       // +0x00: 0 or 1
    int32_t page;        // +0x04: the font's page (texture)
    float x, y;          // +0x08: the pen position it was laid out at (copied as dwords)
    float width;         // +0x10: on screen
    float height;        // +0x14
    float u0, v0;        // +0x18: the texture rectangle
    float u1, v1;        // +0x20
    uint32_t depth;      // +0x28: the layer's +0x4B0F0 (1.5f from the constructor), copied as a dword
    uint32_t colour;     // +0x2C: A8R8G8B8
};
static_assert(sizeof(Glyph) == 0x30 && offsetof(Glyph, x) == 0x08 && offsetof(Glyph, width) == 0x10 &&
                  offsetof(Glyph, u0) == 0x18 && offsetof(Glyph, u1) == 0x20 && offsetof(Glyph, depth) == 0x28 &&
                  offsetof(Glyph, colour) == 0x2C,
              "the record 0x0003CA20 fills");

constexpr int32_t kPagesPerList = 5;
constexpr int32_t kGlyphsPerPage = 320;      // 0x0003CABB: page * 5 * 64
constexpr int32_t kPageFull = 0x13F;         // a page takes glyphs while its count is below 319

// One font's glyphs in one layer: a count per page, the pages' textures, then the glyphs, page by page.
struct GlyphList {
    uint32_t counts[kPagesPerList];          // +0x00
    uint8_t unknown_0x14[0x14];              // +0x14: the pages' textures (the constructor's FUN_0006E130 results)
    Glyph glyphs[kPagesPerList][kGlyphsPerPage];   // +0x28
};
static_assert(sizeof(GlyphList) == 0x12C28 && offsetof(GlyphList, glyphs) == 0x28,
              "font 1's list starts 0x12C28 bytes after font 0's (0x0003CC4D: +0x12C70 against +0x48)");

struct TextLayer {
    GlyphList fonts[2];
};
static_assert(sizeof(TextLayer) == 0x25850, "0x0003CA9B: layer * 0x9614 dwords");

constexpr uint32_t kLayerCount = 2;

struct TextPrinter {
    uint8_t unknown_0x0000[0x48];            // the task base (0x00012100) and a vertex buffer at +0x44
    TextLayer layers[kLayerCount];           // +0x48
    uint8_t unknown_0x4b0e8[0x8];
    uint32_t depth[kLayerCount];             // +0x4B0F0: copied into each glyph (+0x28)
    uint32_t colour[kLayerCount];            // +0x4B0F8: A8R8G8B8, from 0x0003C8D0
    Vector2 scale[kLayerCount];              // +0x4B100
    Vector2 pen[kLayerCount];                // +0x4B110: where the next glyph goes
    uint8_t unknown_0x4b120[0x8];            // the pen's line start (0x0003CFE0 reads it)
    uint32_t alpha[kLayerCount];             // +0x4B128: 0-255
    uint32_t layer;                          // +0x4B130: the current layer
};
static_assert(offsetof(TextPrinter, layers) == 0x48 && offsetof(TextPrinter, depth) == 0x4B0F0 &&
                  offsetof(TextPrinter, colour) == 0x4B0F8 && offsetof(TextPrinter, scale) == 0x4B100 &&
                  offsetof(TextPrinter, pen) == 0x4B110 && offsetof(TextPrinter, alpha) == 0x4B128 &&
                  offsetof(TextPrinter, layer) == 0x4B130,
              "the offsets the printer's methods use");
static_assert(sizeof(TextPrinter) == 0x4B134, "0x0007BF5A allocates 0x4B134 bytes for it");

// The character tables and the colours (printer_codes.cpp, printer_colour.cpp).
int32_t double_byte_kind(uint32_t code);                     // 0x0003C730, stdcall: -1, or the kind 0-4
int32_t find_double_byte(int32_t kind, uint32_t code);       // 0x0003C790, stdcall: the glyph number, or -1
int32_t find_kanji(uint32_t code);                           // 0x0003C830, stdcall: the glyph number, or -1
int32_t find_single_byte(int32_t start, uint32_t code);      // 0x0003C860, stdcall: the table index, or -1
void set_colour(TextPrinter* self, uint32_t colour_code);    // 0x0003C8D0, thiscall

// Laying out glyphs (printer_layout.cpp).
void add_double_byte_glyph(TextPrinter* self, uint32_t code);    // 0x0003CA20, thiscall
float add_single_byte_glyph(TextPrinter* self, uint32_t code);   // 0x0003CBC0, thiscall: the glyph's width (ST0)
void layout_glyph(TextPrinter* self, const uint8_t* text, Glyph* out);   // 0x0003D370, thiscall

// Measuring (printer_measure.cpp). Both return what the original leaves in ST0, unrounded (spec M10-D6).
double single_byte_width(TextPrinter* self, uint32_t character);         // 0x0003D2D0, thiscall
double measure(TextPrinter* self, float scale, const uint8_t* text);     // 0x0003D680, thiscall

// The printer's task id: cdecl functions find it in the task table (game/src/task/).
constexpr int32_t kTextPrinterTask = 0x1166;
void layout_glyph_in_game(const uint8_t* text, Glyph* out);   // 0x0003D650, cdecl: layout_glyph, if the task exists
double measure_in_game(float scale, const uint8_t* text);     // 0x0003D750, cdecl: measure, or 0.0

// --- Checkpoints ---

// One entry, 0x5C bytes (0x0003B940 allocates count * 0x5C).
struct Checkpoint {
    Vector3 position;                        // +0x00: copied as dwords (the constructor, 0x0003BF40)
    uint32_t key_a;                          // +0x0C: recorded when the entry is taken; 0x0003BEC0 counts matches
    uint32_t key_b;                          // +0x10: recorded with it; 0x0003BF00 counts matches
    uint8_t unknown_0x14[0x04];
    uint32_t state;                          // +0x18: 2 once taken
    uint8_t unknown_0x1c[0x40];
};
static_assert(sizeof(Checkpoint) == 0x5C && offsetof(Checkpoint, key_a) == 0x0C &&
                  offsetof(Checkpoint, key_b) == 0x10 && offsetof(Checkpoint, state) == 0x18,
              "the entry 0x0003BD80 writes");

constexpr uint32_t kCheckpointTaken = 2;

struct Checkpoints {
    uint8_t unknown_0x00[0x44];              // the task base (0x00012100)
    uint32_t cursor;                         // +0x44: the next entry to take
    uint32_t count;                          // +0x48: not used by take
    uint8_t unknown_0x4c[0x04];
    xmem::GuestAddr entries;                 // +0x50: Checkpoint[count], from malloc
};
static_assert(offsetof(Checkpoints, cursor) == 0x44 && offsetof(Checkpoints, count) == 0x48 &&
                  offsetof(Checkpoints, entries) == 0x50,
              "the fields 0x0003BD80 uses");

uint32_t take_checkpoint(Checkpoints* self, uint32_t key_a, uint32_t key_b, uint32_t index);   // 0x0003BD80, thiscall

// The checkpoints' task id, and the cdecl functions that find the task in the task table (game/src/task/) and call or
// read it. Each returns what it returns without the task: 0, or -1 for the cursor, the count left and a key.
constexpr int32_t kCheckpointsTask = 0x19B5;
uint32_t take_checkpoint_in_game(uint32_t key_a, uint32_t key_b, uint32_t index);   // 0x0003BE90: or 0
uint32_t count_checkpoints_with_key_a(uint32_t key);   // 0x0003BEC0: or 0
uint32_t count_checkpoints_with_key_b(uint32_t key);   // 0x0003BF00: or 0
uint32_t current_checkpoint_position(Vector3* out);    // 0x0003BF40: 1 when copied, else 0
uint32_t checkpoint_cursor();                          // 0x0003BF90: or -1
uint32_t all_checkpoints_taken();                      // 0x0003BFB0: 1 when the cursor is not below the count, or 0
uint32_t checkpoints_left();                           // 0x0003BFE0: count - cursor, or -1
uint32_t checkpoint_key_a(uint32_t index);             // 0x0003C010: the entry's key_a, or -1

// --- The light ---

struct Light {
    uint8_t unknown_0x00[0x4C];              // the task base (0x00012100), and two colours at +0x44 and +0x48
    Vector3 direction;                       // +0x4C: (-0.4163, -0.7199, -0.6334) from the constructor
    uint8_t unknown_0x58[0x10];
};
static_assert(sizeof(Light) == 0x68 && offsetof(Light, direction) == 0x4C, "0x0004ED48 allocates 0x68 bytes");

// The scene object whose light vectors 0x0003E450 writes: its address is at 0x00251D7C.
constexpr xmem::GuestAddr kSceneObject = 0x00251D7C;
constexpr uint32_t kSceneLightVector = 0x578;          // and 0x588 the second
constexpr xmem::GuestAddr kLightAxes = 0x001F8B9C;     // two Vector3 (16 bytes apart): (1, 0, 0) and (0, -1, 0)

void update_light(Light* self);   // 0x0003E450, thiscall (no stack arguments)

}  // namespace game::text
