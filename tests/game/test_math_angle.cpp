// The math library's angle functions (spec M10 §4, plan Task 6), with the x87 seam's portable bodies (no exact hooks)
// and the test's own scales and table entries; the values are away from rounding ties.
#include <doctest/doctest.h>

#include <cstdint>
#include <limits>

#include "game/float4.h"
#include "game/x87.h"
#include "math_fixture.h"

namespace m = game::math;
using test_support::MathFixture;

TEST_CASE("math: sine, cosine and tangent read the table entry of the angle's low 16 bits, 16 units each") {
    MathFixture f;
    f.set_angle(0x10, 0.5f, 0.25f);
    CHECK(m::sin_of(0x10) == 0.5f);
    CHECK(m::cos_of(0x1F) == 0.25f);         // units 16-31 share entry 1
    CHECK(m::sin_of(0x10010) == 0.5f);       // bits 16 and up are dropped
    f.set_angle(-16, -1.0f, 0.0f);
    CHECK(m::sin_of(-16) == -1.0f);          // 0xFFF0: entry 0xFFF
    CHECK(m::tan_of(0x10) == 0.5f * game::reciprocal_estimate(0.25f));   // RCPSS of the cosine
    CHECK(f.result() == m::tan_of(0x10));
}

TEST_CASE("math: asin, acos and atan2 angles go through the x87 seam with the scales in the XBE's data") {
    MathFixture f;
    game::x87::set_exact_hooks(nullptr);
    f.at<float>(0x001E0EA0) = 100.0f;   // the asin scale
    f.at<float>(0x001E0EA4) = 100.0f;   // the acos scale
    f.at<float>(0x001E0EA8) = 100.0f;   // the atan2 scale
    CHECK(m::asin_to_angle(0.5f) == 52);     // pi/6 * 100 = 52.36
    CHECK(f.at<int32_t>(m::kResult) == 52);
    CHECK(m::acos_to_angle(0.5f) == 105);    // pi/3 * 100 = 104.72
    CHECK(m::acos_to_angle(-1.0f) == 314);   // pi
    CHECK(m::atan2_angle(1.0f, 1.0f) == 79);    // pi/4 * 100 = 78.54
    CHECK(m::atan2_angle(-1.0f, 0.0f) == -157);
    CHECK(m::asin_to_angle(2.0f) == std::numeric_limits<int32_t>::min());   // sqrt of a negative: NaN, out of range
}

TEST_CASE("math: save_angle_table and restore_angle_table, as MMATRIX's stack functions do") {
    MathFixture f;
    f.at<uint32_t>(0x00264BD4) = 0x1234;
    m::AngleTableState* saved = m::save_angle_table();
    CHECK(saved == xmem::host<m::AngleTableState>(0x00264BA8));
    CHECK(saved->tag == 0x200u);
    CHECK(saved->table == MathFixture::kTable);
    CHECK(saved->extra == 0x1234u);

    const m::AngleTableState other = {0x200, 0x00267000, 0};
    CHECK(m::restore_angle_table(&other) == 0u);
    CHECK(f.at<uint32_t>(m::kAngleTable) == 0x00267000u);
    const m::AngleTableState null_table = {0x200, 0, 0};
    CHECK(m::restore_angle_table(&null_table) == 0x80070057u);   // E_INVALIDARG
    const m::AngleTableState wrong_version = {0x300, 0x1, 0};
    CHECK(m::restore_angle_table(&wrong_version) == 0x80004005u);
    const m::AngleTableState wrong_upper = {0x10200, 0x1, 0};
    CHECK(m::restore_angle_table(&wrong_upper) == 0x8000FFFFu);
    CHECK(f.at<uint32_t>(m::kAngleTable) == 0x00267000u);        // the failures change nothing
}
