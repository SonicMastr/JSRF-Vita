// The light's update (game/src/text/light.cpp): three binary angles from its direction, through MMATRIX and the math
// library, and the two light vectors of the scene object. On the MMATRIX fixture (matrix_fixture.h), with angle-table
// entries of the test's own: sin and cos of 0, 1 or -1, so every vector is worked by hand. Some entries are not true
// rotations (an "identity" entry for a quarter turn); they keep a stage's vector where the test wants it.
//
// The directions that reach math::atan2_angle use it as the oracle for its own result, and check the result dword it
// writes (0x00264BB4): the last call's arguments show in it.
#include <doctest/doctest.h>

#include <cstdint>

#include "math/math.h"
#include "matrix_fixture.h"
#include "text/text.h"

namespace tx = game::text;
using test_support::MatrixFixture;

namespace {

class LightFixture : public MatrixFixture {
  public:
    static constexpr xmem::GuestAddr kLight = 0x0026F800;
    static constexpr xmem::GuestAddr kScene = 0x0026E000;
    static constexpr xmem::GuestAddr kAtan2Scale = 0x001E0EA8;   // math's constant (game/src/math/angle.cpp)
    static constexpr xmem::GuestAddr kMathResult = 0x00264BB4;

    LightFixture() {
        at<float>(tx::kZero) = 0.0f;
        at<float>(kAtan2Scale) = 10430.378f;   // 32768 / pi
        at<uint32_t>(tx::kSceneObject) = kScene;
        const game::Vector3 axes[2] = {{1, 0, 0}, {0, -1, 0}};
        at<game::Vector3>(tx::kLightAxes) = axes[0];
        at<game::Vector3>(tx::kLightAxes + 16) = axes[1];
        current() = kIdentity;
    }
    tx::Light& light(game::Vector3 direction) {
        tx::Light& l = at<tx::Light>(kLight);
        l.direction = direction;
        return l;
    }
    game::Vector3 first() { return at<game::Vector3>(kScene + 0x578); }
    game::Vector3 second() { return at<game::Vector3>(kScene + 0x588); }
    void identity_at(int32_t angle) { set_angle(angle, 0.0f, 1.0f); }

    static constexpr game::matrix::Matrix kIdentity = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
};

bool same(const game::Vector3& a, float x, float y, float z) {
    return a.x == x && a.y == y && a.z == z;
}

void check_stack_back(LightFixture& f) {
    CHECK(f.at<uint32_t>(MatrixFixture::kCell) == MatrixFixture::kFirst);
    CHECK(f.current().m[0][0] == 1.0f);
    CHECK(f.current().m[1][1] == 1.0f);
    CHECK(f.current().m[0][1] == 0.0f);
}

}  // namespace

TEST_CASE("text: update_light, a direction along +X: Z angle -0x4000") {
    LightFixture f;
    f.set_angle(0x4000, 1.0f, 0.0f);
    f.set_angle(-0x4000, -1.0f, 0.0f);
    // Rz(0x4000) takes (2, 0, 0) to (0, 2, 0) and that to (-2, 0, 0): Y and X angles 0. The scene gets the axes
    // through Rz(-0x4000), whose rows are (0, -1, 0) and (1, 0, 0).
    tx::update_light(&f.light({2, 0, 0}));
    CHECK(same(f.first(), 0, -1, 0));
    CHECK(same(f.second(), -1, 0, 0));
    check_stack_back(f);
}

TEST_CASE("text: update_light, a direction along -X: Z angle 0x4000, then X angle -0x4000 from a negative X") {
    LightFixture f;
    f.identity_at(-0x4000);             // the first stage's Rz(-0x4000) keeps (-5, 0, 0)
    f.set_angle(0x4000, 1.0f, 0.0f);    // Ry(0x4000) takes it to (0, 0, 5)
    tx::update_light(&f.light({-5, 0, 0}));
    // The third stage's Z is 5: atan2(0, 5). The scene's axes go through Rz(0x4000), then Ry(-0x4000) (identity).
    CHECK(f.at<int32_t>(LightFixture::kMathResult) == game::math::atan2_angle(0.0f, 5.0f));
    CHECK(same(f.first(), 0, 1, 0));
    CHECK(same(f.second(), 1, 0, 0));
    check_stack_back(f);
}

TEST_CASE("text: update_light, a direction along +Y: atan2 for Z, then X angle 0x4000 from a positive Y") {
    LightFixture f;
    const int32_t z = -game::math::atan2_angle(0.0f, 3.0f);
    f.identity_at(-z);
    f.identity_at(z);
    f.set_angle(0x4000, 1.0f, 0.0f);   // Rx(0x4000): rows (1, 0, 0), (0, 0, 1), (0, -1, 0)
    tx::update_light(&f.light({0, 3, 0}));
    CHECK(f.at<int32_t>(LightFixture::kMathResult) == -z);
    CHECK(same(f.first(), 1, 0, 0));
    CHECK(same(f.second(), 0, 0, -1));
    check_stack_back(f);
}

TEST_CASE("text: update_light, a direction along -Y: atan2(x, y) for Z, then X angle -0x4000") {
    LightFixture f;
    const int32_t z = -game::math::atan2_angle(0.0f, -3.0f);   // a half turn; atan2(-3, 0) would be a quarter
    f.identity_at(-z);
    f.identity_at(z);
    f.set_angle(-0x4000, -1.0f, 0.0f);   // Rx(-0x4000): rows (1, 0, 0), (0, 0, -1), (0, 1, 0)
    f.set_angle(0x4000, 1.0f, 0.0f);     // what a swapped atan2 would rotate by
    tx::update_light(&f.light({0, -3, 0}));
    CHECK(f.at<int32_t>(LightFixture::kMathResult) == -z);
    CHECK(same(f.first(), 1, 0, 0));
    CHECK(same(f.second(), 0, 0, 1));
    check_stack_back(f);
}

TEST_CASE("text: update_light, a direction along -Z: atan2(x, z) for Y, atan2(y, |z|) for X") {
    LightFixture f;
    const int32_t y = game::math::atan2_angle(0.0f, -6.0f);
    f.identity_at(-y);
    f.identity_at(y);
    f.set_angle(0x4000, 1.0f, 0.0f);   // what a swapped atan2 would rotate by
    tx::update_light(&f.light({0, 0, -6}));
    // The last atan2 is of |z|: atan2(0, 6), not atan2(0, -6).
    CHECK(f.at<int32_t>(LightFixture::kMathResult) == game::math::atan2_angle(0.0f, 6.0f));
    CHECK(f.at<int32_t>(LightFixture::kMathResult) != y);
    CHECK(same(f.first(), 1, 0, 0));
    CHECK(same(f.second(), 0, -1, 0));
    check_stack_back(f);
}

TEST_CASE("text: update_light, a zero direction: no rotation, the axes as they are") {
    LightFixture f;
    f.at<int32_t>(LightFixture::kMathResult) = 12345;
    tx::update_light(&f.light({0, 0, 0}));
    CHECK(f.at<int32_t>(LightFixture::kMathResult) == 12345);   // no atan2
    CHECK(same(f.first(), 1, 0, 0));
    CHECK(same(f.second(), 0, -1, 0));
    check_stack_back(f);
}
