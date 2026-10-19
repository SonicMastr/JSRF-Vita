#pragma once
// The matrix library's fast path (spec M18-D8; the argument is in game/float4.h, after Float4Unchecked). Each function
// below computes what it stores with the unchecked vector type U, tests the lanes it stores for NaN once, and only on
// a NaN computes the same expression again with Checked<U> (the type U::checked() returns: Float4 for
// Float4Unchecked), whose SSE NaN rule (M15-D13) after every operation then decides the NaN's bits. The second
// computation reads the same inputs as the first: nothing is stored in between. transform.cpp and rotate.cpp run them
// with U = Float4Unchecked.
//
// The functions, not only their expressions, are templates on U so that the tests can run them with a U whose NaN
// results are deliberately wrong (tests/game/test_matrix_fast_path.cpp, "Poisoned"). There a function that stored an
// unchecked NaN instead of computing it again stores a value the per-operation path never gives, on every target. With
// Float4Unchecked itself that shows only where the hardware's NaNs differ from SSE's: on ARM, and on the PC only when a
// compiler swaps a commutative operation's operands.
//
// Each expression is written once, as a template on the vector type V, so both paths group the arithmetic as the
// original does (spec M9-D5, D6): a lane rounds as the original's lane does.
#include <utility>

#include "matrix/matrix.h"
#include "matrix/rows.h"

