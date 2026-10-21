// The particle sprites' texture coordinates (0x0005FAF0, 0x0005FC40), on guest memory holding an emitter with an atlas, a
// vertex template and the vertex buffers.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "model_fixture.h"

namespace md = game::model;

namespace {

constexpr xmem::GuestAddr kQuads = test_support::ModelFixture::kSpare + 0x1000;
constexpr xmem::GuestAddr kTriangles = test_support::ModelFixture::kSpare + 0x2000;
constexpr xmem::GuestAddr kStarts = test_support::ModelFixture::kSpare + 0x3000;

struct SpriteFixture : test_support::ModelFixture {
    SpriteFixture() {
        md::Emitter& e = emitter();
        e.definition.atlas_columns = 4;
        e.definition.atlas_rows = 4;
        e.quad_vertices = kQuads;
        e.triangle_vertices = kTriangles;
        e.frame_starts = xmem::GuestPtr<uint8_t>::at(kStarts);
        // The template: 20 dwords with distinguishable values.
        for (uint32_t i = 0; i < 20; ++i) at<uint32_t>(md::kQuadTemplate + 4 * i) = 0x1000u + i;
        std::memset(&at<uint8_t>(kQuads), 0xEE, 0x200);
        std::memset(&at<uint8_t>(kTriangles), 0xEE, 0x400);
    }
    float quad_float(uint32_t slot, uint32_t vertex, uint32_t field) {
        return at<float>(kQuads + slot * 0x50 + vertex * 0x14 + field);
    }
    float triangle_float(uint32_t slot, uint32_t vertex, uint32_t field) {
        return at<float>(kTriangles + slot * 0x90 + vertex * 0x18 + field);
    }
};

}  // namespace

TEST_CASE("model sprites: a particle with no frame period keeps its start frame, and the quad is that cell") {
    SpriteFixture f;
    f.particle(0).frame_period = 0;
    f.at<uint8_t>(kStarts) = 6;   // column 2, row 1 of a 4 x 4 atlas
    md::write_sprite_quad(&f.emitter(), 0, 0);
    CHECK(f.quad_float(0, 0, 0xC) == 0.5f);
    CHECK(f.quad_float(0, 0, 0x10) == 0.25f);
    CHECK(f.quad_float(0, 1, 0xC) == 0.75f);
    CHECK(f.quad_float(0, 1, 0x10) == 0.25f);
    CHECK(f.quad_float(0, 2, 0xC) == 0.5f);
    CHECK(f.quad_float(0, 2, 0x10) == 0.5f);
    CHECK(f.quad_float(0, 3, 0xC) == 0.75f);
    CHECK(f.quad_float(0, 3, 0x10) == 0.5f);
    // The other dwords are the template's; nothing past the quad is written.
    CHECK(f.dword(kQuads + 0x00) == 0x1000u);
    CHECK(f.dword(kQuads + 0x14) == 0x1005u);
    CHECK(f.dword(kQuads + 0x3C) == 0x100Fu);
    CHECK(f.dword(kQuads + 0x50) == 0xEEEEEEEEu);
}

TEST_CASE("model sprites: the frame advances with age, wraps around or stops at the last row, and a slot is 0x50 bytes") {
    SpriteFixture f;
    md::Particle& p = f.particle(2);
    p.frame_period = 10;
    p.age = 25;   // 2 frames on
    f.at<uint8_t>(kStarts + 2) = 6;
    f.emitter().definition.atlas_rows = 2;
    f.emitter().definition.wrap_frames = 1;
    md::write_sprite_quad(&f.emitter(), 3, 2);   // frame 8 % 2 = 0: the first cell
    CHECK(f.quad_float(3, 0, 0xC) == 0.0f);
    CHECK(f.quad_float(3, 0, 0x10) == 0.0f);
    CHECK(f.quad_float(3, 3, 0xC) == 0.25f);
    CHECK(f.dword(kQuads + 3 * 0x50) == 0x1000u);
    f.emitter().definition.wrap_frames = 0;
    md::write_sprite_quad(&f.emitter(), 3, 2);   // frame 8 >= 2 rows: the last, 1: column 1, row 0
    CHECK(f.quad_float(3, 0, 0xC) == 0.25f);
    CHECK(f.quad_float(3, 0, 0x10) == 0.0f);
    // Only the low byte of the sum counts: 250 + 10 wraps to 4.
    f.at<uint8_t>(kStarts + 2) = 250;
    p.age = 100;
    f.emitter().definition.atlas_rows = 100;
    md::write_sprite_quad(&f.emitter(), 0, 2);   // frame (10 + 250) & 255 = 4: column 0, row 1
    CHECK(f.quad_float(0, 0, 0xC) == 0.0f);
    CHECK(f.quad_float(0, 0, 0x10) == 0.25f);
}

