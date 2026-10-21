// The blend of two emitter definitions (0x00060E80), on guest memory holding the constant 1.0 it reads and an emitter.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "model/model.h"

namespace md = game::model;

namespace {

constexpr xmem::GuestAddr kEmitter = 0x00290000;

struct BlendFixture : test_support::GuestMemory {
    BlendFixture() : GuestMemory(0x001C4000, 0x00292000) { at<float>(md::kOne) = 1.0f; }
    md::Emitter& emitter() { return at<md::Emitter>(kEmitter); }
    void blend() { md::blend_definitions(&emitter()); }
};

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

}  // namespace

TEST_CASE("model blend: the layout is the original's offsets") {
    CHECK(offsetof(md::Emitter, definition) + offsetof(md::Definition, blended_floats_a) == 0x294);
    CHECK(offsetof(md::Emitter, blend_from) + offsetof(md::Definition, blended_floats_a) == 0x900);
    CHECK(offsetof(md::Emitter, blend_to) + offsetof(md::Definition, blended_floats_a) == 0xF6C);
    CHECK(offsetof(md::Emitter, definition) + offsetof(md::Definition, key_values) == 0x2B8);
    CHECK(offsetof(md::Emitter, definition) + offsetof(md::Definition, colour_keys) == 0x2E8);
    CHECK(offsetof(md::Emitter, definition) + offsetof(md::Definition, blended_int_2dc) == 0x458);
}

TEST_CASE("model blend: floats are (1 - w) * a + w * b in doubles, rounded to a float once") {
    BlendFixture f;
    md::Emitter& e = f.emitter();
    e.blend_factor = 0.7f;
    e.blend_from.blended_float_1fc = -5.2407073974609375f;
    e.blend_to.blended_float_1fc = 0.8845844864845276f;
    f.blend();
    // Worked in doubles: (1 - 0.699999988079071) * -5.2407073974609375 + 0.699999988079071 * 0.8845844864845276; in
    // floats the last bit would be 5 and not 4.
    CHECK(bits(e.definition.blended_float_1fc) == 0xbf73f804u);
}

TEST_CASE("model blend: integers are the truncation of the double blend") {
    BlendFixture f;
    md::Emitter& e = f.emitter();
    e.blend_factor = 0.3f;
    e.blend_from.blended_int_210 = 1000000007;
    e.blend_to.blended_int_210 = -999999937;
    f.blend();
    // 0.7000000119 * 1000000007 + 0.3000000119 * -999999937 = 399999999.958...: toward zero 399999999 (single floats
    // would give 400000000).
    CHECK(e.definition.blended_int_210 == 399999999);
    // Negative results truncate toward zero too.
    e.blend_factor = 0.5f;
    e.blend_from.blended_int_21c = -10;
    e.blend_to.blended_int_21c = -11;
    f.blend();
    CHECK(e.definition.blended_int_21c == -10);   // -10.5
}

TEST_CASE("model blend: w of 0 and 1 give the ends, and a signed zero's sum with +0") {
    BlendFixture f;
    md::Emitter& e = f.emitter();
    e.blend_from.blended_floats_b[1] = -0.0f;
    e.blend_to.blended_floats_b[1] = 3.0f;
    e.blend_from.blended_floats_c[2] = 2.5f;
    e.blend_to.blended_floats_c[2] = 7.0f;
    e.blend_factor = 0.0f;
    f.blend();
    CHECK(bits(e.definition.blended_floats_b[1]) == 0u);   // -0.0 + 0 * 3.0 = +0.0
    CHECK(e.definition.blended_floats_c[2] == 2.5f);
    e.blend_factor = 1.0f;
    f.blend();
    CHECK(e.definition.blended_floats_b[1] == 3.0f);
    CHECK(e.definition.blended_floats_c[2] == 7.0f);
}

TEST_CASE("model blend: every blended field, and only those, are written") {
    BlendFixture f;
    md::Emitter& e = f.emitter();
    std::memset(static_cast<void*>(&e), 0xAB, 0x1560);   // the guest bytes, poisoned (Emitter is an Xbox-layout record)
    e.blend_factor = 0.5f;
    // Set the sources of the blended fields to 2.0f / 4.0f (floats) and 20 / 40 (ints) and see 3.0f and 30.
    for (int key = 0; key < 3; ++key) {
        for (int c = 0; c < 2; ++c) {
            e.blend_from.key_values[key][c] = 2.0f;
            e.blend_to.key_values[key][c] = 4.0f;
        }
        for (int c = 0; c < 4; ++c) {
            e.blend_from.colour_keys[key][c] = 20;
            e.blend_to.colour_keys[key][c] = 40;
        }
    }
    e.blend_from.blended_int_2dc = 20;
    e.blend_to.blended_int_2dc = 40;
    e.blend_from.blended_float_2d8 = 2.0f;
    e.blend_to.blended_float_2d8 = 4.0f;
    // Remember what the unblended neighbours hold.
    const uint32_t before_z = bits(e.definition.key_values[0][2]);
    const uint32_t before_unknown = e.definition.component_times[0][0];
    f.blend();
    for (int key = 0; key < 3; ++key) {
        CHECK(e.definition.key_values[key][0] == 3.0f);
        CHECK(e.definition.key_values[key][1] == 3.0f);
        for (int c = 0; c < 4; ++c) CHECK(e.definition.colour_keys[key][c] == 30);
    }
    CHECK(e.definition.blended_int_2dc == 30);
    CHECK(e.definition.blended_float_2d8 == 3.0f);
    // The third component of a key and the time tables are not blended.
    CHECK(bits(e.definition.key_values[0][2]) == before_z);
    CHECK(e.definition.component_times[0][0] == int32_t(before_unknown));
    CHECK(e.blend_from.key_values[0][0] == 2.0f);   // the sources are read only
}
