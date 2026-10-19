// MMATRIX's translations, scales and point transforms (spec M9 §4). The original multiplies whole rows with MULPS and
// adds them with ADDPS; every function keeps its grouping of the additions, so each lane rounds exactly as the
// original's does (spec M9-D5, D6). A scalar s broadcast to a row (MOVSS then SHUFPS 0) is Float4::splat.
//
// The fast path (spec M18-D8, float4.h): each function computes what it stores with Float4Unchecked, which skips
// SSE's NaN rule (M15-D13) after every operation, and tests the stored lanes for NaN once. Only a NaN sends it back to
// the same expression in Float4, read from the same inputs, which nothing has written yet. Each expression is a
// template on the vector type, so both paths are the one grouping written once.
#include <cstring>

#include "game/global.h"
#include "matrix/matrix.h"
#include "matrix/rows.h"

namespace game::matrix {
namespace {

// The point (x, y, z) through the current matrix's four rows, as the original groups it:
// (x * row0 + row3) + (y * row1 + z * row2).
template <typename V>
V transformed_point(const Matrix& m, float x, float y, float z) {
    return (V::splat(x) * row<V>(m, 0) + row<V>(m, 3)) + (V::splat(y) * row<V>(m, 1) + V::splat(z) * row<V>(m, 2));
}

// The opposite translation's row 3, subtracted in the original's order: (row3 - x * row0) - (y * row1 + z * row2).
template <typename V>
V translated_back(const Matrix& m, float x, float y, float z) {
    const V first = row<V>(m, 3) - V::splat(x) * row<V>(m, 0);
    const V rest = V::splat(y) * row<V>(m, 1) + V::splat(z) * row<V>(m, 2);
    return first - rest;
}

// Row 3 moved s along row `axis`: s * row_axis + row3.
template <typename V>
V translated_along(const Matrix& m, int axis, float s) {
    return V::splat(s) * row<V>(m, axis) + row<V>(m, 3);
}

// The direction (x, y, z) through rows 0 to 2, as the original groups it: (x * row0 + y * row1) + z * row2.
template <typename V>
V transformed_vector(const Matrix& m, float x, float y, float z) {
    const V xy = V::splat(x) * row<V>(m, 0) + V::splat(y) * row<V>(m, 1);
    return xy + V::splat(z) * row<V>(m, 2);
}

template <typename V>
void store3(float* out, const V& v) {
    out[0] = v.template lane<0>();
    out[1] = v.template lane<1>();
    out[2] = v.template lane<2>();
}

// Row r of m multiplied by s. One MULPS a lane, so the scales stay on Float4: the fast path would trade each lane's one
// NaN test for one test of the row and save nothing, and the PC timed it slower on both backends (SSE 2.74 -> 3.37 ns
// a call, scalar 7.58 -> 8.57 ns), with no ARM timing to say otherwise (spec M18-D8's amendment).
void scale_row(Matrix& m, int r, float s) {
    set_row(m, r, Float4::splat(s) * row(m, r));
}

// Row 3 moved s along row Axis (a template, so translate_x, _y and _z each compile to their own code).
template <int Axis>
void translate_along(float s) {
    Matrix& m = current();
    const Float4Unchecked fast = translated_along<Float4Unchecked>(m, Axis, s);
    if (!fast.has_nan())
        set_row(m, 3, fast);
    else
        set_row(m, 3, translated_along<Float4>(m, Axis, s));
}

}  // namespace

// 0x001BAA60 (cdecl, x, y and z on the stack) and 0x001BAAA0 (fastcall, the vector in ECX): row 3 becomes the
// translated origin, (x * row0 + row3) + (y * row1 + z * row2).
void translate(float x, float y, float z) {
    Matrix& m = current();
    const Float4Unchecked fast = transformed_point<Float4Unchecked>(m, x, y, z);
    if (!fast.has_nan())
        set_row(m, 3, fast);
    else
        set_row(m, 3, transformed_point<Float4>(m, x, y, z));
}

void translate_by(const Vector3* v) {
    translate(v->x, v->y, v->z);
}

// 0x001BAAE0 (fastcall, ECX): the opposite translation, (row3 - x * row0) - (y * row1 + z * row2).
void translate_back_by(const Vector3* v) {
    Matrix& m = current();
    const Float4Unchecked fast = translated_back<Float4Unchecked>(m, v->x, v->y, v->z);
    if (!fast.has_nan())
        set_row(m, 3, fast);
    else
        set_row(m, 3, translated_back<Float4>(m, v->x, v->y, v->z));
}

// 0x001BB630, 0x001BB650, 0x001BB670 (cdecl, one float): a translation along one axis, s * row_axis + row3.
void translate_x(float s) {
    translate_along<0>(s);
}
void translate_y(float s) {
    translate_along<1>(s);
}
void translate_z(float s) {
    translate_along<2>(s);
}

// 0x001BB230 (cdecl, x, y and z) and 0x001BB270 (fastcall, the vector in ECX): rows 0, 1 and 2 scaled by x, y, z.
void scale(float x, float y, float z) {
    Matrix& m = current();
    scale_row(m, 0, x);
    scale_row(m, 1, y);
    scale_row(m, 2, z);
}

void scale_by(const Vector3* v) {
    scale(v->x, v->y, v->z);
}

// 0x001BB2B0 (cdecl, one float): rows 0, 1 and 2 scaled by s.
void scale_uniform(float s) {
    scale(s, s, s);
}

// 0x001BB960, 0x001BB980, 0x001BB9A0 (cdecl, one float): one row scaled by s.
void scale_x(float s) {
    scale_row(current(), 0, s);
}
void scale_y(float s) {
    scale_row(current(), 1, s);
}
void scale_z(float s) {
    scale_row(current(), 2, s);
}

// 0x001BAB20 (fastcall, `out` in ECX, `in` in EDX): the point `in` through the current matrix, or row 3's x, y and z
// (copied as bits) when `in` is null. All of `in` (or of row 3) is read before `out` is written, so they may overlap.
// Only x, y and z are stored, so only they are tested (lane 3 is then dead on the scalar backend).
void transform_point(Vector3* out, const Vector3* in) {
    const Matrix& m = current();
    if (!in) {
        std::memmove(out, m.m[3], sizeof(Vector3));
        return;
    }
    const Float4Unchecked fast = transformed_point<Float4Unchecked>(m, in->x, in->y, in->z);
    if (!fast.has_nan_xyz())
        store3(&out->x, fast);
    else
        store3(&out->x, transformed_point<Float4>(m, in->x, in->y, in->z));
}

// 0x001BAC00 (fastcall, `out` in ECX, `in` in EDX): the direction `in` through rows 0 to 2 only, as the original
// groups it: (x * row0 + y * row1) + z * row2.
void transform_vector(Vector3* out, const Vector3* in) {
    const Matrix& m = current();
    const Float4Unchecked fast = transformed_vector<Float4Unchecked>(m, in->x, in->y, in->z);
    if (!fast.has_nan_xyz())
        store3(&out->x, fast);
    else
        store3(&out->x, transformed_vector<Float4>(m, in->x, in->y, in->z));
}

// 0x001BABA0 (fastcall, the batch in ECX, the count in EDX): `count` points through the current matrix, each output a
// whole Float4 (w included, stored with MOVAPS) at batch->out, then out + out_stride, ...; the inputs are read at
// batch->in, in + in_stride, .... The original's loop tests the count after the first point (DEC EDX; JNE), so a count
// of 0 would run 2^32 times and fault; this loop does the same. Its one caller (0x000163D0) passes the count its object
// holds at +0x5C without checking it.
void transform_points(const PointBatch* batch, uint32_t count) {
    // All four fields are read once, before the loop, as the original loads them into registers (0x001BABA3-0x001BABAB),
    // so outputs that overlap the batch do not change it mid-loop.
    xmem::GuestAddr out = batch->out;
    xmem::GuestAddr in = batch->in;
    const uint32_t out_stride = batch->out_stride, in_stride = batch->in_stride;
    const Matrix& m = current();
    do {
        // Each point reads its input and the matrix after the previous point's store, as the original does: an output
        // may overwrite a later input or a row of the matrix (tests/game/test_matrix_batch.cpp).
        const Vector3& p = *xmem::host<Vector3>(in);
        const Float4Unchecked fast = transformed_point<Float4Unchecked>(m, p.x, p.y, p.z);
        if (!fast.has_nan())
            fast.store(xmem::host<float>(out));
        else
            transformed_point<Float4>(m, p.x, p.y, p.z).store(xmem::host<float>(out));
        in += in_stride;
        out += out_stride;
    } while (--count != 0);
}

}  // namespace game::matrix
