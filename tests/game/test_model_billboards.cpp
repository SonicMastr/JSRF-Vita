// The billboard vertex writers (0x00060010, 0x00060120), on plain guest memory.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "model/model.h"

namespace md = game::model;

namespace {

constexpr xmem::GuestAddr kOut = 0x00200100;
constexpr xmem::GuestAddr kCentre = 0x00200400;
constexpr xmem::GuestAddr kBasis = 0x00200500;

struct BillboardFixture : test_support::GuestMemory {
    BillboardFixture() : GuestMemory(0x00200000, 0x00201000) {
        std::memset(&at<uint8_t>(kOut), 0xEE, 0x100);
        at<game::Vector3>(kCentre) = {10.0f, 20.0f, 30.0f};
        for (int i = 0; i < 12; ++i) at<float>(kBasis + 4 * i) = float(i + 1);
    }
    md::BillboardVertex* out() { return &at<md::BillboardVertex>(kOut); }
    const float* basis() { return &at<float>(kBasis); }
    const game::Vector3* centre() { return &at<game::Vector3>(kCentre); }
};

constexpr uint32_t kOne = 0x3F800000u;

}  // namespace

TEST_CASE("model billboards: the scaled quad is six vertices around the centre, the fourth and fifth copies") {
    BillboardFixture f;
    md::write_scaled_billboard(f.out(), f.centre(), f.basis(), 2.0f, 99.0f, 0xAABBCCDDu);
    const md::BillboardVertex* v = f.out();
    // basis[6..8] = 7, 8, 9; [0..2] = 1, 2, 3; [3..5] = 4, 5, 6; [9..11] = 10, 11, 12; times 2, plus (10, 20, 30).
    CHECK(v[0].x == 24.0f);
    CHECK(v[0].y == 36.0f);
    CHECK(v[0].z == 48.0f);
    CHECK(v[1].x == 12.0f);
    CHECK(v[1].y == 24.0f);
    CHECK(v[1].z == 36.0f);
    CHECK(v[2].x == 18.0f);
    CHECK(v[2].y == 30.0f);
    CHECK(v[2].z == 42.0f);
    CHECK(v[5].x == 30.0f);
    CHECK(v[5].y == 42.0f);
    CHECK(v[5].z == 54.0f);
    CHECK(std::memcmp(&v[3], &v[0], 24) == 0);
    CHECK(std::memcmp(&v[4], &v[2], 24) == 0);
    for (int i = 0; i < 6; ++i) CHECK(v[i].colour == 0xAABBCCDDu);
    CHECK(v[0].u_bits == 0u);
    CHECK(v[0].v_bits == kOne);
    CHECK(v[1].u_bits == 0u);
    CHECK(v[1].v_bits == 0u);
    CHECK(v[2].u_bits == kOne);
    CHECK(v[2].v_bits == 0u);
    CHECK(v[5].u_bits == kOne);
    CHECK(v[5].v_bits == kOne);
    CHECK(f.dword(kOut + 0x90) == 0xEEEEEEEEu);   // nothing past the six vertices
}

TEST_CASE("model billboards: a coordinate is a double product and sum rounded to a float once") {
    BillboardFixture f;
    // size * basis + centre with the product rounded to a float first would give 18.884754180908203; the double product
    // and sum give 18.88475227355957.
    f.at<float>(kBasis + 4 * 6) = 4.352165699005127f;
    f.at<game::Vector3>(kCentre) = {5.313484191894531f, 0.0f, 0.0f};
    md::write_scaled_billboard(f.out(), f.centre(), f.basis(), 3.118279457092285f, 0.0f, 0u);
    CHECK(f.out()[0].x == 18.88475227355957f);
}

TEST_CASE("model billboards: the axes quad adds and subtracts the two half-axes") {
    BillboardFixture f;
    md::write_axes_billboard(f.out(), f.centre(), f.basis(), 0x01020304u);
    const md::BillboardVertex* v = f.out();
    CHECK(v[0].x == 17.0f);   // centre + basis[6..8]
    CHECK(v[0].y == 28.0f);
    CHECK(v[0].z == 39.0f);
    CHECK(v[1].x == 0.0f);    // centre - basis[9..11]
    CHECK(v[1].y == 9.0f);
    CHECK(v[1].z == 18.0f);
    CHECK(v[2].x == 3.0f);    // centre - basis[6..8]
    CHECK(v[2].y == 12.0f);
    CHECK(v[2].z == 21.0f);
    CHECK(v[5].x == 20.0f);   // centre + basis[9..11]
    CHECK(v[5].y == 31.0f);
    CHECK(v[5].z == 42.0f);
    CHECK(std::memcmp(&v[3], &v[0], 24) == 0);
    CHECK(std::memcmp(&v[4], &v[2], 24) == 0);
    CHECK(v[3].colour == 0x01020304u);
    CHECK(v[5].u_bits == kOne);
    CHECK(v[5].v_bits == kOne);
    CHECK(v[2].u_bits == kOne);
    CHECK(v[2].v_bits == 0u);
    CHECK(f.dword(kOut + 0x90) == 0xEEEEEEEEu);
}
