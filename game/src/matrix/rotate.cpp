// MMATRIX's rotations and matrix products (spec M9 §4). Angles are 16-bit binary angles (65,536 to a turn) looked up
// in the game's table of 4,096 (sin, cos) pairs; the rotations multiply and add whole rows (MULPS, ADDPS, SUBPS) in
// the original's order, so each lane rounds as the original's does (spec M9-D5, D6).
//
// The rotations about X, Y and Z, the 3x3 products and the matrix products take the fast path of spec M18-D8
// (float4.h): rows are computed with Float4Unchecked and tested for NaN once before they are stored, and only a NaN
// computes them again with Float4, whose SSE NaN rule then decides the NaN's bits. The expressions are templates on
// the vector type, so both paths group the arithmetic the same way.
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
template <typename V>
V combine(const float* a, const V& r0, const V& r1, const V& r2) {
    return (V::splat(a[0]) * r0 + V::splat(a[1]) * r1) + V::splat(a[2]) * r2;
}

// (a[0] * r0 + a[1] * r1) + (a[2] * r2 + a[3] * r3): the products' row 3, which combines all four rows.
template <typename V>
V combine4(const float* a, const V& r0, const V& r1, const V& r2, const V& r3) {
    return (V::splat(a[0]) * r0 + V::splat(a[1]) * r1) + (V::splat(a[2]) * r2 + V::splat(a[3]) * r3);
}

// Rows 0-2 of `m` replaced by combine(a[i], rows 0-2), all three computed from the old rows before any is stored.
void apply_3x3(Matrix& m, const float a[3][3]) {
    const Float4Unchecked r0 = row<Float4Unchecked>(m, 0), r1 = row<Float4Unchecked>(m, 1),
                          r2 = row<Float4Unchecked>(m, 2);
    const Float4Unchecked n0 = combine(a[0], r0, r1, r2), n1 = combine(a[1], r0, r1, r2),
                          n2 = combine(a[2], r0, r1, r2);
    if (!n0.has_nan() && !n1.has_nan() && !n2.has_nan()) {
        set_row(m, 0, n0);
        set_row(m, 1, n1);
        set_row(m, 2, n2);
        return;
    }
    const Float4 e0 = row(m, 0), e1 = row(m, 1), e2 = row(m, 2);   // not yet stored to
    const Float4 exact0 = combine(a[0], e0, e1, e2), exact1 = combine(a[1], e0, e1, e2), exact2 = combine(a[2], e0, e1, e2);
    set_row(m, 0, exact0);
    set_row(m, 1, exact1);
    set_row(m, 2, exact2);
}

// Rows P and Q of `m` turned by the angle (cos, sin): row P becomes cos * row_P + sin * row_Q and row Q becomes
// cos * row_Q - sin * row_P, both from the old rows (MULPS by the cosine first, then ADDPS or SUBPS of the sine's).
template <typename V>
struct TurnedRows {
    V p, q;
};

template <typename V, int P, int Q>
TurnedRows<V> turned_rows(const Matrix& m, float cos, float sin) {
    const V c = V::splat(cos), s = V::splat(sin);
    return {c * row<V>(m, P) + s * row<V>(m, Q), c * row<V>(m, Q) - s * row<V>(m, P)};
}

// The rotation by a binary angle in the plane of rows P and Q. An angle of 0 returns at once (TEST ECX,ECX; JE).
template <int P, int Q>
void turn(int32_t angle) {
    if (angle == 0) return;
    const AngleEntry& e = angle_entry(angle);
    Matrix& m = current();
    const TurnedRows<Float4Unchecked> fast = turned_rows<Float4Unchecked, P, Q>(m, e.cos, e.sin);
    if (!fast.p.has_nan() && !fast.q.has_nan()) {
        set_row(m, P, fast.p);
        set_row(m, Q, fast.q);
        return;
    }
    const TurnedRows<Float4> exact = turned_rows<Float4, P, Q>(m, e.cos, e.sin);
    set_row(m, P, exact.p);
    set_row(m, Q, exact.q);
}

// Row r (0, 1 or 2) of a product: combine(a, r0, r1, r2) stored to row r of `m`. The coefficients `a` are read here,
// after the rows before r were stored and before row r is, which is the original's order; a NaN computes the row
// again from the same coefficients and rows.
void store_product_row(Matrix& m, int r, const float* a, const Float4Unchecked& r0, const Float4Unchecked& r1,
                       const Float4Unchecked& r2) {
    const Float4Unchecked fast = combine(a, r0, r1, r2);
    if (!fast.has_nan())
        set_row(m, r, fast);
    else
        set_row(m, r, combine(a, r0.checked(), r1.checked(), r2.checked()));
}

// Row 3 of a product: combine4(a, r0, r1, r2, r3) stored to row 3 of `m`, the same way.
void store_product_row3(Matrix& m, const float* a, const Float4Unchecked& r0, const Float4Unchecked& r1,
                        const Float4Unchecked& r2, const Float4Unchecked& r3) {
    const Float4Unchecked fast = combine4(a, r0, r1, r2, r3);
    if (!fast.has_nan())
        set_row(m, 3, fast);
    else
        set_row(m, 3, combine4(a, r0.checked(), r1.checked(), r2.checked(), r3.checked()));
}

Matrix& scratch_matrix() {
    return *xmem::host<Matrix>(global<xmem::GuestAddr>(kScratchMatrix));
}

}  // namespace

// 0x001BB2E0, 0x001BB330, 0x001BB380 (fastcall, the angle in ECX): rotations about X, Y and Z. Both new rows are
// computed from the old ones before either is stored.
//   X: row1 = c * row1 + s * row2,  row2 = c * row2 - s * row1
//   Y: row2 = c * row2 + s * row0,  row0 = c * row0 - s * row2
//   Z: row0 = c * row0 + s * row1,  row1 = c * row1 - s * row0
void rotate_x(int32_t angle) {
    turn<1, 2>(angle);
}

void rotate_y(int32_t angle) {
    turn<2, 0>(angle);
}

void rotate_z(int32_t angle) {
    turn<0, 1>(angle);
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
    const Float4Unchecked c0 = row<Float4Unchecked>(m, 0), c1 = row<Float4Unchecked>(m, 1),
                          c2 = row<Float4Unchecked>(m, 2), c3 = row<Float4Unchecked>(m, 3);
    for (int i = 0; i < 3; ++i) store_product_row(m, i, left->m[i], c0, c1, c2);
    store_product_row3(m, left->m[3], c0, c1, c2, c3);
}

// 0x001BAE90 (fastcall, ECX): current = current * m, the same affine product the other way round. All of m is read
// first (MOVUPS, any alignment, hence row_any_alignment); the current matrix's row i is read just before it is stored.
void multiply_right(const Matrix* right) {
    const Float4Unchecked m0 = row_any_alignment<Float4Unchecked>(*right, 0),
                          m1 = row_any_alignment<Float4Unchecked>(*right, 1),
                          m2 = row_any_alignment<Float4Unchecked>(*right, 2),
                          m3 = row_any_alignment<Float4Unchecked>(*right, 3);
    Matrix& m = current();
    for (int i = 0; i < 3; ++i) store_product_row(m, i, m.m[i], m0, m1, m2);
    store_product_row3(m, m.m[3], m0, m1, m2, m3);
}

}  // namespace game::matrix
