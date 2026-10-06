// The angle table (spec M11 §4 item 10, plan Task 8): built from FSINCOS of float angles through the x87 seam's
// portable body (or a test hook), snapped, in memory from the fake kernel's VirtualAlloc. The expected sines and
// cosines are worked out in double and rounded to float, away from rounding ties.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "game/x87.h"
#include "guest_memory.h"
#include "kernel_fake.h"
#include "math/math.h"

namespace m = game::math;
using test_support::FakeKernel;
using test_support::GuestMemory;

namespace {

// The XBE's constants the build reads (0x001C43D0-0x001E0EC0), the math globals at 0x00264BA4-0x00264BD4, and the
// fake kernel's memory from 0x00280000.
class TableFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kTable = 0x00280000;   // the fake kernel's first reservation

    TableFixture() : GuestMemory(0x001C0000, 0x00300000), kernel(*this, 0x00280000, 0x00300000) {
        at<uint32_t>(0x001CB0EC) = 0x38000000;   // 2^-15
        at<uint32_t>(0x001C43D0) = 0x00000000;   // 0.0
        at<uint32_t>(0x001C4574) = 0xBF800000;   // -1.0
        at<uint32_t>(0x001C4578) = 0x3F800000;   // 1.0
        at<uint32_t>(0x001E0EAC) = 0xBF800001;   // -(1 + 2^-23)
        at<uint32_t>(0x001E0EB0) = 0xBF7FFFFE;   // -(1 - 2^-23)
        at<uint32_t>(0x001E0EB4) = 0x3F7FFFFE;   // 1 - 2^-23
        at<uint32_t>(0x001E0EB8) = 0x3F800001;   // 1 + 2^-23
        at<uint32_t>(0x001E0EBC) = 0xB4000000;   // -2^-23
        at<uint32_t>(0x001E0EC0) = 0x34000000;   // 2^-23
    }

    // The bits of table entry `index`'s sine (0) or cosine (1).
    uint32_t entry_bits(uint32_t index, uint32_t which) { return at<uint32_t>(kTable + index * 8 + which * 4); }

    FakeKernel kernel;
};

