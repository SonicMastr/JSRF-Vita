// The Vita's buttons drawn into the HUD's sprite sheet (game/button_pictures.h), on a sheet made here.
#include "../../game/button_pictures.h"

#include <cstring>
#include <vector>

#include "doctest.h"

namespace {

using jet2::ButtonFace;
using jet2::Colour;

constexpr unsigned SIZE = jet2::HUD_SHEET_SIZE;

// Every block its own colours and alpha, so that a changed one shows
std::vector<uint8_t> some_sheet() {
    std::vector<uint8_t> sheet(SIZE * SIZE);
    uint32_t state = 12345;
    for (uint8_t & byte : sheet) byte = (uint8_t)((state = state * 1103515245u + 12345u) >> 16);
    return sheet;
}

Colour texel(const std::vector<uint8_t> & sheet, int x, int y) {
    Colour texels[16];
    jet2::read_block(&sheet[jet2::block_at(x, y)] + 8, texels);
    return texels[(y & 3) * 4 + (x & 3)];
}

int distance(Colour a, Colour b) {
    auto part = [](int p, int q) { return (p - q) * (p - q); };
    return part(a.r, b.r) + part(a.g, b.g) + part(a.b, b.b);
}

bool symbol_at(const std::vector<uint8_t> & sheet, const ButtonFace & face, float right, float down) {
    const jet2::Texels & place = face.place;
    float half = place.height * 0.5f;
    Colour there = texel(sheet, (int)(place.x + place.width * 0.5f + right * half), (int)(place.y + half + down * half));
    return distance(there, jet2::symbol_colour(face.button)) < distance(there, Colour{40, 40, 46});
}

bool on_a_group(int block_x, int block_y) {
    for (const jet2::ButtonBorder & border : jet2::BUTTON_BORDERS)
        for (int i = 0; i < 16; i++)
            if (border.place.has(block_x + i % 4, block_y + i / 4)) return true;
    return false;
}

}  // namespace

TEST_CASE("each face shows its own symbol") {
    std::vector<uint8_t> sheet = some_sheet();
    REQUIRE(jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY, SIZE, jet2::HUD_SHEET_FLAGS, sheet.data()));
    for (const ButtonFace & face : jet2::BUTTON_FACES) {
        CAPTURE(face.place.x);
        CAPTURE(face.place.y);
        using jet2::VitaButton;
        const bool centre = symbol_at(sheet, face, 0.0f, 0.0f), corner = symbol_at(sheet, face, -0.43f, -0.43f);
        CHECK(centre == (face.button == VitaButton::Cross));
        const bool cornered = face.button == VitaButton::Cross || face.button == VitaButton::Square;
        // the small circle's line is less than a texel from there
        if (cornered || face.place.height >= 30) CHECK(corner == cornered);
        if (!cornered) CHECK(symbol_at(sheet, face, 0.53f, 0.0f) == (face.button == VitaButton::Circle));
        CHECK_FALSE(symbol_at(sheet, face, -0.9f, -0.9f));   // the face's corners are plain
        CHECK_FALSE(symbol_at(sheet, face, 0.8f, 0.8f));
    }
}

TEST_CASE("the disc's A, B, X and Y are Cross, Circle, Square and Triangle") {
    using jet2::VitaButton;
    const VitaButton order[] = {VitaButton::Cross, VitaButton::Circle, VitaButton::Cross,
                                VitaButton::Circle, VitaButton::Square, VitaButton::Triangle};
    int i = 0;
    for (const ButtonFace & face : jet2::BUTTON_FACES) CHECK(face.button == order[i++]);
    CHECK(i == 6);
}

TEST_CASE("the rest of the sheet and every alpha stay") {
    const std::vector<uint8_t> before = some_sheet();
    std::vector<uint8_t> after = before;
    jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY, SIZE, jet2::HUD_SHEET_FLAGS, after.data());
    int changed = 0;
    for (int y = 0; y < (int)SIZE; y += 4)
        for (int x = 0; x < (int)SIZE; x += 4) {
            size_t at = jet2::block_at(x, y);
            CHECK_FALSE(memcmp(&before[at], &after[at], 8));   // DXT3's alpha
            bool same = !memcmp(&before[at + 8], &after[at + 8], 8);
            if (!on_a_group(x, y)) CHECK(same);
            changed += !same;
        }
    CHECK(changed > 100);
}

TEST_CASE("the borders are light all the way round, whatever colours were mixed into them") {
    std::vector<uint8_t> sheet = some_sheet();
    jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY, SIZE, jet2::HUD_SHEET_FLAGS, sheet.data());
    const jet2::Texels & large = jet2::BUTTON_BORDERS[0].place;
    for (int x = 4; x < 64; x++) {   // the blocks that hold nothing but the group
        CAPTURE(x);
        CHECK(distance(texel(sheet, x, large.y), Colour{255, 255, 255}) < 200);
        CHECK(distance(texel(sheet, x, large.y + large.height - 1), Colour{255, 255, 255}) < 200);
    }
}

TEST_CASE("texels beside a group in its blocks keep their colour") {
    std::vector<uint8_t> sheet(SIZE * SIZE, 0);   // black
    jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY, SIZE, jet2::HUD_SHEET_FLAGS, sheet.data());
    CHECK(distance(texel(sheet, 0, 470), Colour{0, 0, 0}) < 200);
    CHECK(distance(texel(sheet, 67, 470), Colour{0, 0, 0}) < 200);
}

TEST_CASE("a sheet that is loaded twice from the same memory looks the same") {
    std::vector<uint8_t> once = some_sheet();
    jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY, SIZE, jet2::HUD_SHEET_FLAGS, once.data());
    std::vector<uint8_t> twice = once;
    jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY, SIZE, jet2::HUD_SHEET_FLAGS, twice.data());
    for (const ButtonFace & face : jet2::BUTTON_FACES)
        for (int y = face.place.y + 4; y < face.place.y + face.place.height - 4; y++)
            for (int x = face.place.x + 4; x < face.place.x + face.place.width - 4; x++)
                CHECK(distance(texel(once, x, y), texel(twice, x, y)) == 0);
}

TEST_CASE("another texture, size or format is left alone") {
    const std::vector<uint8_t> before = some_sheet();
    std::vector<uint8_t> after = before;
    CHECK_FALSE(jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY + 1, SIZE, jet2::HUD_SHEET_FLAGS, after.data()));
    CHECK_FALSE(jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY, SIZE / 2, jet2::HUD_SHEET_FLAGS, after.data()));
    CHECK_FALSE(jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY, SIZE, 0x105, after.data()));
    CHECK_FALSE(jet2::draw_vita_buttons(jet2::HUD_SHEET_KEY, SIZE, jet2::HUD_SHEET_FLAGS, nullptr));
    CHECK(before == after);
}
