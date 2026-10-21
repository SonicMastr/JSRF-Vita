// The render device's texture stage modes and matrices (game/src/render/stage.cpp, spec M20).
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "render/render.h"
#include "render_fixture.h"

namespace rn = game::render;
using namespace render_test;

namespace {

constexpr xmem::GuestAddr kMatrix = 0x00275000;
constexpr xmem::GuestAddr kRecord = 0x00275400;
constexpr xmem::GuestAddr kBlock = 0x0022E9C0;

float bits_to_float(uint32_t bits) {
    float v;
    std::memcpy(&v, &bits, 4);
    return v;
}
uint32_t float_to_bits(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, 4);
    return bits;
}

// A matrix whose cells are the floats 1.0, 2.0 ... 8.0 and a vector of the device's record.
void put_matrix(Fixture& f) {
    for (uint32_t i = 0; i < 8; ++i) f.at<uint32_t>(kMatrix + 4 * i) = float_to_bits(float(i + 1));
}

}  // namespace

TEST_CASE("clear_stage_mode zeroes the stage's mode and calls the device's slot 0x150") {
    Fixture f;
    f.at<uint32_t>(0x002650F0 + 3 * 4) = 6;
    CHECK(rn::clear_stage_mode(kObject, 3) == 0x1001u);
    CHECK(f.at<uint32_t>(0x002650F0 + 12) == 0u);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == slot_target(kDeviceSlots, 0x150));
    CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice, 3, 0});
}

TEST_CASE("set_stage_mode stores the mode and passes each mode's constant") {
    const uint32_t constants[9] = {0, 0x10002, 0x20002, 0x20002, 0x10002, 0x10002, 0x10002, 2, 0x20103};
    for (uint32_t mode = 0; mode <= 8; ++mode) {
        Fixture f;
        CHECK(rn::set_stage_mode(kObject, 2, mode) == 0x1001u);
        CHECK(f.at<uint32_t>(0x002650F0 + 8) == mode);
        REQUIRE(f.calls.size() == 1);
        CHECK(f.calls[0].target == slot_target(kDeviceSlots, 0x150));
        CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice, 2, constants[mode]});
    }
}

TEST_CASE("set_stage_mode stores a mode above 8 too, then fails without a call") {
    Fixture f;
    CHECK(rn::set_stage_mode(kObject, 1, 9) == rn::kInvalidArgument);
    CHECK(f.at<uint32_t>(0x002650F4) == 9u);
    CHECK(f.calls.empty());
}

TEST_CASE("set_stage_matrix mode 1 and 2: cell 0, zeros, the negated third cell, cells 1 and 3") {
    for (uint32_t mode : {1u, 2u}) {
        Fixture f;
        put_matrix(f);
        f.at<uint32_t>(0x002650F0 + 4) = mode;
        for (uint32_t i = 0; i < 16; ++i) f.at<uint32_t>(kBlock + 4 * i) = 0xEEEEEEEE;
        CHECK(rn::set_stage_matrix(kObject, 1, kMatrix) == 0x1001u);
        CHECK(f.at<uint32_t>(kBlock + 0x00) == float_to_bits(1.0f));
        CHECK(f.at<uint32_t>(kBlock + 0x04) == 0u);
        CHECK(f.at<uint32_t>(kBlock + 0x10) == 0u);
        CHECK(bits_to_float(f.at<uint32_t>(kBlock + 0x14)) == -3.0f);
        CHECK(f.at<uint32_t>(kBlock + 0x20) == 0u);
        CHECK(f.at<uint32_t>(kBlock + 0x24) == 0u);
        CHECK(f.at<uint32_t>(kBlock + 0x30) == float_to_bits(2.0f));
        CHECK(f.at<uint32_t>(kBlock + 0x34) == float_to_bits(4.0f));
        REQUIRE(f.calls.size() == 1);
        CHECK(f.calls[0].target == slot_target(kDeviceSlots, 0x74));
        CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice, 1, kBlock});
    }
}

TEST_CASE("set_stage_matrix mode 3 puts the negated third cell in the last row") {
    Fixture f;
    put_matrix(f);
    f.at<uint32_t>(0x002650F0) = 3;
    f.at<uint32_t>(kBlock + 0x14) = 0xEEEEEEEE;
    rn::set_stage_matrix(kObject, 0, kMatrix);
    CHECK(f.at<uint32_t>(kBlock + 0x14) == 0u);
    CHECK(bits_to_float(f.at<uint32_t>(kBlock + 0x24)) == -3.0f);
    CHECK(f.at<uint32_t>(kBlock + 0x30) == float_to_bits(2.0f));
}

TEST_CASE("set_stage_matrix negation turns a signalling NaN quiet, as FLD does, and flips the sign") {
    Fixture f;
    f.at<uint32_t>(kMatrix + 8) = 0x7F800001;   // a signalling NaN
    f.at<uint32_t>(0x002650F0) = 1;
    rn::set_stage_matrix(kObject, 0, kMatrix);
    CHECK(f.at<uint32_t>(kBlock + 0x14) == 0xFFC00001u);
}

