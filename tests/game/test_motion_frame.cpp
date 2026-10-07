// The animation frame step (0x0005E030), on guest memory holding the constants it compares with (0x001C43D0,
// 0x001C4578), a header and a frame.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "guest_memory.h"
#include "motion/motion.h"

using test_support::GuestMemory;

namespace {

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

class MotionFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kHeader = 0x001C4800;
    static constexpr xmem::GuestAddr kFrame = 0x001C4900;
    MotionFixture() : GuestMemory(0x001C4000, 0x001C5000) {
        at<float>(game::motion::kZero) = 0.0f;
        at<float>(game::motion::kOne) = 1.0f;
    }
    // Sets the frame count and the frame, steps, and returns the result; the new frame is frame().
    uint32_t step(int16_t count, float frame, float step, uint32_t clamp) {
        at<game::motion::AnimationHeader>(kHeader).frame_count = count;
        at<float>(kFrame) = frame;
        return game::motion::advance_frame(&at<game::motion::AnimationHeader>(kHeader), &at<float>(kFrame), step,
                                           clamp);
    }
    float frame() { return at<float>(kFrame); }
};

}  // namespace

TEST_CASE("motion: looping keeps the frame in [0, count) by whole counts, and returns 0") {
    MotionFixture f;
    CHECK(f.step(10, 3.0f, 0.5f, 0) == 0u);
    CHECK(f.frame() == 3.5f);
    CHECK(f.step(10, 9.5f, 0.5f, 0) == 0u);     // exactly the count: wraps to 0
    CHECK(f.frame() == 0.0f);
    CHECK(f.step(10, 9.75f, 25.5f, 0) == 0u);   // 35.25: three counts off
    CHECK(f.frame() == 5.25f);
    CHECK(f.step(10, 0.25f, -0.5f, 0) == 0u);   // below 0: one count on
    CHECK(f.frame() == 9.75f);
    CHECK(f.step(10, 1.0f, -25.0f, 0) == 0u);   // -24: three counts on
    CHECK(f.frame() == 6.0f);
    CHECK(f.step(10, 0.0f, -0.0f, 0) == 0u);    // 0 is in range
    CHECK(bits(f.frame()) == 0u);
    // The sum is rounded to a float first: 2^24 + 1 is 2^24, a whole number of counts of 4096 (unrounded, 1 would be
    // left).
    CHECK(f.step(4096, 16777216.0f, 1.0f, 0) == 0u);
    CHECK(f.frame() == 0.0f);
    CHECK(f.step(10, std::numeric_limits<float>::quiet_NaN(), 1.0f, 0) == 0u);   // unordered: left alone
    CHECK(std::isnan(f.frame()));
}

TEST_CASE("motion: clamping holds the frame in [0, count - 1] and returns 1 when it clamped") {
    MotionFixture f;
    CHECK(f.step(10, 8.5f, 0.25f, 1) == 0u);
    CHECK(f.frame() == 8.75f);
    CHECK(f.step(10, 8.75f, 0.5f, 1) == 1u);   // 9.25 is past 9
    CHECK(f.frame() == 9.0f);
    CHECK(f.step(10, 8.5f, 0.5f, 1) == 0u);    // exactly 9: not past it
    CHECK(f.frame() == 9.0f);
    CHECK(f.step(10, 0.25f, -0.5f, 7) == 1u);  // any non-zero mode clamps; below 0 becomes +0
    CHECK(bits(f.frame()) == 0u);
    CHECK(f.step(10, -0.0f, -0.0f, 1) == 0u);  // -0 is not below 0: kept, sign and all
    CHECK(bits(f.frame()) == 0x80000000u);
    CHECK(f.step(-1, 0.0f, 0.0f, 1) == 1u);    // a count of -1 (MOVSX): its last frame is -2
    CHECK(f.frame() == -2.0f);
    CHECK(f.step(10, std::numeric_limits<float>::quiet_NaN(), 1.0f, 1) == 0u);
    CHECK(std::isnan(f.frame()));
}

TEST_CASE("motion: the clamp compares with the frame count less the float at 0x001C4578") {
    MotionFixture f;
    f.at<float>(game::motion::kOne) = 0.5f;   // the last frame becomes 9.5
    CHECK(f.step(10, 9.0f, 0.25f, 1) == 0u);
    CHECK(f.frame() == 9.25f);
    CHECK(f.step(10, 9.5f, 0.25f, 1) == 1u);
    CHECK(f.frame() == 9.5f);
}
