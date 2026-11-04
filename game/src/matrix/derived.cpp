// MMATRIX's look-at, inverse and Euler angles (spec M10 §4, Task 8). They use the math library's estimates (spec
// M10-D1) and its angle functions, and multiply_right for the rotations they build.
#include <cmath>
#include <cstdint>
#include <cstring>

#include "game/float4.h"
#include "game/global.h"
#include "math/math.h"
#include "matrix/matrix.h"
#include "matrix/rows.h"
#include "split/split.h"

namespace game::matrix {
namespace {

// The look-at's state in game globals: the eye-to-target differences, their squares, and the horizontal length.
constexpr xmem::GuestAddr kDx = 0x00264BF0, kDy = 0x00264BDC, kDz = 0x00264BE8;
constexpr xmem::GuestAddr kDxSquared = 0x00264BF4, kDySquared = 0x00264BE0, kDzSquared = 0x00264BEC;
constexpr xmem::GuestAddr kSideLength = 0x00264BE4;
constexpr xmem::GuestAddr kRotationMatrix = 0x0022E600;   // holds the address of the matrix look_at builds in
constexpr xmem::GuestAddr kSteepLimit = 0x001E0EF0;       // look_at: rsqrt above it means looking straight up or down
constexpr xmem::GuestAddr kSignMask = 0x001E0EE0;         // look_at negates with XORPS of this
constexpr xmem::GuestAddr kGimbalLimit = 0x001E0EF8;      // matrix_angles: |m00| + |m01| below it is gimbal lock
constexpr xmem::GuestAddr kGimbalSign = 0x001C43D0;       // matrix_angles: m02 compared with it

float xor_mask(float f, xmem::GuestAddr mask) {
    uint32_t bits;
    std::memcpy(&bits, &f, 4);
    bits ^= global<uint32_t>(mask);
    std::memcpy(&f, &bits, 4);
    return f;
}

constexpr uint32_t kOneBits = 0x3F800000;   // 1.0f, which the original stores with an integer MOV

void set_bits(float& slot, uint32_t bits) {
    std::memcpy(&slot, &bits, 4);
}

// The two rotations look_at builds, as the original writes them into the rotation matrix (the other entries of the
// matrix, lane 3 and row 3 included, are left as they are, and multiply_right reads them).
//   about Y:  [c 0 s / 0 1 0 / -s 0 c]      about X:  [1 0 0 / 0 c s / 0 -s c]
void write_y_rotation(Matrix& m, float c, float s) {
    m.m[0][0] = c;
    set_bits(m.m[0][1], 0);
    m.m[0][2] = s;
    set_bits(m.m[1][0], 0);
    set_bits(m.m[1][1], kOneBits);
    set_bits(m.m[1][2], 0);
    m.m[2][0] = xor_mask(s, kSignMask);
    set_bits(m.m[2][1], 0);
    m.m[2][2] = c;
}

void write_x_rotation(Matrix& m, float c, float s) {
    set_bits(m.m[0][0], kOneBits);
    set_bits(m.m[0][1], 0);
    set_bits(m.m[0][2], 0);
    set_bits(m.m[1][0], 0);
    m.m[1][1] = c;
    m.m[1][2] = s;
    set_bits(m.m[2][0], 0);
    m.m[2][1] = xor_mask(s, kSignMask);
    m.m[2][2] = c;
}

Matrix& rotation_matrix() {
    return *xmem::host<Matrix>(global<xmem::GuestAddr>(kRotationMatrix));
}

}  // namespace

// 0x001BAF70 (fastcall: eye in ECX, target in EDX, a roll angle on the stack). Row 3 of the current matrix has the eye
// subtracted; d = target - eye and its squares are kept in globals. Then two rotations go through multiply_right:
//   - normally (rsqrt(dx^2 + dz^2) not above the limit at 0x001E0EF0): about Y with r = rsqrt(dx^2 + dz^2),
//     c = r*dz, s = r*dx, keeping 1/r (RCPSS) as the horizontal length h; then about X with r2 = rsqrt of the full
//     squared length, c = r2*h, s = r2*dy;
//   - looking straight up or down: about X first with r = rsqrt(dy^2 + dz^2), c = r*dz, s = r*dy, h = 1/r; then about
//     Y with c = r2*h, s = r2*dx.
// A non-zero roll then rotates about Z: [cos -sin 0 / sin cos 0 / 0 0 1], from the angle table.
void look_at(const Vector3* eye, const Vector3* target, int32_t roll) {
    // Its rotation matrix (*0x0022E600) and its scratch globals are written and read back by every caller's thread.
    split::refuse_on_worker("matrix::look_at (0x001BAF70)");
    // Row 3 is updated and stored first; the eye and the target are then read again from memory, as the original does
    // (it matters only if one of them lies in row 3).
    Matrix& current_m = current();
    const float tx = current_m.m[3][0] - eye->x, ty = current_m.m[3][1] - eye->y, tz = current_m.m[3][2] - eye->z;
    current_m.m[3][0] = tx;
    current_m.m[3][1] = ty;
    current_m.m[3][2] = tz;
    const float dx = target->x - eye->x, dy = target->y - eye->y, dz = target->z - eye->z;
    global<float>(kDx) = dx;
    global<float>(kDy) = dy;
    global<float>(kDz) = dz;
    const float dx2 = dx * dx, dy2 = dy * dy, dz2 = dz * dz;
    global<float>(kDxSquared) = dx2;
    global<float>(kDySquared) = dy2;
    global<float>(kDzSquared) = dz2;

    Matrix& m = rotation_matrix();
    const float r = rsqrt_estimate(dx2 + dz2);
    if (!(r > global<float>(kSteepLimit))) {   // COMISS r, limit; JA takes the steep case
        const float side = reciprocal_estimate(r);
        global<float>(kSideLength) = side;
        write_y_rotation(m, r * dz, r * dx);
        multiply_right(&m);
        const float r2 = rsqrt_estimate((global<float>(kDxSquared) + global<float>(kDySquared)) +
                                        global<float>(kDzSquared));
        write_x_rotation(m, r2 * global<float>(kSideLength), r2 * global<float>(kDy));
        multiply_right(&m);
    } else {
        const float rx = rsqrt_estimate(dy2 + dz2);
        const float side = reciprocal_estimate(rx);
        global<float>(kSideLength) = side;
        write_x_rotation(m, rx * dz, rx * global<float>(kDy));
        multiply_right(&m);
        const float r2 = rsqrt_estimate((global<float>(kDxSquared) + global<float>(kDySquared)) +
                                        global<float>(kDzSquared));
        write_y_rotation(m, r2 * global<float>(kSideLength), r2 * global<float>(kDx));
        multiply_right(&m);
    }

    if (roll == 0) return;
    const xmem::GuestAddr entry = global<xmem::GuestAddr>(math::kAngleTable) + ((uint32_t(roll) >> 1) & 0x7FF8);
    const float sin = *xmem::host<float>(entry), cos = *xmem::host<float>(entry + 4);
    set_bits(m.m[0][2], 0);
    set_bits(m.m[1][2], 0);
    set_bits(m.m[2][0], 0);
    set_bits(m.m[2][1], 0);
    set_bits(m.m[2][2], kOneBits);
    m.m[0][0] = cos;
    m.m[1][1] = cos;
    m.m[1][0] = sin;
    m.m[0][1] = -sin;   // FCHS: the sign bit flipped
    multiply_right(&m);
}

namespace {

// One Gauss-Jordan step of 0x001BB460 on column k, with `Swap` the lane shuffle that brings column k to lane 0 (and
// back: each is its own inverse). The pivot row (shuffled) is scaled by the reciprocal estimate of its lane 0, with
// that reciprocal put in lane 0; every other row r (shuffled) becomes r with lane 0 cleared, minus r.lane0 times the
// pivot row.
template <int K, typename Swap>
void eliminate(Matrix& m, Swap swap) {
    const Float4 row_k = swap(row(m, K));
    const float reciprocal = reciprocal_estimate(row_k.lane<0>());
    const Float4 pivot = (row_k * Float4::splat(reciprocal)).with_lane0(reciprocal);
    for (int j = 0; j < 4; ++j) {
        if (j == K) continue;
        const Float4 r = swap(row(m, j));
        const Float4 eliminated = r.with_lane0(0.0f) - Float4::splat(r.lane<0>()) * pivot;
        set_row(m, j, swap(eliminated));
    }
    set_row(m, K, swap(pivot));
}

}  // namespace

// 0x001BB460 (cdecl): the current matrix inverted in place, as an affine matrix, by Gauss-Jordan elimination over
// columns 0, 1 and 2 with reciprocal estimates (RCPSS, spec M10-D1). The original stores column 0's pivot row before it
// eliminates the others and the later pivots after; each elimination reads only its own row, so the order does not
// change the result.
void invert() {
    Matrix& m = current();
    eliminate<0>(m, [](const Float4& v) { return v; });
    eliminate<1>(m, [](const Float4& v) { return v.shuffle<1, 0, 2, 3>(); });   // SHUFPS 0xE1
    eliminate<2>(m, [](const Float4& v) { return v.shuffle<2, 1, 0, 3>(); });   // SHUFPS 0xC6
}

// 0x001BB9C0 (cdecl: the three angles' address, and a second argument it never reads): the current matrix's rotation
// as binary angles about X, Y and Z. When |m00| + |m01| (FABS of each, summed at the x87's 53 bits) is not below the
// limit at 0x001E0EF8: (atan2(m12, m22), asin(-clamp(m02, -1, 1)), atan2(m01, m00)). Otherwise, in gimbal lock: when m02
// is below the constant at 0x001C43D0, (atan2(m10, m11), 0x4000, 0); when it is not, or is NaN (FCOMP; TEST AH,5; JP),
// (atan2(-m10, m11), -0x4000, 0). The math library's functions are the ones the original calls, so the result dword
// they write (0x00264BB4) changes in the same order.
void matrix_angles(int32_t* angles, uint32_t /*unused*/) {
    const Matrix& m = current();
    const double sum = double(math::absolute(m.m[0][1])) + double(math::absolute(m.m[0][0]));
    if (sum >= double(global<float>(kGimbalLimit))) {   // FCOMP; TEST AH,1 (C0); JNE: below, or unordered, is gimbal
        angles[0] = math::atan2_angle(m.m[1][2], m.m[2][2]);
        const float clamped = math::clamp_float(m.m[0][2], -1.0f, 1.0f);
        angles[1] = math::asin_to_angle(-clamped);
        angles[2] = math::atan2_angle(m.m[0][1], m.m[0][0]);
        return;
    }
    if (m.m[0][2] < global<float>(kGimbalSign)) {
        angles[0] = math::atan2_angle(m.m[1][0], m.m[1][1]);
        angles[1] = 0x4000;
    } else {
        angles[0] = math::atan2_angle(-m.m[1][0], m.m[1][1]);
        angles[1] = -0x4000;
    }
    angles[2] = 0;
}

}  // namespace game::matrix
