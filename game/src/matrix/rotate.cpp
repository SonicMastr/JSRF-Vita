// MMATRIX's rotations and matrix products (spec M9 §4). Angles are 16-bit binary angles (65,536 to a turn) looked up
// in the game's table of 4,096 (sin, cos) pairs; the rotations multiply and add whole rows (MULPS, ADDPS, SUBPS) in
// the original's order, so each lane rounds as the original's does (spec M9-D5, D6).
#include "game/global.h"
#include "matrix/matrix.h"
#include "matrix/rows.h"

namespace game::matrix {
namespace {

constexpr xmem::GuestAddr kRotationCos = 0x00264BD8;   // 0x001BAC70 keeps the angle's cosine here
constexpr xmem::GuestAddr kOneVectorPointer = 0x0022E5B0;   // holds the address of the vector 0x001BAC70 subtracts from

// A product added to itself (ADDSS x,x): the original's doubling.
float twice(float product) {
    return product + product;
}

struct AngleEntry {
    float sin, cos;
};

// The table entry of a binary angle: SAR ECX,1; AND ECX,0x7FF8; ADD ECX,[0x00264BA4], so entry (angle >> 4) & 0xFFF.
// The shift is done unsigned here: the mask keeps bits 3-14 only, where an arithmetic and a logical shift agree.
const AngleEntry& angle_entry(int32_t angle) {
    const xmem::GuestAddr table = global<xmem::GuestAddr>(kAngleTable);
    return *xmem::host<AngleEntry>(table + ((uint32_t(angle) >> 1) & 0x7FF8));
}

// (a[0] * r0 + a[1] * r1) + a[2] * r2: how the original combines three rows with three coefficients.
Float4 combine(const float* a, const Float4& r0, const Float4& r1, const Float4& r2) {
    return (Float4::splat(a[0]) * r0 + Float4::splat(a[1]) * r1) + Float4::splat(a[2]) * r2;
}

// Rows 0-2 of `m` replaced by combine(a[i], rows 0-2), all three computed from the old rows before any is stored.
void apply_3x3(Matrix& m, const float a[3][3]) {
    const Float4 r0 = row(m, 0), r1 = row(m, 1), r2 = row(m, 2);
    const Float4 n0 = combine(a[0], r0, r1, r2), n1 = combine(a[1], r0, r1, r2), n2 = combine(a[2], r0, r1, r2);
    set_row(m, 0, n0);
    set_row(m, 1, n1);
    set_row(m, 2, n2);
}

Matrix& scratch_matrix() {
    return *xmem::host<Matrix>(global<xmem::GuestAddr>(kScratchMatrix));
}

}  // namespace

// 0x001BB2E0, 0x001BB330, 0x001BB380 (fastcall, the angle in ECX): rotations about X, Y and Z. An angle of 0 returns
// at once (TEST ECX,ECX; JE). Both new rows are computed from the old ones before either is stored.
void rotate_x(int32_t angle) {
    if (angle == 0) return;
    const AngleEntry& e = angle_entry(angle);
    const Float4 c = Float4::splat(e.cos), s = Float4::splat(e.sin);
    Matrix& m = current();
    const Float4 r1 = c * row(m, 1) + s * row(m, 2);
    const Float4 r2 = c * row(m, 2) - s * row(m, 1);
    set_row(m, 1, r1);
    set_row(m, 2, r2);
}

void rotate_y(int32_t angle) {
    if (angle == 0) return;
    const AngleEntry& e = angle_entry(angle);
    const Float4 c = Float4::splat(e.cos), s = Float4::splat(e.sin);
    Matrix& m = current();
    const Float4 r0 = c * row(m, 0) - s * row(m, 2);
    const Float4 r2 = c * row(m, 2) + s * row(m, 0);
    set_row(m, 0, r0);
    set_row(m, 2, r2);
}

void rotate_z(int32_t angle) {
    if (angle == 0) return;
    const AngleEntry& e = angle_entry(angle);
    const Float4 c = Float4::splat(e.cos), s = Float4::splat(e.sin);
    Matrix& m = current();
    const Float4 r0 = c * row(m, 0) + s * row(m, 1);
    const Float4 r1 = c * row(m, 1) - s * row(m, 0);
    set_row(m, 0, r0);
    set_row(m, 1, r1);
}

// 0x001BAC50 (fastcall, ECX: three angles): Z by angles[2], then Y by angles[1], then X by angles[0].
void rotate_xyz(const int32_t* angles) {
    const int32_t x = angles[0], y = angles[1], z = angles[2];   // all three are read first
    rotate_z(z);
    rotate_y(y);
    rotate_x(x);
}

// 0x001BAC70 (fastcall, ECX): the rotation by `angle` about the axis (x, y, z), applied to rows 0-2 of the current
// matrix. The original builds it in the scratch matrix (the matrix at 0x00264C08) from the outer product, all four
// lanes of each row, and then reads its coefficients back:
//   scratch row 3 = sin * v,  t = K - cos (K is the vector at *(0x0022E5B0)),  scratch row i = v_i * (t * v)
// where v is the 16 bytes at ECX read as four floats (the angle's bits are its fourth lane, as MOVUPS loads them).
// The cosine is also kept at 0x00264BD8. Each new row is (a_i0 * row0 + a_i1 * row1) + a_i2 * row2, with
//   a00 = s00 + cos   a01 = s01 + sz    a02 = s02 - sy
//   a10 = s10 - sz    a11 = s11 + cos   a12 = s12 + sx
//   a20 = s20 + sy    a21 = s21 - sx    a22 = s22 + cos
// (s_ij the scratch's outer product, sx, sy, sz its row 3), each a single rounded float operation.
void rotate_axis(const AxisAngle* axis) {
    // In the original's order: the angle, then the cosine is stored, then K, then v (0x001BAC78-0x001BACA3).
    const AngleEntry& e = angle_entry(axis->angle);
    global<float>(kRotationCos) = e.cos;
    const Float4 k = Float4::load(xmem::host<float>(global<xmem::GuestAddr>(kOneVectorPointer)));
    const Float4 v = Float4::load(&axis->x);
    const Float4 t = (k - Float4::splat(e.cos)) * v;

    Matrix& s = scratch_matrix();
    set_row(s, 3, Float4::splat(e.sin) * v);
    set_row(s, 0, Float4::splat(v.lane<0>()) * t);
    set_row(s, 1, Float4::splat(v.lane<1>()) * t);
    set_row(s, 2, Float4::splat(v.lane<2>()) * t);

    const float c = global<float>(kRotationCos);
    const float sx = s.m[3][0], sy = s.m[3][1], sz = s.m[3][2];
    const float a[3][3] = {{s.m[0][0] + c, s.m[0][1] + sz, s.m[0][2] - sy},
                           {s.m[1][0] - sz, s.m[1][1] + c, s.m[1][2] + sx},
                           {s.m[2][0] + sy, s.m[2][1] - sx, s.m[2][2] + c}};
    apply_3x3(current(), a);
}

// 0x001BB7C0 (fastcall, ECX): the rotation of the unit quaternion (w, x, y, z), applied to rows 0-2 of the current
// matrix. Its 3x3 part is written into the scratch matrix first, each value grouped as the original computes it
// (a doubled product is the product added to itself, ADDSS x,x):
//   s00 = (1 - 2y²) - 2z²   s01 = 2xy - 2zw   s02 = 2zx + 2yw
//   s10 = 2xy + 2zw         s11 = (1 - 2z²) - 2x²   s12 = 2yz - 2xw
//   s20 = 2zx - 2yw         s21 = 2yz + 2xw   s22 = (1 - 2x²) - 2y²
// and each new row is (s_i0 * row0 + s_i1 * row1) + s_i2 * row2.
void rotate_quaternion(const Quaternion* q) {
    // The original reads x, y and z for the diagonal (0x001BB7D9-0x001BB7E3), stores it, and only then reads w, x, y
    // and z again for the rest (0x001BB82E-0x001BB83C), which differs only when q lies in those scratch cells.
    const float xx = twice(q->x * q->x), yy = twice(q->y * q->y), zz = twice(q->z * q->z);
    Matrix& s = scratch_matrix();
    s.m[0][0] = (1.0f - yy) - zz;
    s.m[1][1] = (1.0f - zz) - xx;
    s.m[2][2] = (1.0f - xx) - yy;
    const float w = q->w, x = q->x, y = q->y, z = q->z;
    const float xy = twice(x * y), zw = twice(z * w);
    s.m[0][1] = xy - zw;
    s.m[1][0] = xy + zw;
    const float zx = twice(z * x), yw = twice(y * w);
    s.m[2][0] = zx - yw;
    s.m[0][2] = zx + yw;
    const float yz = twice(y * z), xw = twice(x * w);
    s.m[1][2] = yz - xw;
    s.m[2][1] = yz + xw;

    const float a[3][3] = {{s.m[0][0], s.m[0][1], s.m[0][2]},
                           {s.m[1][0], s.m[1][1], s.m[1][2]},
                           {s.m[2][0], s.m[2][1], s.m[2][2]}};
    apply_3x3(current(), a);
}

// 0x001BADB0 (fastcall, ECX): current = m * current, as an affine product: rows 0-2 of m combine the current rows
// 0-2, and row 3 combines all four:
//   row_i = (m_i0 * c0 + m_i1 * c1) + m_i2 * c2                 (i = 0, 1, 2)
//   row_3 = (m_30 * c0 + m_31 * c1) + (m_32 * c2 + m_33 * c3)
// The current rows c0-c3 are read first; m's row i is read just before row i is stored, as the original does, which
// matters only when m overlaps the current matrix at an offset (then a stored row can be read back as part of m).
void multiply_left(const Matrix* left) {
    Matrix& m = current();
    const Float4 c0 = row(m, 0), c1 = row(m, 1), c2 = row(m, 2), c3 = row(m, 3);
    for (int i = 0; i < 3; ++i) set_row(m, i, combine(left->m[i], c0, c1, c2));
    const float* a = left->m[3];
    const Float4 first = Float4::splat(a[0]) * c0 + Float4::splat(a[1]) * c1;
    const Float4 second = Float4::splat(a[2]) * c2 + Float4::splat(a[3]) * c3;
    set_row(m, 3, first + second);
}

// 0x001BAE90 (fastcall, ECX): current = current * m, the same affine product the other way round. All of m is read
// first (MOVUPS, any alignment); the current matrix's row i is read just before it is stored.
void multiply_right(const Matrix* right) {
    const Float4 m0 = row(*right, 0), m1 = row(*right, 1), m2 = row(*right, 2), m3 = row(*right, 3);
    Matrix& m = current();
    for (int i = 0; i < 3; ++i) set_row(m, i, combine(m.m[i], m0, m1, m2));
    const float* a = m.m[3];
    const Float4 first = Float4::splat(a[0]) * m0 + Float4::splat(a[1]) * m1;
    const Float4 second = Float4::splat(a[2]) * m2 + Float4::splat(a[3]) * m3;
    set_row(m, 3, first + second);
}

}  // namespace game::matrix
