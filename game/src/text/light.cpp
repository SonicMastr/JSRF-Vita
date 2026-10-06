// The light's update (game/src/text/text.h): the binary angles that turn the light's direction onto an axis, and the
// scene's two light vectors rotated by them. MMATRIX and the math library are the ones the original calls, in its
// order, so the matrix stack and the math library's result dword (0x00264BB4) change as they do in the original.
#include "game/global.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "text/text.h"

namespace game::text {
namespace {

constexpr int32_t kQuarterTurn = 0x4000;

// Negation of a binary angle with the original's NEG: 32-bit wrap-around.
int32_t negated(int32_t angle) {
    return int32_t(0u - uint32_t(angle));
}

// The angle of an axis that is zero: a quarter turn by the sign of the other component, 0 when it is zero or NaN.
// FCOMP with 0.0; TEST AH,0x41; JNE (taken unless above), then TEST AH,5; JP (taken when equal or unordered).
int32_t quarter_turn(float component, int32_t when_above, int32_t when_below) {
    const float zero = global<float>(kZero);
    if (component > zero) return when_above;
    if (component < zero) return when_below;
    return 0;
}

// FCOMP with 0.0; TEST AH,0x44; JNP: the jump to the quarter-turn branch is taken only when the value equals zero;
// a NaN takes the atan2 branch.
bool is_zero(float value) {
    return value == global<float>(kZero);
}

}  // namespace

// 0x0003E450 (thiscall, no stack arguments). With d the direction (+0x4C) and v a local vector:
//   push an identity matrix;
//   z = d.y != 0 ? -atan2(d.x, d.y) : (d.x > 0 ? -0x4000 : d.x < 0 ? 0x4000 : 0);  rotate Z by -z;  v = d rotated;
//   y = v.z != 0 ? atan2(v.x, v.z) : (v.x > 0 ? 0x4000 : v.x < 0 ? -0x4000 : 0);  rotate Y by -y;  v = v rotated;
//   x = v.z != 0 ? atan2(v.y, |v.z|) : (v.y > 0 ? 0x4000 : v.y < 0 ? -0x4000 : 0);
//   pop, then push a copy of the caller's matrix; rotate Z by z, Y by y, X by x;
//   the scene object's vectors at +0x578 and +0x588 = the axes at 0x001F8B9C and 0x001F8BAC rotated; pop.
// Its one caller (0x0003E67F) ignores EAX.
void update_light(Light* self) {
    matrix::push_identity();
    const Vector3& direction = self->direction;

    const int32_t z = !is_zero(direction.y) ? negated(math::atan2_angle(direction.x, direction.y))
                                            : quarter_turn(direction.x, negated(kQuarterTurn), kQuarterTurn);
    matrix::rotate_z(negated(z));
    Vector3 v;
    matrix::transform_vector(&v, &direction);

    const int32_t y = !is_zero(v.z) ? math::atan2_angle(v.x, v.z)
                                    : quarter_turn(v.x, kQuarterTurn, negated(kQuarterTurn));
    matrix::rotate_y(negated(y));
    matrix::transform_vector(&v, &v);

    int32_t x;
    if (!is_zero(v.z)) {
        const float side = math::absolute(v.z);   // FSTP to a stack dword: a float
        x = math::atan2_angle(v.y, side);
    } else {
        x = quarter_turn(v.y, kQuarterTurn, negated(kQuarterTurn));
    }

    matrix::pop();
    matrix::push();
    matrix::rotate_z(z);
    matrix::rotate_y(y);
    matrix::rotate_x(x);
    // The scene object's address is read again for the second vector.
    matrix::transform_vector(xmem::host<Vector3>(global<xmem::GuestAddr>(kSceneObject) + kSceneLightVector),
                             xmem::host<Vector3>(kLightAxes));
    matrix::transform_vector(xmem::host<Vector3>(global<xmem::GuestAddr>(kSceneObject) + kSceneLightVector + 0x10),
                             xmem::host<Vector3>(kLightAxes + 0x10));
    matrix::pop();
}

}  // namespace game::text