TEST_CASE("model sprites: zero sizes count as one and the step is a float 1 / columns") {
    SpriteFixture f;
    f.emitter().definition.atlas_columns = 0;
    f.emitter().definition.atlas_rows = 0;
    f.particle(0).frame_period = 0;
    f.at<uint8_t>(kStarts) = 7;
    md::write_sprite_quad(&f.emitter(), 0, 0);   // one column: column 0, row 7, step 1
    CHECK(f.quad_float(0, 0, 0xC) == 0.0f);
    CHECK(f.quad_float(0, 0, 0x10) == 7.0f);
    CHECK(f.quad_float(0, 3, 0xC) == 1.0f);
    CHECK(f.quad_float(0, 3, 0x10) == 8.0f);
    // 3 columns: the step is the float 0.3333333432674408; the next U is its double sum, then a float.
    f.emitter().definition.atlas_columns = 3;
    f.at<uint8_t>(kStarts) = 5;   // column 2, row 1
    md::write_sprite_quad(&f.emitter(), 0, 0);
    const double step = double(0.3333333432674408f);
    CHECK(f.quad_float(0, 0, 0xC) == float(2 * step));
    CHECK(f.quad_float(0, 0, 0x10) == float(1 * step));
    CHECK(f.quad_float(0, 1, 0xC) == float(step + 2 * step));
    CHECK(f.quad_float(0, 2, 0x10) == float(double(float(1 * step)) + step));
}

TEST_CASE("model sprites: the triangles carry the cell's corners in the order of the original") {
    SpriteFixture f;
    f.particle(0).frame_period = 0;
    f.at<uint8_t>(kStarts) = 6;
    md::write_sprite_triangles(&f.emitter(), 1, 0);
    // U = 0.5, V = 0.25, step = 0.25: the corners (U, V + step), (U, V), (U + step, V), then (U, V + step), (U + step, V),
    // (U + step, V + step).
    const float expected[6][2] = {{0.5f, 0.5f}, {0.5f, 0.25f}, {0.75f, 0.25f}, {0.5f, 0.5f}, {0.75f, 0.25f}, {0.75f, 0.5f}};
    for (uint32_t i = 0; i < 6; ++i) {
        CAPTURE(i);
        CHECK(f.triangle_float(1, i, 0x10) == expected[i][0]);
        CHECK(f.triangle_float(1, i, 0x14) == expected[i][1]);
    }
    // Nothing else of the slot is written.
    CHECK(f.dword(kTriangles + 0x90 + 0x00) == 0xEEEEEEEEu);
    CHECK(f.dword(kTriangles + 0x90 + 0x8C + 4) == 0xEEEEEEEEu);
    CHECK(f.dword(kTriangles) == 0xEEEEEEEEu);
}

TEST_CASE("model sprites: the triangle's V sum keeps the unrounded V") {
    SpriteFixture f;
    f.emitter().definition.atlas_columns = 3;
    f.particle(0).frame_period = 0;
    f.at<uint8_t>(kStarts) = 5;   // row 1
    md::write_sprite_triangles(&f.emitter(), 0, 0);
    const double step = double(0.3333333432674408f);
    CHECK(f.triangle_float(0, 0, 0x14) == float(step + 1 * step));
    CHECK(f.triangle_float(0, 2, 0x10) == float(2 * step + step));
}
