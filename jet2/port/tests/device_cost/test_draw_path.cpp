// The cheaper forms of what every draw asks in host/device.cpp: comparing state blocks, looking up the vertex
// program's object, and whether widescreen placement needs to run the program over the vertices.
#include "doctest.h"

#include <string.h>

#include <vector>

#include "compare.h"
#include "handle_memo.h"
#include "placement.h"
#include "temporary_rows.h"

using namespace jet2::device;

TEST_CASE("two blocks differ exactly when a byte of them does, at every length and alignment") {
    std::vector<uint8_t> a(300), b(300);
    for (size_t i = 0; i < a.size(); i++) a[i] = b[i] = uint8_t(i * 7);
    for (size_t offset = 0; offset < 4; offset++)
        for (size_t length = 0; length <= 208; length++) {
            CHECK_FALSE(words_differ(a.data() + offset, b.data() + offset, length));
            if (!length) continue;
            for (size_t at : { size_t(0), length / 2, length - 1 }) {
                b[offset + at] ^= 0x80;
                CHECK(words_differ(a.data() + offset, b.data() + offset, length));
                b[offset + at] ^= 0x80;
            }
            b[offset + length] ^= 1;   // past the end
            CHECK_FALSE(words_differ(a.data() + offset, b.data() + offset, length));
            b[offset + length] ^= 1;
        }
}

TEST_CASE("the portable compare and the one in use agree on every block") {
    std::vector<uint8_t> a(300), b(300);
    uint32_t state = 12345;
    for (int round = 0; round < 2000; round++) {
        for (size_t i = 0; i < a.size(); i++) {
            state = state * 1664525u + 1013904223u;   // (a linear congruential step: any spread of bytes will do)
            a[i] = uint8_t(state >> 24);
            b[i] = (state & 0x700) ? a[i] : uint8_t(a[i] ^ 0x10);   // about one byte in eight differs
        }
        const size_t offset = state % 5, length = (state >> 8) % 257;
        CHECK(words_differ(a.data() + offset, b.data() + offset, length) ==
              words_differ_portable(a.data() + offset, b.data() + offset, length));
    }
}

TEST_CASE("the compare of aligned words answers as the portable one, at every count") {
    alignas(16) uint32_t a[160], b[160];
    for (size_t i = 0; i < 160; i++) a[i] = b[i] = uint32_t(i) * 2654435761u + 17;
    for (size_t words = 0; words <= 150; words++) {
        CHECK_FALSE(aligned_words_differ(a, b, words));
        for (size_t at = 0; at < words; at++) {
            b[at] ^= 1u << (at % 32);
            CHECK(aligned_words_differ(a, b, words));
            b[at] ^= 1u << (at % 32);
        }
        b[words] ^= 0x100;   // past the end
        CHECK_FALSE(aligned_words_differ(a, b, words));
        b[words] ^= 0x100;
    }
}

TEST_CASE("the compare of aligned words takes blocks that are not aligned as well") {
    alignas(16) uint32_t a[64], b[64];
    for (size_t i = 0; i < 64; i++) a[i] = b[i] = uint32_t(i) * 40503u;
    for (size_t first_a = 0; first_a < 4; first_a++)
        for (size_t first_b = 0; first_b < 4; first_b++) {
            for (size_t i = 0; i < 40; i++) b[first_b + i] = a[first_a + i];
            CHECK_FALSE(aligned_words_differ(a + first_a, b + first_b, 40));
            b[first_b + 39] ^= 0x80000000u;
            CHECK(aligned_words_differ(a + first_a, b + first_b, 40));
            for (size_t i = 0; i < 64; i++) b[i] = a[i];
        }
}

TEST_CASE("the self-check of the compare passes") {
    CHECK(compare_self_check());
}

TEST_CASE("a handle's object is looked up once until the handles change") {
    HandleGenerations handles;
    HandleMemo memo;
    int first = 0, second = 0, lookups = 0;
    void * current = &first;
    const auto look_up = [&](uint32_t) {
        lookups++;
        return current;
    };
    CHECK(memo.find(handles, 0x10, look_up) == &first);
    CHECK(memo.find(handles, 0x10, look_up) == &first);
    CHECK(lookups == 1);
    CHECK(memo.find(handles, 0x20, look_up) == &first);
    CHECK(lookups == 2);
    // the handle's object is deleted and its index given to another
    current = &second;
    handles.changed();
    CHECK(memo.find(handles, 0x20, look_up) == &second);
    CHECK(lookups == 3);
}

TEST_CASE("handle 0 is looked up like any other") {
    HandleGenerations handles;
    HandleMemo memo;
    int lookups = 0;
    memo.find(handles, 0, [&](uint32_t) {
        lookups++;
        return nullptr;
    });
    CHECK(lookups == 1);
}

TEST_CASE("only a picture of the scene, or a flat full-view quad of one colour, may be stretched") {
    // textured: stretched only when it shows the scene, whatever the rest
    CHECK(may_stretch(true, true, false, false, true, false));
    CHECK_FALSE(may_stretch(true, false, true, true, false, true));
    // of one colour: needs the whole viewport, and a quad transformed by the game, unlit, or a menu's
    CHECK(may_stretch(false, false, true, true, true, false));
    CHECK(may_stretch(false, false, true, false, false, false));
    CHECK(may_stretch(false, false, true, false, true, true));
    CHECK_FALSE(may_stretch(false, false, true, false, true, false));
    CHECK_FALSE(may_stretch(false, false, false, true, false, true));
}

TEST_CASE("the boost's view of its square target is the rows the screen shows, over the whole width") {
    CHECK(boost_view(0, 64, 512, 384, 512, 512));
    CHECK_FALSE(boost_view(0, 0, 512, 512, 512, 512));   // the whole target
    CHECK_FALSE(boost_view(0, 0, 256, 256, 512, 512));   // character select's second view, in a corner
    CHECK_FALSE(boost_view(0, 64, 256, 384, 512, 512));
    CHECK_FALSE(boost_view(128, 64, 384, 384, 512, 512));
    CHECK_FALSE(boost_view(0, 60, 640, 360, 640, 480));  // of the back buffer: other rows
}

TEST_CASE("a draw with a vertex on the picture cannot lie off it") {
    CHECK(on_picture(-5, 3, 640));
    CHECK(on_picture(600, 700, 640));
    CHECK_FALSE(on_picture(-50, 0, 640));
    CHECK_FALSE(on_picture(640, 700, 640));
}

static float sum_inside(float (*table)[4], bool write) {
    const float scale[4] = {1, 2, 3, 4}, offset[4] = {5, 6, 7, 8};
    TemporaryRows rows;
    if (write) rows.write(table + 1, scale, offset);
    return table[1][0] + table[2][3];   // leaves from inside the scope: the rows come back on this path too
}

TEST_CASE("two rows of a table are written for a scope and put back on every way out of it") {
    float table[4][4], original[4][4];
    for (int i = 0; i < 16; i++) table[i / 4][i % 4] = float(100 + i);
    memcpy(original, table, sizeof table);
    CHECK(sum_inside(table, true) == 1 + 8);
    CHECK(memcmp(table, original, sizeof table) == 0);
    CHECK(sum_inside(table, false) == 104 + 111);
    CHECK(memcmp(table, original, sizeof table) == 0);
}