float from_bits(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

uint32_t bits_of(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

// A sin_cos hook that records the angles it is asked for and returns the test's results in turn, then (0.5, 0.5).
std::vector<float> g_angles;
std::vector<game::x87::SinCos> g_results;
game::x87::SinCos scripted_sin_cos(float angle) {
    const size_t call = g_angles.size();
    g_angles.push_back(angle);
    return call < g_results.size() ? g_results[call] : game::x87::SinCos{0.5f, 0.5f};
}

}  // namespace

TEST_CASE("math: build_angle_table fills 4,096 (sin, cos) pairs, the values within 2^-23 of 0 snapped to 0") {
    TableFixture f;
    game::x87::set_exact_hooks(nullptr);
    CHECK(m::build_angle_table() == 0u);
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00000000 0x00008000 0x00003000 0x00000004"});
    CHECK(f.at<uint32_t>(m::kAngleTable) == TableFixture::kTable);
    // Entry 0: angle 0.
    CHECK(f.entry_bits(0, 0) == 0x00000000u);
    CHECK(f.entry_bits(0, 1) == 0x3F800000u);
    // Entry 1: 16 * pi / 32768 = 0x3AC90FDB.
    CHECK(f.entry_bits(1, 0) == 0x3AC90FD6u);   // 0.0015339802
    CHECK(f.entry_bits(1, 1) == 0x3F7FFFECu);   // 0.9999988
    // Entry 0x155: 0x3F05E90F (0.5230874).
    CHECK(f.entry_bits(0x155, 0) == 0x3EFFC5F3u);
    CHECK(f.entry_bits(0x155, 1) == 0x3F5DC497u);
    // A quarter turn, 0x3FC90FDB: the cosine -4.37e-8 is snapped to 0.
    CHECK(f.entry_bits(0x400, 0) == 0x3F800000u);
    CHECK(f.entry_bits(0x400, 1) == 0x00000000u);
    // A half turn, the float pi: the sine -8.74e-8 is snapped to 0.
    CHECK(f.entry_bits(0x800, 0) == 0x00000000u);
    CHECK(f.entry_bits(0x800, 1) == 0xBF800000u);
    // Three quarters, 0x4096CBE4: the cosine 1.19e-8 is snapped to 0.
    CHECK(f.entry_bits(0xC00, 0) == 0xBF800000u);
    CHECK(f.entry_bits(0xC00, 1) == 0x00000000u);
    // The last entry, 0x40C9034A (6.2816515).
    CHECK(f.entry_bits(0xFFF, 0) == 0xBAC90A1Du);
    CHECK(f.entry_bits(0xFFF, 1) == 0x3F7FFFECu);
}

TEST_CASE("math: build_angle_table snaps values strictly inside 2^-23 of 0, 1 and -1, and leaves a NaN") {
    TableFixture f;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    g_angles.clear();
    g_results = {
        {from_bits(0x33800000), from_bits(0xB3800000)},   // +-2^-24: 0
        {from_bits(0x3F7FFFFF), from_bits(0x3F800001)},   // 1 - 2^-24: 1; 1 + 2^-23 is a bound: kept
        {from_bits(0xBF7FFFFF), nan},                     // -(1 - 2^-24): -1; NaN: kept
        {from_bits(0x34000000), from_bits(0xBF7FFFFE)},   // 2^-23 and -(1 - 2^-23) are bounds: kept
    };
    const game::x87::ExactHooks hooks = {nullptr, &scripted_sin_cos};
    game::x87::set_exact_hooks(&hooks);
    CHECK(m::build_angle_table() == 0u);
    game::x87::set_exact_hooks(nullptr);
    REQUIRE(g_angles.size() == 4096u);
    CHECK(bits_of(g_angles[0]) == 0x00000000u);
    CHECK(bits_of(g_angles[1]) == 0x3AC90FDBu);      // 16 * float(pi) * 2^-15, rounded once
    CHECK(bits_of(g_angles[4095]) == 0x40C9034Au);
    CHECK(f.entry_bits(0, 0) == 0x00000000u);
    CHECK(f.entry_bits(0, 1) == 0x00000000u);
    CHECK(f.entry_bits(1, 0) == 0x3F800000u);
    CHECK(f.entry_bits(1, 1) == 0x3F800001u);
    CHECK(f.entry_bits(2, 0) == 0xBF800000u);
    CHECK(std::isnan(f.at<float>(TableFixture::kTable + 2 * 8 + 4)));
    CHECK(f.entry_bits(3, 0) == 0x34000000u);
    CHECK(f.entry_bits(3, 1) == 0xBF7FFFFEu);
    CHECK(f.entry_bits(4, 0) == 0x3F000000u);   // the hook's (0.5, 0.5)
}

TEST_CASE("math: build_angle_table returns E_OUTOFMEMORY and keeps the old table when VirtualAlloc fails") {
    TableFixture f;
    f.at<uint32_t>(m::kAngleTable) = 0x00123450;
    f.kernel.fail_next_allocate = FakeKernel::kNoMemory;
    CHECK(m::build_angle_table() == 0x8007000Eu);
    CHECK(f.at<uint32_t>(m::kAngleTable) == 0x00123450u);
}

TEST_CASE("math: create_angle_table builds the table, then clears the result dwords; free_angle_table releases it") {
    TableFixture f;
    game::x87::set_exact_hooks(nullptr);
    for (xmem::GuestAddr a = 0x00264BB4; a <= 0x00264BD8; a += 4) f.at<uint32_t>(a) = 0xA5A5A5A5;
    CHECK(m::create_angle_table() == 0u);
    for (xmem::GuestAddr a = 0x00264BB4; a <= 0x00264BD4; a += 4) CHECK(f.at<uint32_t>(a) == 0u);
    CHECK(f.at<uint32_t>(0x00264BD8) == 0xA5A5A5A5u);   // past the nine dwords
    CHECK(f.at<uint32_t>(m::kAngleTable) == TableFixture::kTable);

    f.kernel.calls.clear();
    CHECK(m::free_angle_table() == 1u);
    CHECK(f.kernel.calls == std::vector<std::string>{"free 0x00280000 0x00000000 0x00008000"});
    CHECK(f.at<uint32_t>(m::kAngleTable) == 0u);
    CHECK(f.kernel.reservations().empty());
}

TEST_CASE("math: create_angle_table leaves the result dwords when the build fails") {
    TableFixture f;
    f.at<uint32_t>(0x00264BB4) = 0xA5A5A5A5;
    f.kernel.fail_next_allocate = FakeKernel::kNoMemory;
    CHECK(m::create_angle_table() == 0x8007000Eu);
    CHECK(f.at<uint32_t>(0x00264BB4) == 0xA5A5A5A5u);
}
