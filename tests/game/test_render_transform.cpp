// The render library's transform functions (game/src/render/transform.cpp, spec M20): the matrix transpose, the
// transform copy and the transform setter, and the state forwarders.
#include <doctest/doctest.h>

#include <vector>

#include "render/render.h"
#include "render_fixture.h"

namespace rn = game::render;
using namespace render_test;

namespace {

constexpr xmem::GuestAddr kMatrixA = 0x00275000;
constexpr xmem::GuestAddr kMatrixB = 0x00275100;

void fill_cells(Fixture& f, xmem::GuestAddr matrix, uint32_t first) {
    for (uint32_t i = 0; i < 16; ++i) f.at<uint32_t>(matrix + 4 * i) = first + i;
}

}  // namespace

TEST_CASE("transpose_matrix swaps the six mirrored pairs and leaves the diagonal") {
    Fixture f;
    fill_cells(f, kMatrixA, 100);
    rn::transpose_matrix(xmem::host<rn::Matrix4>(kMatrixA));
    for (uint32_t row = 0; row < 4; ++row) {
        for (uint32_t col = 0; col < 4; ++col) {
            CHECK(f.at<uint32_t>(kMatrixA + 4 * (row * 4 + col)) == 100 + col * 4 + row);
        }
    }
}

TEST_CASE("copy_transposed_transform copies the matrix the object's chain names, transposed") {
    Fixture f;
    // [self + 0x64] -> a link whose first dword is the matrix address (the chain 0x00154360 reads).
    constexpr xmem::GuestAddr kLink = 0x00275200;
    f.at<uint32_t>(kObject + 0x64) = kLink;
    f.at<uint32_t>(kLink) = kMatrixA;
    fill_cells(f, kMatrixA, 0x40000000);
    rn::copy_transposed_transform(kObject, xmem::host<rn::Matrix4>(kMatrixB));
    CHECK(f.at<uint32_t>(kMatrixB) == 0x40000000u);            // cell 0 stays
    CHECK(f.at<uint32_t>(kMatrixB + 4) == 0x40000004u);        // cell 1 is the source's cell 4
    CHECK(f.at<uint32_t>(kMatrixB + 0x1C) == 0x4000000Du);     // cell 7 is the source's cell 13
    CHECK(f.at<uint32_t>(kMatrixB + 0x3C) == 0x4000000Fu);     // cell 15 stays
    CHECK(f.at<uint32_t>(kMatrixA + 4) == 0x40000001u);        // the source is not changed
    CHECK(f.calls.empty());
}

TEST_CASE("set_transform with -1 sets the matrix the object holds") {
    Fixture f;
    constexpr xmem::GuestAddr kLink = 0x00275200;
    f.at<uint32_t>(kObject + 0x64) = kLink;
    f.at<uint32_t>(kLink) = kMatrixA;
    CHECK(rn::set_transform(kObject, 3, 0xFFFFFFFFu) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == rn::xdk::kSetTransform);
    CHECK(f.calls[0].convention == g::Convention::Stdcall);
    CHECK(f.calls[0].args == std::vector<uint32_t>{3, kMatrixA});
}

TEST_CASE("set_transform with 0 sets the identity matrix") {
    Fixture f;
    CHECK(rn::set_transform(kObject, 2, 0) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{2, 0x0022E700});
}

TEST_CASE("set_transform sets other states' matrices as given and keeps a copy of the view matrix") {
    Fixture f;
    fill_cells(f, kMatrixA, 7);
    CHECK(rn::set_transform(kObject, 2, kMatrixA) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{2, kMatrixA});
    CHECK(f.at<uint32_t>(0x00264EF8) == 0u);   // not copied for state 2
    CHECK(rn::set_transform(kObject, 1, kMatrixA) == 0);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[1].args == std::vector<uint32_t>{1, kMatrixA});
    for (uint32_t i = 0; i < 16; ++i) CHECK(f.at<uint32_t>(0x00264EF8 + 4 * i) == 7 + i);
}

TEST_CASE("the state forwarders add their bias and call the object's own slot 0x6C") {
    Fixture f;
    CHECK(rn::forward_state_plus_6(kObject, 1, 0x99) == 0x1001u);
    CHECK(rn::forward_state_plus_2(kOther, 10, 0x77) == 0x1002u);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == slot_target(kObjectSlots, 0x6C));
    CHECK(f.calls[0].args == std::vector<uint32_t>{kObject, 7, 0x99});
    CHECK(f.calls[1].target == slot_target(kOtherSlots, 0x6C));
    CHECK(f.calls[1].args == std::vector<uint32_t>{kOther, 12, 0x77});
}
