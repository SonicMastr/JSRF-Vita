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

#include "draw/draw.h"
#include "task/task.h"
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
constexpr xmem::GuestAddr kSpaceWidth = 0x001CA488;    // 0.532f: a space is font 1's cell width by this (0x0003D0D5)
// The game's language (a dword), which 0x0003CE10 reads through 0x00043700 (common::read_dword_at_0): its digits are
// drawn from font 0 (full-width) when it is 0, from font 1 otherwise.
constexpr xmem::GuestAddr kLanguage = 0x001FC724;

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
    float line_start[kLayerCount];           // +0x4B120: where `$n` puts the pen's x back (0x0003CFE0)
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

// Printing (printer_text.cpp). A text is single-byte characters and Shift-JIS pairs (lead byte 0x80-0x9F), with
// escapes after '$': `$$` a '$', `$c<digit>` a colour code (set_colour), `$g<2 digits>` that number less the spots done
// recently, as two digits, `$n` a new line, and `$x<3 digits>` the pen's x. Every function returns the original's EAX,
// which some of 0x0003D5D0's 53 callers return in turn.
//
// 0x0003CE10 (thiscall, RET 4): `$g`. The number in the text's first two characters (_atol), less the progress
// object's count_recent_spots (0x00039FD0), and 0 when that is negative, printed as two digits (a leading zero is not
// printed): full-width from font 0 for language 0, else from font 1. Returns that number.
uint32_t print_spots_left(TextPrinter* self, const uint8_t* text);
// 0x0003CF20 (thiscall, RET 4): prints `text` on the current layer, moving its pen. Returns the original's EAX: the
// last value its loop left there with the low byte cleared (its last MOV AL,[EDI] read the terminator). For an empty
// text that is EAX on entry, which its one caller that reads it (0x0003D170) loads with the text's address.
uint32_t print_text(TextPrinter* self, const uint8_t* text);
// 0x0003D170 (thiscall, RET 0x1C): sets the current layer's pen and line start (x, y), depth, colour (and alpha, its
// top byte) and scale, then print_text. Returns print_text's EAX.
uint32_t print(TextPrinter* self, float x, float y, float depth, uint32_t colour, float scale_x, float scale_y,
               const uint8_t* text);
// 0x0003D5D0 (cdecl): print on the game's printer (task 0x1166), if it exists. Returns print's EAX, or 0.
uint32_t print_in_game(float x, float y, float depth, uint32_t colour, float scale_x, float scale_y,
                       const uint8_t* text);

// --- A drawing object with a random phase ---

// The class with vtable 0x001CA490, derived from the drawing object (draw::DrawObject, 0x00048100): three callers
// allocate 0xA0 bytes for one (0x00028111: PUSH 0xA0; CALL 0x0004A8F0) and call 0x0003D790. What it draws is not known
// [I]; the name is ours, from the random fraction its constructor stores at +0x98. Its fields are named for their offset
// and the value the constructor gives them.
struct PhasedDrawObject {
    draw::DrawObject base;   // +0x00: the base class; the constructor sets bit 9 (0x200) of its flags (+0x24)
    uint32_t float_0x74;     // 0.94f (0x3F70A3D7)
    uint32_t float_0x78;     // 0.6f (0x3F19999A)
    uint32_t float_0x7C;     // 20.0f (0x41A00000)
    uint32_t float_0x80;     // 1.0f
    uint32_t dword_0x84;     // 0
    uint32_t dword_0x88;     // 0
    uint32_t float_0x8C;     // -1.0f (0xBF800000)
    uint8_t unknown_0x90[4];
    uint32_t float_0x94;     // 1.0f
    float phase;             // +0x98: a fraction in [0, 1) from the generator at 0x00251F28
    uint32_t dword_0x9C;     // 0
};
static_assert(offsetof(PhasedDrawObject, float_0x74) == 0x74 && offsetof(PhasedDrawObject, float_0x80) == 0x80 &&
                  offsetof(PhasedDrawObject, dword_0x84) == 0x84 && offsetof(PhasedDrawObject, float_0x8C) == 0x8C &&
                  offsetof(PhasedDrawObject, float_0x94) == 0x94 && offsetof(PhasedDrawObject, phase) == 0x98 &&
                  offsetof(PhasedDrawObject, dword_0x9C) == 0x9C,
              "the fields 0x0003D790 writes");
