// Key-frame track sampling (0x0005DC90), on guest memory holding the constants it reads and the matrix stack's current
// matrix, which the vector tracks move their result by.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>

#include "matrix_fixture.h"
#include "model/model.h"

namespace md = game::model;

namespace {

constexpr xmem::GuestAddr kSource = test_support::MatrixFixture::kSpare;
constexpr xmem::GuestAddr kOut = kSource + 0x80;
constexpr xmem::GuestAddr kSet = kSource + 0x100;
constexpr xmem::GuestAddr kSetPointer = kSource + 0x140;
constexpr xmem::GuestAddr kKeys = kSource + 0x200;   // each track gets 0x100 bytes of keys

struct TrackFixture : test_support::MatrixFixture {
    TrackFixture() {
        at<float>(md::kUnsignedBias) = 4294967296.0f;
        // The identity: tests that need a transform set the current matrix themselves.
        current() = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
        at<uint32_t>(kSetPointer) = kSet;
        for (uint32_t i = 0; i < 16; ++i) at<uint32_t>(kSource + 4 * i) = 0x1000u + i;
        std::memset(&at<uint8_t>(kOut), 0xAA, 0x40);
    }
    md::TrackSet& set() { return at<md::TrackSet>(kSet); }
    md::Pose& source() { return at<md::Pose>(kSource); }
    md::Pose& out() { return at<md::Pose>(kOut); }
    md::VectorKey* vector_keys(int track, std::initializer_list<md::VectorKey> keys) {
        const xmem::GuestAddr address = kKeys + 0x100 * track;
        md::VectorKey* k = &at<md::VectorKey>(address);
        int n = 0;
        for (const md::VectorKey& key : keys) k[n++] = key;
        set().vector_keys[track] = xmem::GuestPtr<md::VectorKey>::at(address);
        set().vector_counts[track] = n;
        return k;
    }
    md::AngleKey* angle_keys(int track, std::initializer_list<md::AngleKey> keys) {
        const xmem::GuestAddr address = kKeys + 0x200 + 0x100 * track;
        md::AngleKey* k = &at<md::AngleKey>(address);
        int n = 0;
        for (const md::AngleKey& key : keys) k[n++] = key;
        set().angle_keys[track] = xmem::GuestPtr<md::AngleKey>::at(address);
        set().angle_counts[track] = n;
        return k;
    }
    void sample(float time) {
        md::sample_tracks(&source(), &at<xmem::GuestPtr<md::TrackSet>>(kSetPointer), time, &out());
    }
};

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

}  // namespace

TEST_CASE("model tracks: with no track the source is copied whole") {
    TrackFixture f;
    f.sample(3.0f);
    CHECK(std::memcmp(&f.out(), &f.source(), sizeof(md::Pose)) == 0);
}

TEST_CASE("model tracks: a vector track blends a key with the next by the time since it, not normalised") {
    TrackFixture f;
    f.vector_keys(0, {{0, {1.0f, 2.0f, 3.0f}}, {10, {2.0f, 2.5f, 3.5f}}, {20, {9.0f, 9.0f, 9.0f}}});
    f.sample(5.0f);
    // (b - a) * t + a with t = 5 - 0, a raw time difference.
    CHECK(f.out().vector_a.x == 6.0f);
    CHECK(f.out().vector_a.y == 4.5f);
    CHECK(f.out().vector_a.z == 5.5f);
    CHECK(f.dword(kOut + 0x0C) == 0x1003u);   // track 1 is absent: the source's dwords stay
    CHECK(f.dword(kOut + 0x18) == 0x1006u);
    CHECK(f.dword(kOut + 0x3C) == 0x100Fu);
    // The second key: the search stops at it, with 0 since it, and blends toward the third (t = 0 gives a).
    f.sample(10.0f);
    CHECK(f.out().vector_a.x == 2.0f);
    CHECK(f.out().vector_a.y == 2.5f);
    // The first key's own time.
    f.sample(0.0f);
    CHECK(f.out().vector_a.x == 1.0f);
    // At or past the last key's time the last key's vector is used alone.
    f.sample(20.0f);
    CHECK(f.out().vector_a.x == 9.0f);
    f.sample(1000.0f);
    CHECK(f.out().vector_a.z == 9.0f);
}

TEST_CASE("model tracks: both vector tracks go through the current matrix") {
    TrackFixture f;
    f.current() = {{{2, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 4, 0}, {10, 20, 30, 1}}};
    f.vector_keys(0, {{0, {1.0f, 1.0f, 1.0f}}});
    f.vector_keys(1, {{0, {-1.0f, 0.5f, 2.0f}}, {4, {3.0f, 0.5f, 2.0f}}});
    f.sample(1.0f);
    CHECK(f.out().vector_a.x == 12.0f);
    CHECK(f.out().vector_a.y == 23.0f);
    CHECK(f.out().vector_a.z == 34.0f);
    // Track 1: x = -1 + (3 - -1) * 1 = 3, then 2 * 3 + 10.
    CHECK(f.out().vector_b.x == 16.0f);
    CHECK(f.out().vector_b.y == 21.5f);
    CHECK(f.out().vector_b.z == 38.0f);
}