TEST_CASE("set_stage_matrix modes 4 and 5 multiply the device's record by the matrix") {
    for (uint32_t mode : {4u, 5u}) {
        Fixture f;
        put_matrix(f);
        const float record[3] = {0.5f, 0.25f, 3.0f};
        for (uint32_t i = 0; i < 3; ++i) f.at<uint32_t>(kRecord + 4 * i) = float_to_bits(record[i]);
        f.respond = [&](const Made& m) -> uint32_t {
            return m.target == slot_target(kDeviceSlots, 0x24) ? kRecord : 0x77u;
        };
        f.at<uint32_t>(0x002650F0 + 8) = mode;
        CHECK(rn::set_stage_matrix(kObject, 2, kMatrix) == 0x77u);
        REQUIRE(f.calls.size() == 2);
        CHECK(f.calls[0].target == slot_target(kDeviceSlots, 0x24));
        CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice, mode == 4 ? 7u : 8u, 0});
        CHECK(f.calls[1].target == slot_target(kDeviceSlots, 0x74));
        CHECK(f.calls[1].args == std::vector<uint32_t>{kDevice, 2, kBlock});
        CHECK(bits_to_float(f.at<uint32_t>(kBlock + 0x00)) == 0.5f * 1.0f);
        CHECK(bits_to_float(f.at<uint32_t>(kBlock + 0x04)) == 0.5f * 3.0f);
        CHECK(bits_to_float(f.at<uint32_t>(kBlock + 0x10)) == 1.0f * 0.25f);
        CHECK(bits_to_float(f.at<uint32_t>(kBlock + 0x14)) == 0.25f * 3.0f);
        CHECK(bits_to_float(f.at<uint32_t>(kBlock + 0x20)) == 3.0f * 1.0f);
        CHECK(bits_to_float(f.at<uint32_t>(kBlock + 0x24)) == 3.0f * 3.0f);
        CHECK(f.at<uint32_t>(kBlock + 0x30) == float_to_bits(2.0f));
        CHECK(f.at<uint32_t>(kBlock + 0x34) == float_to_bits(4.0f));
    }
}

TEST_CASE("set_stage_matrix mode 4's products are rounded to float once, from the exact double product") {
    Fixture f;
    // 1 + 2^-23 squared = 1 + 2^-22 + 2^-46: the float rounds it to 1 + 2^-22, as the x87 at 53 bits then FSTP does.
    // a = 0x3F800001 (1 + 2^-23); the product's float is 0x3F800002.
    constexpr xmem::GuestAddr kRecord2 = 0x00275400;
    f.at<uint32_t>(kRecord2) = 0x3F800001u;
    f.at<uint32_t>(kMatrix) = 0x3F800001u;
    f.respond = [&](const Made& m) -> uint32_t {
        return m.target == slot_target(kDeviceSlots, 0x24) ? kRecord2 : 0u;
    };
    f.at<uint32_t>(0x002650F0) = 4;
    rn::set_stage_matrix(kObject, 0, kMatrix);
    CHECK(f.at<uint32_t>(kBlock) == 0x3F800002u);
}

TEST_CASE("set_stage_matrix modes 6 and 7 copy cells, mode 8 passes the matrix on") {
    {
        Fixture f;
        put_matrix(f);
        f.at<uint32_t>(0x002650F0) = 6;
        rn::set_stage_matrix(kObject, 0, kMatrix);
        const uint32_t expect[8] = {1, 5, 2, 6, 3, 7, 4, 8};   // block cells 0x00, 0x04, 0x10, 0x14, ...
        const uint32_t offsets[8] = {0x00, 0x04, 0x10, 0x14, 0x20, 0x24, 0x30, 0x34};
        for (int i = 0; i < 8; ++i) CHECK(f.at<uint32_t>(kBlock + offsets[i]) == float_to_bits(float(expect[i])));
    }
    {
        Fixture f;
        put_matrix(f);
        f.at<uint32_t>(0x002650F0) = 7;
        f.at<uint32_t>(kBlock + 0x30) = 0xEEEEEEEE;
        rn::set_stage_matrix(kObject, 0, kMatrix);
        CHECK(f.at<uint32_t>(kBlock + 0x04) == float_to_bits(4.0f));
        CHECK(f.at<uint32_t>(kBlock + 0x14) == float_to_bits(5.0f));
        CHECK(f.at<uint32_t>(kBlock + 0x24) == float_to_bits(6.0f));
        CHECK(f.at<uint32_t>(kBlock + 0x30) == 0u);
        CHECK(f.at<uint32_t>(kBlock + 0x34) == 0u);
    }
    {
        Fixture f;
        f.at<uint32_t>(0x002650F0 + 4) = 8;
        CHECK(rn::set_stage_matrix(kObject, 1, kMatrix) == 0x1001u);
        REQUIRE(f.calls.size() == 1);
        CHECK(f.calls[0].target == slot_target(kDeviceSlots, 0x74));
        CHECK(f.calls[0].args == std::vector<uint32_t>{kDevice, 1, kMatrix});
    }
}

TEST_CASE("set_stage_matrix with an unset or too large mode returns the mode minus one and calls nothing") {
    Fixture f;
    CHECK(rn::set_stage_matrix(kObject, 0, kMatrix) == 0xFFFFFFFFu);
    f.at<uint32_t>(0x002650F0) = 9;
    CHECK(rn::set_stage_matrix(kObject, 0, kMatrix) == 8u);
    CHECK(f.calls.empty());
}
