// The 3D model of spec M6-D6: attenuation with distance and a balance from the listener's frame.
#include <doctest/doctest.h>

#include "spatial.h"

using namespace xdsound::detail;

namespace {

Source3d at(float x, float y, float z) {
    Source3d s;
    s.position = {x, y, z};
    return s;
}

}  // namespace

TEST_CASE("3D: a source inside its minimum distance, straight ahead, plays at full level on both channels") {
    const StereoGain g = spatialize(at(0, 0, 0.5f), Listener3d{});
    CHECK(g.left == doctest::Approx(1.0f));
    CHECK(g.right == doctest::Approx(1.0f));
}

TEST_CASE("3D: each doubling of distance past the minimum halves the level at rolloff 1, and stops at the maximum") {
    Source3d s = at(0, 0, 4.0f);
    s.min_distance = 2.0f;
    CHECK(spatialize(s, Listener3d{}).left == doctest::Approx(0.5f));
    s.position = {0, 0, 8.0f};
    CHECK(spatialize(s, Listener3d{}).left == doctest::Approx(0.25f));
    s.max_distance = 4.0f;   // past the maximum it no longer falls
    CHECK(spatialize(s, Listener3d{}).left == doctest::Approx(0.5f));
    s.max_distance = 1e9f;
    s.rolloff = 2.0f;        // the buffer's rolloff times the listener's
    Listener3d l;
    l.rolloff = 0.5f;
    CHECK(spatialize(s, l).left == doctest::Approx(0.25f));
}

TEST_CASE("3D: the balance follows the source's direction along the listener's right axis") {
    // Hard right at the minimum distance: the left channel is silent, the right at full level.
    StereoGain g = spatialize(at(1, 0, 0), Listener3d{});
    CHECK(g.left == doctest::Approx(0.0f));
    CHECK(g.right == doctest::Approx(1.0f));
    // 45 degrees to the left: x / d = -0.7071, so the right channel is 1 - 0.7071.
    g = spatialize(at(-0.5f, 0, 0.5f), Listener3d{});
    CHECK(g.left == doctest::Approx(1.0f));
    CHECK(g.right == doctest::Approx(1.0f - 0.70711f).epsilon(1e-4));
    // The listener turned to face +x: a source at +x is now ahead, and one at +z is to its left.
    Listener3d turned;
    turned.front = {1, 0, 0};
    g = spatialize(at(1, 0, 0), turned);
    CHECK(g.left == doctest::Approx(1.0f));
    CHECK(g.right == doctest::Approx(1.0f));
    g = spatialize(at(0, 0, 1), turned);
    CHECK(g.left == doctest::Approx(1.0f));
    CHECK(g.right == doctest::Approx(0.0f));
    // Positions are relative to the listener's position.
    turned.position = {10, 0, 0};
    g = spatialize(at(10, 0, 1), turned);
    CHECK(g.right == doctest::Approx(0.0f));
}

TEST_CASE("3D: HEADRELATIVE positions are already in the listener's frame; DISABLE turns 3D off") {
    Listener3d turned;
    turned.front = {1, 0, 0};
    turned.position = {50, 0, 50};
    Source3d s = at(1, 0, 0);
    s.mode = kMode3dHeadRelative;
    StereoGain g = spatialize(s, turned);
    CHECK(g.left == doctest::Approx(0.0f));   // +x in the head's frame is right, whatever the listener's pose
    CHECK(g.right == doctest::Approx(1.0f));
    s.position = {100, 0, 0};
    s.mode = kMode3dDisable;
    g = spatialize(s, turned);
    CHECK(g.left == doctest::Approx(1.0f));
    CHECK(g.right == doctest::Approx(1.0f));
}
