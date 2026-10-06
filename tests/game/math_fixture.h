#pragma once
// Guest memory for the math library's tests (spec M10 §4): from 0x001E0000 (the constants the angle and conversion
// functions read) past 0x00264BB4 (the result dwords), with an angle table of the test's own (sin, cos) pairs at
// 0x00266000 and room for the test's vectors at 0x0026E000.
#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "math/math.h"

namespace test_support {

class MathFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kTable = 0x00266000;
    static constexpr xmem::GuestAddr kSpare = 0x0026E000;

    MathFixture() : GuestMemory(0x001E0000, 0x00270000) { at<uint32_t>(game::math::kAngleTable) = kTable; }

    // The table entry a binary angle selects ((angle >> 4) & 0xFFF): (sin, cos).
    void set_angle(int32_t angle, float sin, float cos) {
        const xmem::GuestAddr entry = kTable + ((uint32_t(angle) >> 4) & 0xFFF) * 8;
        at<float>(entry) = sin;
        at<float>(entry + 4) = cos;
    }
    float result() { return at<float>(game::math::kResult); }
    float geometry_result() { return at<float>(game::math::kGeometryResult); }
};

inline uint32_t bits_of(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

}  // namespace test_support