static_assert(sizeof(PhasedDrawObject) == 0xA0, "its callers allocate 0xA0 bytes (0x00028111)");
constexpr xmem::GuestAddr kPhasedDrawObjectVtable = 0x001CA490;
constexpr uint32_t kPhasedDrawObjectFlag = 0x200;           // OR EAX,0x200 into the base's flags (0x0003D7B6)
constexpr xmem::GuestAddr kPhaseGenerator = 0x00251F28;     // random::Generator: MOV ECX,0x251F28; CALL 0x00066950

// 0x0003D790, thiscall with no stack arguments (fastcall of the object): the constructor. Returns `self` (EAX).
PhasedDrawObject* construct_phased_draw_object(PhasedDrawObject* self);

// --- Checkpoints ---

// One entry, 0x5C bytes (0x0003B940 allocates count * 0x5C).
struct Checkpoint {
    Vector3 position;                        // +0x00: copied as dwords (the constructor, 0x0003BF40)
    uint32_t key_a;                          // +0x0C: recorded when the entry is taken; 0x0003BEC0 counts matches
    uint32_t key_b;                          // +0x10: recorded with it; 0x0003BF00 counts matches
    uint8_t unknown_0x14[0x04];
    uint32_t state;                          // +0x18: kCheckpoint* (0 from the constructor 0x0003B940)
    float frame;                             // +0x1C: an animation frame, which 0x0003BC80 steps by 0.5
    uint32_t dword_0x20;                     // +0x20: 0x0003BC80 clears it on every call
    uint32_t timer;                          // +0x24: 30 from the constructor; counts down once taken (0x0003BBA0)
    float scale;                             // +0x28: 1.0 from the constructor; 1 + 5 * a^2 as the timer runs down
    float fade[2];                           // +0x2C, +0x30: 1.0 from the constructor; both 1 - 0.98 * a^2
    uint8_t unknown_0x34[0x04];
    // +0x38: a collision entry (collision::Entry, 0x24 bytes: to the end of this entry), which 0x0003BBA0 puts on the
    // world's list (0x000162A0) while this is the entry at the cursor. The constructor sets its first two dwords to
    // 0x400000 and 0x200000, and its third (+0x40) to a handle it gets from the world (0x00019680).
    uint8_t collision_0x38[0x08];
    xmem::GuestAddr handle;                  // +0x40: freed through the world (0x00019760) by the destructor
    uint8_t collision_0x44[0x18];
};
static_assert(sizeof(Checkpoint) == 0x5C && offsetof(Checkpoint, key_a) == 0x0C &&
                  offsetof(Checkpoint, key_b) == 0x10 && offsetof(Checkpoint, state) == 0x18,
              "the entry 0x0003BD80 writes");
static_assert(offsetof(Checkpoint, frame) == 0x1C && offsetof(Checkpoint, dword_0x20) == 0x20 &&
                  offsetof(Checkpoint, timer) == 0x24 && offsetof(Checkpoint, scale) == 0x28 &&
                  offsetof(Checkpoint, fade) == 0x2C && offsetof(Checkpoint, collision_0x38) == 0x38 &&
                  offsetof(Checkpoint, handle) == 0x40,
              "the fields 0x0003BB10, 0x0003BBA0 and 0x0003BC80 use");
// Where the collision entry starts in a checkpoint entry (0x0003BBDA: LEA EDX,[EDI + ECX + 0x38]).
constexpr uint32_t kCheckpointCollisionEntry = 0x38;

// Checkpoint::state: an entry becomes current when it is at the cursor (0x0003BBA0), taken (0x0003BD80), and gone when
// its timer has run out (0x0003BBA0).
constexpr uint32_t kCheckpointWaiting = 0;
constexpr uint32_t kCheckpointCurrent = 1;
constexpr uint32_t kCheckpointTaken = 2;
constexpr uint32_t kCheckpointGone = 3;

