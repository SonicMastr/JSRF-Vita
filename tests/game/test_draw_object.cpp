// The drawing object's constructor (0x00048100) and the volume transform (0x0004A750), on guest memory; the transform
// runs through the matrix stack's current matrix.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "draw/draw.h"
#include "guest_memory.h"
#include "matrix_fixture.h"

using test_support::GuestMemory;

TEST_CASE("draw: construct_draw_object stores the vtable, the constants and the two callbacks") {
    namespace dr = game::draw;
    GuestMemory f(0x00230000, 0x00231000);
    constexpr xmem::GuestAddr kObject = 0x00230100;
    std::memset(&f.at<uint8_t>(kObject), 0xAA, 0x80);
    dr::DrawObject* o = &f.at<dr::DrawObject>(kObject);
    CHECK(dr::construct_draw_object(o) == o);
    // The 29 dwords the original writes, by offset.
    const struct {
        uint32_t offset, value;
    } expected[] = {{0x00, 0x001CAA8C}, {0x04, 0}, {0x08, 0}, {0x0C, 0}, {0x10, 0}, {0x18, 0}, {0x20, 0},
                    {0x24, 9}, {0x28, 0x3DA3D70A}, {0x2C, 0}, {0x30, 0}, {0x34, 0x3F800000}, {0x38, 0x3DA3D70A},
                    {0x3C, 0}, {0x40, 1}, {0x44, 0}, {0x48, 0x3F000000}, {0x4C, 0x3F000000}, {0x50, 0x3F000000},
                    {0x54, 0x3F000000}, {0x58, 0xBF800000}, {0x5C, 0}, {0x60, 0}, {0x64, 0x000476F0},
                    {0x68, 0x00047710}, {0x6C, 0}, {0x70, 0}};
    for (const auto& e : expected) {
        CAPTURE(e.offset);
        CHECK(f.dword(kObject + e.offset) == e.value);
    }
    CHECK(f.dword(kObject + 0x14) == 0xAAAAAAAAu);   // not written
    CHECK(f.dword(kObject + 0x1C) == 0xAAAAAAAAu);
    CHECK(f.dword(kObject + 0x74) == 0xAAAAAAAAu);   // past the object
}

TEST_CASE("draw: transform_volume moves the six points by the current matrix and turns the six normals") {
    namespace dr = game::draw;
    test_support::MatrixFixture f;
    game::matrix::Matrix m = {{{2, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 4, 0}, {10, 20, 30, 1}}};
    f.current() = m;
    constexpr xmem::GuestAddr kIn = test_support::MatrixFixture::kSpare, kOut = kIn + 0x100;
    dr::Volume& in = f.at<dr::Volume>(kIn);
    for (int i = 0; i < 6; ++i) {
        in.points[i] = {float(i), float(i + 1), float(i + 2)};
        in.normals[i] = {1.0f, -float(i), 0.5f};
    }
    std::memset(&f.at<uint8_t>(kOut), 0xAA, 0xA0);
    dr::transform_volume(&f.at<dr::Volume>(kOut), &in);
    const dr::Volume& out = f.at<dr::Volume>(kOut);
    for (int i = 0; i < 6; ++i) {
        CAPTURE(i);
        CHECK(out.points[i].x == 2.0f * float(i) + 10.0f);
        CHECK(out.points[i].y == 3.0f * float(i + 1) + 20.0f);
        CHECK(out.points[i].z == 4.0f * float(i + 2) + 30.0f);
        CHECK(out.normals[i].x == 2.0f);   // no translation
        CHECK(out.normals[i].y == -3.0f * float(i));
        CHECK(out.normals[i].z == 2.0f);
    }
    CHECK(f.dword(kOut + 0x90) == 0xAAAAAAAAu);   // nothing past the volume
    CHECK(in.points[5].x == 5.0f);                 // the input is only read
}
