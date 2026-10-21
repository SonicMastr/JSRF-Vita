// The animation frame step with an unsigned dword count (0x0005DF50), on guest memory holding the constants it reads.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "guest_memory.h"
#include "model/model.h"

namespace md = game::model;

namespace {

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

class FrameFixture : public test_support::GuestMemory {
  public:
    static constexpr xmem::GuestAddr kHeader = 0x001C4800;
    static constexpr xmem::GuestAddr kFrame = 0x001C4900;
    FrameFixture() : GuestMemory(0x001C4000, 0x001C5000) {
        at<float>(md::kZero) = 0.0f;
        at<float>(md::kOne) = 1.0f;
        at<float>(md::kUnsignedBias) = 4294967296.0f;
    }
    uint32_t step(int32_t count, float frame, float step, uint32_t clamp) {
        at<md::FrameCountHeader>(kHeader).count = count;
        at<float>(kFrame) = frame;
        return md::advance_frame_wide(&at<md::FrameCountHeader>(kHeader), &at<float>(kFrame), step, clamp);
    }
    float frame() { return at<float>(kFrame); }
};

}  // namespace

TEST_CASE("model frame: looping keeps the frame in [0, count) by whole counts, and returns 0") {
    FrameFixture f;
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
    // The sum is rounded to a float first: 2^24 + 1 is 2^24, a whole number of counts of 4096.
    CHECK(f.step(4096, 16777216.0f, 1.0f, 0) == 0u);
    CHECK(f.frame() == 0.0f);
    CHECK(f.step(10, std::numeric_limits<float>::quiet_NaN(), 1.0f, 0) == 0u);   // unordered: left alone
    CHECK(std::isnan(f.frame()));
}

TEST_CASE("model frame: a count with the top bit set is an unsigned value of more than 2^31") {
    FrameFixture f;
    // 0x80000000 as an unsigned count is 2147483648: a frame of 3e9 is past it by 852516352, once.
    CHECK(f.step(int32_t(0x80000000u), 3.0e9f, 0.0f, 0) == 0u);
    CHECK(f.frame() == float(double(3.0e9f) - 2147483648.0));
    // A negative frame gets the unsigned count added: -1 + 4294967295 (0xFFFFFFFF) is 4294967294, a float of 4294967296.
    CHECK(f.step(-1, 0.0f, -1.0f, 0) == 0u);
    CHECK(f.frame() == float(4294967295.0 - 1.0));
}

TEST_CASE("model frame: clamping holds the frame in [0, count - 1] and returns 1 when it clamped") {
    FrameFixture f;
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
    CHECK(f.step(0, 0.0f, 0.0f, 1) == 1u);     // a count of 0: the last frame is -1, and 0 is past it
    CHECK(f.frame() == -1.0f);
    CHECK(f.step(10, std::numeric_limits<float>::quiet_NaN(), 1.0f, 1) == 0u);
    CHECK(std::isnan(f.frame()));
}