struct Checkpoints {
    task::Task task;                         // the root class (0x00012100)
    uint8_t unknown_0x40[0x04];
    uint32_t cursor;                         // +0x44: the next entry to take
    uint32_t count;                          // +0x48: not used by take
    uint8_t unknown_0x4c[0x04];
    xmem::GuestAddr entries;                 // +0x50: Checkpoint[count], from malloc
    uint8_t unknown_0x54[0x04];              // +0x54: an animation from 0x00025700 (not used here)
    xmem::GuestAddr animation;               // +0x58: the animation (motion::AnimationHeader) 0x0003BC80 steps through
};
static_assert(offsetof(Checkpoints, cursor) == 0x44 && offsetof(Checkpoints, count) == 0x48 &&
                  offsetof(Checkpoints, entries) == 0x50 && offsetof(Checkpoints, animation) == 0x58,
              "the fields 0x0003BD80, 0x0003BB10, 0x0003BBA0 and 0x0003BC80 use");
constexpr xmem::GuestAddr kCheckpointsVtable = 0x001CA3E8;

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

// The checkpoints' task methods (checkpoints_task.cpp).
// 0x0003BB10, thiscall with no stack arguments (fastcall of the object): the destructor. Stores the vtable, frees each
// entry's handle through the collision world and then the entries, and runs the root class's destructor, whose EAX
// (the task manager's address) it returns.
xmem::GuestAddr destroy_checkpoints(Checkpoints* self);
// 0x0003C040, thiscall (RET 4): the scalar deleting destructor (vtable slot 0): the destructor, then free(self) when
// bit 0 of `flags` is set. Returns `self`.
Checkpoints* delete_checkpoints(Checkpoints* self, uint32_t flags);
// 0x0003BBA0, fastcall of the object (vtable slot 1): the entry at the cursor becomes current and goes on the collision
// world's list; each taken entry's timer counts down and sets its scale and fades, and one whose timer has run out is
// gone. Returns the count (EAX).
uint32_t update_checkpoints(Checkpoints* self);
// 0x0003BC80, fastcall of the object (vtable slot 2): every entry's frame steps 0.5 through the animation, looping.
// Returns the count (EAX).
uint32_t animate_checkpoints(Checkpoints* self);
// 0x0003BE60, cdecl: kills the game's checkpoints (task 0x19B5) and all their children, if they exist. Its one caller
// (0x0005A430) jumps to code that overwrites EAX.
void kill_checkpoints_in_game();

// --- The light ---

struct Light {
    task::Task task;                         // the root class (0x00012100)
    uint8_t unknown_0x40[0x04];
    uint32_t colour;                         // +0x44: 0xFFFFFF from the constructor (0x0003E430 sets it)
    uint8_t unknown_0x48[0x04];              // +0x48: a second colour (0x0003E440 sets it)
    Vector3 direction;                       // +0x4C: (-0.4163, -0.7199, -0.6334) from the constructor
    uint8_t unknown_0x58[0x10];
};
static_assert(sizeof(Light) == 0x68 && offsetof(Light, colour) == 0x44 && offsetof(Light, direction) == 0x4C,
              "0x0004ED48 allocates 0x68 bytes");
constexpr xmem::GuestAddr kLightVtable = 0x001CA4C8;
// The constructor's direction, as the dwords it stores (0x0003E60F-0x0003E61D), and its colour (0x0003E624).
constexpr uint32_t kLightDirectionBits[3] = {0xBED52546, 0xBF384B5E, 0xBF222681};
constexpr uint32_t kLightColour = 0x00FFFFFF;

// The scene object whose light vectors 0x0003E450 writes: its address is at 0x00251D7C.
constexpr xmem::GuestAddr kSceneObject = 0x00251D7C;
constexpr uint32_t kSceneLightVector = 0x578;          // and 0x588 the second
constexpr xmem::GuestAddr kLightAxes = 0x001F8B9C;     // two Vector3 (16 bytes apart): (1, 0, 0) and (0, -1, 0)

void update_light(Light* self);   // 0x0003E450, thiscall (no stack arguments)

// The light's task methods (light_task.cpp).
// 0x0003E5F0, thiscall (RET 0xC): the constructor. The root class's constructor with the same arguments, then the
// vtable, the direction and the colour. Returns `self`.
Light* construct_light(Light* self, task::Task* parent, int32_t id, uint32_t flags);
// 0x0003E420, fastcall of the object: the destructor. Stores the vtable and runs the root class's destructor (a JMP to
// 0x00011000), whose EAX (the task manager's address) it returns.
xmem::GuestAddr destroy_light(Light* self);
// 0x0003E640, thiscall (RET 4): the scalar deleting destructor (vtable slot 0). Returns `self`.
Light* delete_light(Light* self, uint32_t flags);

}  // namespace game::text