namespace game::matrix::fast_path {
// Internal linkage, as these had while they lived in transform.cpp and rotate.cpp: GCC inlines a function local to its
// file that is called once (the Vita's code was measured so), but not a template instance it must share across files,
// which would cost the rotations and multiply_right a call each.
namespace {

// The type U's checked() returns: the same lanes as the per-operation vector type.
template <typename U>
using Checked = decltype(std::declval<const U&>().checked());

// --- The expressions, as the original groups them ---

// The point (x, y, z) through a matrix's four rows (0x001BAA60, 0x001BAB20, 0x001BABA0):
// (x * row0 + row3) + (y * row1 + z * row2).
template <typename V>
V transformed_point(const Matrix& m, float x, float y, float z) {
    return (V::splat(x) * row<V>(m, 0) + row<V>(m, 3)) + (V::splat(y) * row<V>(m, 1) + V::splat(z) * row<V>(m, 2));
}

// The opposite translation's row 3, subtracted in the original's order (0x001BAAE0):
// (row3 - x * row0) - (y * row1 + z * row2).
template <typename V>
V translated_back(const Matrix& m, float x, float y, float z) {
    const V first = row<V>(m, 3) - V::splat(x) * row<V>(m, 0);
    const V rest = V::splat(y) * row<V>(m, 1) + V::splat(z) * row<V>(m, 2);
    return first - rest;
}

// Row 3 moved s along row `axis` (0x001BB630, 0x001BB650, 0x001BB670): s * row_axis + row3.
template <typename V>
V translated_along(const Matrix& m, int axis, float s) {
    return V::splat(s) * row<V>(m, axis) + row<V>(m, 3);
}

// The direction (x, y, z) through rows 0 to 2 (0x001BAC00): (x * row0 + y * row1) + z * row2.
template <typename V>
V transformed_vector(const Matrix& m, float x, float y, float z) {
    const V xy = V::splat(x) * row<V>(m, 0) + V::splat(y) * row<V>(m, 1);
    return xy + V::splat(z) * row<V>(m, 2);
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

// Rows P and Q turned by the angle (cos, sin): row P becomes cos * row_P + sin * row_Q and row Q becomes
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

// Lanes 0-2 of v stored as x, y and z.
template <typename V>
void store3(float* out, const V& v) {
    out[0] = v.template lane<0>();
    out[1] = v.template lane<1>();
    out[2] = v.template lane<2>();
}

// --- The functions: compute, test, and compute again on a NaN ---

// Row 3 = transformed_point(m, x, y, z): 0x001BAA60's translation.
template <typename U>
void translate(Matrix& m, float x, float y, float z) {
    const U fast = transformed_point<U>(m, x, y, z);
    if (!fast.has_nan())
        set_row(m, 3, fast);
    else
        set_row(m, 3, transformed_point<Checked<U>>(m, x, y, z));
}

// Row 3 = translated_back(m, x, y, z): 0x001BAAE0.
template <typename U>
void translate_back(Matrix& m, float x, float y, float z) {
    const U fast = translated_back<U>(m, x, y, z);
    if (!fast.has_nan())
        set_row(m, 3, fast);
    else
        set_row(m, 3, translated_back<Checked<U>>(m, x, y, z));
}

// Row 3 moved s along row Axis (a template, so translate_x, _y and _z each compile to their own code).
template <typename U, int Axis>
void translate_along(Matrix& m, float s) {
    const U fast = translated_along<U>(m, Axis, s);
    if (!fast.has_nan())
        set_row(m, 3, fast);
    else
        set_row(m, 3, translated_along<Checked<U>>(m, Axis, s));
}

// out = x, y and z of transformed_point(m, x, y, z): 0x001BAB20. Only they are stored, so only they are tested (lane
// 3 is then dead on the scalar backend).
template <typename U>
void transform_point(const Matrix& m, float x, float y, float z, Vector3* out) {
    const U fast = transformed_point<U>(m, x, y, z);
    if (!fast.has_nan_xyz())
        store3(&out->x, fast);
    else
        store3(&out->x, transformed_point<Checked<U>>(m, x, y, z));
}

// The four lanes of transformed_point(m, x, y, z) stored at out: one point of 0x001BABA0's batch (MOVAPS, so `out` is
// 16-byte aligned).
template <typename U>
void transform_point4(const Matrix& m, float x, float y, float z, float* out) {
    const U fast = transformed_point<U>(m, x, y, z);
    if (!fast.has_nan())
        fast.store(out);
    else
        transformed_point<Checked<U>>(m, x, y, z).store(out);
}

// out = x, y and z of transformed_vector(m, x, y, z): 0x001BAC00.
template <typename U>
void transform_vector(const Matrix& m, float x, float y, float z, Vector3* out) {
    const U fast = transformed_vector<U>(m, x, y, z);
    if (!fast.has_nan_xyz())
        store3(&out->x, fast);
    else
        store3(&out->x, transformed_vector<Checked<U>>(m, x, y, z));
}

// Rows P and Q turned by (cos, sin): 0x001BB2E0, 0x001BB330 and 0x001BB380 after their table lookup. Both rows are
// computed from the old ones before either is stored.
template <typename U, int P, int Q>
void turn(Matrix& m, float cos, float sin) {
    const TurnedRows<U> fast = turned_rows<U, P, Q>(m, cos, sin);
    if (!fast.p.has_nan() && !fast.q.has_nan()) {
        set_row(m, P, fast.p);
        set_row(m, Q, fast.q);
        return;
    }
    const TurnedRows<Checked<U>> exact = turned_rows<Checked<U>, P, Q>(m, cos, sin);
    set_row(m, P, exact.p);
    set_row(m, Q, exact.q);
}

// Rows 0-2 of `m` replaced by combine(a[i], rows 0-2), all three computed from the old rows before any is stored: the
// last step of 0x001BAC70 and 0x001BB7C0.
template <typename U>
void apply_3x3(Matrix& m, const float a[3][3]) {
    const U r0 = row<U>(m, 0), r1 = row<U>(m, 1), r2 = row<U>(m, 2);
    const U n0 = combine(a[0], r0, r1, r2), n1 = combine(a[1], r0, r1, r2), n2 = combine(a[2], r0, r1, r2);
    if (!n0.has_nan() && !n1.has_nan() && !n2.has_nan()) {
        set_row(m, 0, n0);
        set_row(m, 1, n1);
        set_row(m, 2, n2);
        return;
    }
    using C = Checked<U>;
    const C e0 = row<C>(m, 0), e1 = row<C>(m, 1), e2 = row<C>(m, 2);   // not yet stored to
    const C exact0 = combine(a[0], e0, e1, e2), exact1 = combine(a[1], e0, e1, e2), exact2 = combine(a[2], e0, e1, e2);
    set_row(m, 0, exact0);
    set_row(m, 1, exact1);
    set_row(m, 2, exact2);
}

// Row r (0, 1 or 2) of a product: combine(a, r0, r1, r2) stored to row r of `m`. The coefficients `a` are read here,
// after the rows before r were stored and before row r is, which is the original's order; a NaN computes the row
// again from the same coefficients and rows.
template <typename U>
void store_product_row(Matrix& m, int r, const float* a, const U& r0, const U& r1, const U& r2) {
    const U fast = combine(a, r0, r1, r2);
    if (!fast.has_nan())
        set_row(m, r, fast);
    else
        set_row(m, r, combine(a, r0.checked(), r1.checked(), r2.checked()));
}

// Row 3 of a product: combine4(a, r0, r1, r2, r3) stored to row 3 of `m`, the same way.
template <typename U>
void store_product_row3(Matrix& m, const float* a, const U& r0, const U& r1, const U& r2, const U& r3) {
    const U fast = combine4(a, r0, r1, r2, r3);
    if (!fast.has_nan())
        set_row(m, 3, fast);
    else
        set_row(m, 3, combine4(a, r0.checked(), r1.checked(), r2.checked(), r3.checked()));
}

// m = left * m (0x001BADB0), as an affine product: rows 0-2 of `left` combine m's rows 0-2, and row 3 combines all
// four. m's rows are read first; left's row i is read just before row i is stored, as the original does, which matters
// only when `left` overlaps m at an offset (then a stored row can be read back as part of `left`).
template <typename U>
void multiply_left(Matrix& m, const Matrix* left) {
    const U c0 = row<U>(m, 0), c1 = row<U>(m, 1), c2 = row<U>(m, 2), c3 = row<U>(m, 3);
    for (int i = 0; i < 3; ++i) store_product_row(m, i, left->m[i], c0, c1, c2);
    store_product_row3(m, left->m[3], c0, c1, c2, c3);
}

// m = m * right (0x001BAE90), the same affine product the other way round. All of `right` is read first (MOVUPS, any
// alignment, hence row_any_alignment); m's row i is read just before it is stored.
template <typename U>
void multiply_right(Matrix& m, const Matrix* right) {
    const U r0 = row_any_alignment<U>(*right, 0), r1 = row_any_alignment<U>(*right, 1),
            r2 = row_any_alignment<U>(*right, 2), r3 = row_any_alignment<U>(*right, 3);
    for (int i = 0; i < 3; ++i) store_product_row(m, i, m.m[i], r0, r1, r2);
    store_product_row3(m, m.m[3], r0, r1, r2, r3);
}

}  // namespace
}  // namespace game::matrix::fast_path
