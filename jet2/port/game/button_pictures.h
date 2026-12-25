// The Vita's buttons in place of the Xbox pad's in the HUD's sprite sheet. The disc has pictures of those in this one
// texture only: A and B side by side, which stand beside YES and NO, and a small row of A, B, X and Y. The sheet is
// changed in memory when the game loads it: each face is painted over with a dark one that has the Vita's symbol. The
// symbols are drawn from their outlines here, so nothing of the disc's art is needed or kept.
#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>

namespace jet2 {

// The sheet's record in Disp/SprNorm*.dat, Garage/Garage*.dat and Mark/tex_*.dat: its key, its width and height, and its
// flags (6 with 0x100: DXT3; no smaller levels, which would be 0x400).
constexpr uint32_t HUD_SHEET_KEY = 0x3300DB46;
constexpr unsigned HUD_SHEET_SIZE = 512;
constexpr uint32_t HUD_SHEET_FLAGS = 0x106;

enum class VitaButton { Cross, Circle, Square, Triangle };

struct Colour {
    int r, g, b;
};

struct Texels {   // a rectangle of the sheet
    int x, y, width, height;
    constexpr bool has(int at_x, int at_y) const { return at_x >= x && at_x < x + width && at_y >= y && at_y < y + height; }
};

struct ButtonFace {
    Texels place;
    VitaButton button;
};

// Where the disc's faces are. The game cuts a round button out of the middle of each.
constexpr ButtonFace BUTTON_FACES[] = {
    {{4, 461, 30, 30}, VitaButton::Cross},    // A, the large one
    {{34, 461, 30, 30}, VitaButton::Circle},  // B, the large one
    {{3, 312, 18, 18}, VitaButton::Cross},    // A of the row
    {{21, 312, 17, 18}, VitaButton::Circle},  // B
    {{38, 312, 18, 18}, VitaButton::Square},  // X
    {{56, 312, 17, 18}, VitaButton::Triangle} // Y
};

// The light border round each group. It is painted again too: the disc's blocks mixed the green of A into it.
struct ButtonBorder {
    Texels place;
    Colour colour;
};
constexpr ButtonBorder BUTTON_BORDERS[] = {{{2, 460, 64, 32}, {255, 255, 255}}, {{1, 312, 73, 19}, {225, 219, 232}}};

inline Colour symbol_colour(VitaButton button) {
    switch (button) {
    case VitaButton::Cross: return {128, 176, 240};
    case VitaButton::Circle: return {255, 96, 96};
    case VitaButton::Square: return {248, 136, 208};
    default: return {72, 224, 168};
    }
}

// A symbol's reach from the middle of its face, and half the width of its line, in halves of the face's height
constexpr float SYMBOL_RADIUS = 0.56f;
constexpr float SYMBOL_LINE = 0.085f;

inline float distance_to_line(float x, float y, float ax, float ay, float bx, float by) {
    float along = ((x - ax) * (bx - ax) + (y - ay) * (by - ay)) / ((bx - ax) * (bx - ax) + (by - ay) * (by - ay));
    along = along < 0.0f ? 0.0f : along > 1.0f ? 1.0f : along;
    return std::hypot(x - ax - along * (bx - ax), y - ay - along * (by - ay));
}

// How far a point is from the middle of the symbol's line. x to the right and y down, from the middle of the face.
inline float distance_to_symbol(VitaButton button, float x, float y) {
    const float r = SYMBOL_RADIUS;
    switch (button) {
    case VitaButton::Cross: {
        const float arm = r * 0.76f;
        return std::fmin(distance_to_line(x, y, -arm, -arm, arm, arm), distance_to_line(x, y, arm, -arm, -arm, arm));
    }
    case VitaButton::Circle:
        return std::fabs(std::hypot(x, y) - r * 0.94f);
    case VitaButton::Square: {
        const float side = r * 0.78f;
        return std::fmin(std::fmin(distance_to_line(x, y, -side, -side, side, -side), distance_to_line(x, y, -side, side, side, side)),
                         std::fmin(distance_to_line(x, y, -side, -side, -side, side), distance_to_line(x, y, side, -side, side, side)));
    }
    default: {
        // equal sides; the middle of its corners' circle is a little below the face's, so that it looks centred
        const float top = -r, base = r * 0.62f, side = (base - top) * 0.577f;
        return std::fmin(distance_to_line(x, y, -side, base, side, base),
                         std::fmin(distance_to_line(x, y, 0.0f, top, -side, base), distance_to_line(x, y, 0.0f, top, side, base)));
    }
    }
}

inline int between(int from, int to, float part) { return (int)((float)from + (float)(to - from) * part + 0.5f); }

// A texel of a face: dark, a little lighter towards the top left as the disc's faces are, with the symbol over it.
inline Colour face_texel(const ButtonFace & face, int x, int y) {
    const Texels & place = face.place;
    const float half = (float)place.height * 0.5f;
    const float right = ((float)(x - place.x) + 0.5f - (float)place.width * 0.5f) / half;
    const float down = ((float)(y - place.y) + 0.5f) / half - 1.0f;
    const float shade = (right + down + 2.0f) * 0.25f;
    const Colour ground = {between(62, 22, shade), between(62, 22, shade), between(70, 28, shade)};
    // one texel's width between the line and the ground is mixed
    float cover = (SYMBOL_LINE - distance_to_symbol(face.button, right, down)) * half + 0.5f;
    cover = cover < 0.0f ? 0.0f : cover > 1.0f ? 1.0f : cover;
    const Colour symbol = symbol_colour(face.button);
    return {between(ground.r, symbol.r, cover), between(ground.g, symbol.g, cover), between(ground.b, symbol.b, cover)};
}

// DXT3: a block of 4 x 4 texels is 16 bytes, 8 of alpha and 8 of colour: two colours in 5:6:5 bits, then two bits a
// texel that take the first, the second, or a colour a third or two thirds of the way between them.
constexpr size_t block_at(int x, int y) { return ((size_t)(y / 4) * (HUD_SHEET_SIZE / 4) + (size_t)(x / 4)) * 16; }

inline Colour from_565(unsigned bits) {
    return {(int)((bits >> 11) * 255 / 31), (int)((bits >> 5 & 63) * 255 / 63), (int)((bits & 31) * 255 / 31)};
}
inline unsigned to_565(Colour c) {
    return (unsigned)((c.r * 31 + 127) / 255) << 11 | (unsigned)((c.g * 63 + 127) / 255) << 5 | (unsigned)((c.b * 31 + 127) / 255);
}

inline void palette_of(unsigned first, unsigned second, Colour (&palette)[4]) {
    const Colour a = from_565(first), b = from_565(second);
    palette[0] = a;
    palette[1] = b;
    palette[2] = {(2 * a.r + b.r) / 3, (2 * a.g + b.g) / 3, (2 * a.b + b.b) / 3};
    palette[3] = {(a.r + 2 * b.r) / 3, (a.g + 2 * b.g) / 3, (a.b + 2 * b.b) / 3};
}

inline int apart(Colour a, Colour b) {
    return (a.r - b.r) * (a.r - b.r) + (a.g - b.g) * (a.g - b.g) + (a.b - b.b) * (a.b - b.b);
}

inline void read_block(const uint8_t * colours, Colour (&texels)[16]) {
    Colour palette[4];
    palette_of(colours[0] | (unsigned)colours[1] << 8, colours[2] | (unsigned)colours[3] << 8, palette);
    for (int i = 0; i < 16; i++) texels[i] = palette[colours[4 + i / 4] >> (i % 4 * 2) & 3];
}

// The block's two colours are the two of its texels that are furthest apart: a face's block holds a dark ground and one
// brighter colour, the symbol's or the white border's.
inline void write_block(uint8_t * colours, const Colour (&texels)[16]) {
    int first = 0, second = 0, most = -1;
    for (int i = 0; i < 16; i++)
        for (int j = i; j < 16; j++)
            if (apart(texels[i], texels[j]) > most) most = apart(texels[i], texels[j]), first = i, second = j;
    unsigned a = to_565(texels[first]), b = to_565(texels[second]);
    if (a < b) { unsigned larger = b; b = a; a = larger; }
    Colour palette[4];
    palette_of(a, b, palette);
    colours[0] = (uint8_t)a, colours[1] = (uint8_t)(a >> 8), colours[2] = (uint8_t)b, colours[3] = (uint8_t)(b >> 8);
    for (int row = 0; row < 4; row++) {
        unsigned bits = 0;
        for (int column = 0; column < 4; column++) {
            unsigned nearest = 0;
            for (unsigned i = 1; i < 4; i++)
                if (apart(texels[row * 4 + column], palette[i]) < apart(texels[row * 4 + column], palette[nearest])) nearest = i;
            bits |= nearest << (column * 2);
        }
        colours[4 + row] = (uint8_t)bits;
    }
}

// The new colour of a texel of a border or a face, or the one it has.
inline Colour painted(const ButtonBorder & border, int x, int y, Colour now) {
    if (!border.place.has(x, y)) return now;
    for (const ButtonFace & face : BUTTON_FACES)
        if (face.place.has(x, y)) return face_texel(face, x, y);
    return border.colour;
}

// Paints the buttons into a texture the game is about to load, when it is the sheet. The alpha stays the disc's.
inline bool draw_vita_buttons(uint32_t key, unsigned size, uint32_t flags, uint8_t * texels) {
    if (key != HUD_SHEET_KEY || size != HUD_SHEET_SIZE || flags != HUD_SHEET_FLAGS || !texels) return false;
    for (const ButtonBorder & border : BUTTON_BORDERS) {
        const Texels & place = border.place;
        for (int block_y = place.y & ~3; block_y < place.y + place.height; block_y += 4)
            for (int block_x = place.x & ~3; block_x < place.x + place.width; block_x += 4) {
                uint8_t * colours = texels + block_at(block_x, block_y) + 8;
                Colour block[16];
                read_block(colours, block);
                for (int i = 0; i < 16; i++) block[i] = painted(border, block_x + i % 4, block_y + i / 4, block[i]);
                write_block(colours, block);
            }
    }
    return true;
}

}  // namespace jet2
