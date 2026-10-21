// The small functions of the stage file (game/src/stage/misc.cpp): the float table, the setter, the two colour
// packers, and the scene draw (every call a virtual call of the device, recorded by the fixture's service).
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

#include "matrix_fixture.h"
#include "stage/stage.h"
#include "stage_fixture.h"

namespace st = game::stage;
using test_support::RecordedCall;
using test_support::StageFixture;

TEST_CASE("stage float table: the float at the index, 0.0 from index 94 up") {
    StageFixture f;
    constexpr xmem::GuestAddr kTable = StageFixture::kObjects;
    constexpr xmem::GuestAddr kValues = StageFixture::kObjects + 0x100;
    f.at<uint32_t>(kTable) = kValues;
    for (uint32_t i = 0; i < 0x60; ++i) f.at<float>(kValues + i * 4) = 1.5f + float(i);
    const st::FloatTable* table = xmem::host<st::FloatTable>(kTable);
    CHECK(st::float_table_value(table, 0) == 1.5f);
    CHECK(st::float_table_value(table, 93) == 94.5f);
    CHECK(st::float_table_value(table, 94) == 0.0f);   // 0x5E: JAE
    CHECK(st::float_table_value(table, 0xFFFFFFFFu) == 0.0f);
}

TEST_CASE("stage setter: the dword at +4") {
    StageFixture f;
    constexpr xmem::GuestAddr kObject = StageFixture::kObjects;
    f.at<uint32_t>(kObject) = 0x11111111;
    f.at<uint32_t>(kObject + 4) = 0x22222222;
    f.at<uint32_t>(kObject + 8) = 0x33333333;
    st::set_dword_at_04(xmem::host<uint8_t>(kObject), 0xDEADBEEF);
    CHECK(f.at<uint32_t>(kObject) == 0x11111111);
    CHECK(f.at<uint32_t>(kObject + 4) == 0xDEADBEEF);
    CHECK(f.at<uint32_t>(kObject + 8) == 0x33333333);
}

TEST_CASE("stage colour packers: clamp to [0, 1], times 255 rounded to even, packed first float highest") {
    const float quarter[4] = {1.0f, 0.5f, 0.25f, 0.0f};
    // 255, 127.5 -> 128 (ties to even), 63.75 -> 64, 0.
    CHECK(st::pack_unit_colour4(quarter) == 0xFF804000u);
    CHECK(st::pack_unit_colour3(quarter) == 0xFF8040u);
    const float out_of_range[4] = {2.0f, -1.0f, 0.5f, 1.0f};
    CHECK(st::pack_unit_colour4(out_of_range) == 0xFF0080FFu);
    // The fourth float is not read by the three-float packer.
    const float with_nan[4] = {0.0f, 1.0f, 0.0f, std::numeric_limits<float>::quiet_NaN()};
    CHECK(st::pack_unit_colour3(with_nan) == 0x00FF00u);
}