TEST_CASE("model tracks: key times are unsigned distances from the first key's time") {
    TrackFixture f;
    // Distances 0, 0x80000010 (a negative dword: FILD, then 2^32 added) and 0xC0000000.
    f.vector_keys(0, {{0, {1.0f, 0.0f, 0.0f}}, {int32_t(0x80000010u), {5.0f, 0.0f, 0.0f}}, {int32_t(0xC0000000u), {7.0f, 0.0f, 0.0f}}});
    f.sample(2200000000.0f);   // after the second key (2147483664), before the third
    // t = 2200000000 - 2147483664 = 52516336 (exact in a float): (7 - 5) * t + 5.
    CHECK(f.out().vector_a.x == 2.0f * 52516336.0f + 5.0f);
    f.sample(3.0e9f);   // past the third (3221225472)? no: below it. Still the second key.
    CHECK(f.out().vector_a.x == 2.0f * float(3.0e9f - 2147483664.0) + 5.0f);
    f.sample(3.5e9f);   // at or past the last
    CHECK(f.out().vector_a.x == 7.0f);
    // A first key that is not at 0: distances are from it, and wrap.
    f.vector_keys(0, {{int32_t(0xFFFFFFF0u), {1.0f, 0.0f, 0.0f}}, {16, {4.0f, 0.0f, 0.0f}}});
    f.sample(8.0f);   // 16 - (-16) = 32 wraps to 32; 8 is before it: the first key, t = 8 - 0
    CHECK(f.out().vector_a.x == (4.0f - 1.0f) * 8.0f + 1.0f);
}

TEST_CASE("model tracks: the time since a key is a double subtraction, rounded to a float once") {
    TrackFixture f;
    // 67108865 is not a float (spacing 8 there); 67108872 is. 67108872 - 67108865 = 7 exactly; with the second time
    // rounded to a float first the difference would be 8.
    f.vector_keys(0, {{0, {0.0f, 0.0f, 0.0f}}, {67108865, {0.0f, 0.0f, 0.0f}}, {2000000000, {1.0f, 0.0f, 0.0f}}});
    f.sample(67108872.0f);
    CHECK(f.out().vector_a.x == (1.0f - 0.0f) * 7.0f + 0.0f);
}

TEST_CASE("model tracks: an angle track blends the short way round and rounds to the nearest, ties to even") {
    TrackFixture f;
    f.angle_keys(0, {{0, 100}, {10, 300}, {20, 0x7000}});
    f.sample(5.0f);
    CHECK(f.out().angle_a == 100 + 200 * 5);
    f.angle_keys(1, {{0, 7}, {100, 12}});
    f.sample(0.5f);   // 5 * 0.5 = 2.5, plus 7 = 9.5 -> 10 (ties to even)
    CHECK(f.out().angle_b == 10);
    f.sample(1.5f);   // 5 * 1.5 = 7.5, plus 7 = 14.5 -> 14
    CHECK(f.out().angle_b == 14);
    // Past the last key: its angle alone.
    f.sample(150.0f);
    CHECK(f.out().angle_a == 0x7000);
    CHECK(f.out().angle_b == 12);
}

TEST_CASE("model tracks: the angle difference wraps at +-0x8000") {
    TrackFixture f;
    f.angle_keys(0, {{0, 0xFFF0}, {100, 0x0010}});   // difference -0xFFE0 -> +0x20
    f.sample(0.5f);
    CHECK(f.out().angle_a == 0xFFF0 + 16);
    f.angle_keys(0, {{0, 0}, {100, 0x8000}});   // exactly 0x8000: not wrapped
    f.sample(1.0f);
    CHECK(f.out().angle_a == 0x8000);
    f.angle_keys(0, {{0, 0}, {100, 0x8001}});   // 0x8001 -> -0x7FFF
    f.sample(1.0f);
    CHECK(f.out().angle_a == -0x7FFF);
    f.angle_keys(0, {{0, 0}, {100, -0x8000}});   // exactly -0x8000: not wrapped
    f.sample(1.0f);
    CHECK(f.out().angle_a == -0x8000);
    f.angle_keys(0, {{0, 0}, {100, -0x8001}});   // -0x8001 -> +0x7FFF
    f.sample(1.0f);
    CHECK(f.out().angle_a == 0x7FFF);
}

TEST_CASE("model tracks: the angle sum is rounded to a float before it is converted to an integer") {
    TrackFixture f;
    // Above 2^24 a float holds only even integers.
    f.angle_keys(0, {{0, 16777216}, {100, 16777219}});
    f.sample(0.5f);   // 3 * 0.5 + 16777216 = 16777217.5: nearer 16777218 than 16777216
    CHECK(f.out().angle_a == 16777218);
    f.sample(1.5f);   // 4.5 + 16777216 = 16777220.5: nearer 16777220 than 16777222
    CHECK(f.out().angle_a == 16777220);
}
