// MMATRIX's translations, scales and point transforms (spec M9 §4). The original multiplies whole rows with MULPS and
// adds them with ADDPS; every function keeps its grouping of the additions, so each lane rounds exactly as the
// original's does (spec M9-D5, D6). A scalar s broadcast to a row (MOVSS then SHUFPS 0) is Float4::splat.
//
// The translations and the point and vector transforms take the fast path of spec M18-D8 (matrix/fast_path.h, run
// here with Float4Unchecked): what they store is computed without SSE's NaN rule (M15-D13) after every operation and
// tested for NaN once, and only a NaN computes it again with Float4. The scales stay on Float4.
#include <cstring>

#include "game/global.h"
#include "matrix/fast_path.h"
#include "matrix/matrix.h"
#include "matrix/rows.h"
#include "split/split.h"

namespace game::matrix {
namespace {

// Row r of m multiplied by s. One MULPS a lane, so the scales stay on Float4: the fast path would trade each lane's one
// NaN test for one test of the row and save nothing, and the PC timed it slower on both backends (SSE 2.74 -> 3.37 ns
// a call, scalar 7.58 -> 8.57 ns), with no ARM timing to say otherwise (spec M18-D8's amendment).
void scale_row(Matrix& m, int r, float s) {
    set_row(m, r, Float4::splat(s) * row(m, r));
}

}  // namespace

// 0x001BAA60 (cdecl, x, y and z on the stack) and 0x001BAAA0 (fastcall, the vector in ECX): row 3 becomes the
// translated origin, (x * row0 + row3) + (y * row1 + z * row2).
void translate(float x, float y, float z) {
    fast_path::translate<Float4Unchecked>(current(), x, y, z);
}

void translate_by(const Vector3* v) {
    translate(v->x, v->y, v->z);
}

// 0x001BAAE0 (fastcall, ECX): the opposite translation, (row3 - x * row0) - (y * row1 + z * row2).
void translate_back_by(const Vector3* v) {
    fast_path::translate_back<Float4Unchecked>(current(), v->x, v->y, v->z);
}

// 0x001BB630, 0x001BB650, 0x001BB670 (cdecl, one float): a translation along one axis, s * row_axis + row3.
void translate_x(float s) {
    fast_path::translate_along<Float4Unchecked, 0>(current(), s);
}
void translate_y(float s) {
    fast_path::translate_along<Float4Unchecked, 1>(current(), s);
}
void translate_z(float s) {
    fast_path::translate_along<Float4Unchecked, 2>(current(), s);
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
void transform_point(Vector3* out, const Vector3* in) {
    const Matrix& m = current();
    if (!in) {
        std::memmove(out, m.m[3], sizeof(Vector3));
        return;
    }
    fast_path::transform_point<Float4Unchecked>(m, in->x, in->y, in->z, out);
}

// 0x001BAC00 (fastcall, `out` in ECX, `in` in EDX): the direction `in` through rows 0 to 2 only, as the original
// groups it: (x * row0 + y * row1) + z * row2.
void transform_vector(Vector3* out, const Vector3* in) {
    fast_path::transform_vector<Float4Unchecked>(current(), in->x, in->y, in->z, out);
}

// 0x001BABA0 (fastcall, the batch in ECX, the count in EDX): `count` points through the current matrix, each output a
// whole Float4 (w included, stored with MOVAPS) at batch->out, then out + out_stride, ...; the inputs are read at
// batch->in, in + in_stride, .... The original's loop tests the count after the first point (DEC EDX; JNE), so a count
// of 0 would run 2^32 times and fault; this loop does the same. Its one caller (0x000163D0) passes the count its object
// holds at +0x5C without checking it.
constexpr xmem::GuestAddr kTransformScratchBegin = 0x00231D40, kTransformScratchEnd = 0x002322E0;
void transform_points(const PointBatch* batch, uint32_t count) {
    // All four fields are read once, before the loop, as the original loads them into registers (0x001BABA3-0x001BABAB),
    // so outputs that overlap the batch do not change it mid-loop.
    xmem::GuestAddr out = batch->out;
    xmem::GuestAddr in = batch->in;
    const uint32_t out_stride = batch->out_stride, in_stride = batch->in_stride;
    // The shared transform scratch 0x00231D40-0x002322E0 (17 functions write it and read it back, spec M19's list) is
    // the game thread's: the split worker may not fill it (spec M25-D1).
    if (split::on_worker() && out >= kTransformScratchBegin && out < kTransformScratchEnd)
        split::unsupported("matrix::transform_points into the transform scratch 0x00231D40");
    const Matrix& m = current();
    do {
        // Each point reads its input and the matrix after the previous point's store, as the original does: an output
        // may overwrite a later input or a row of the matrix (tests/game/test_matrix_batch.cpp).
        const Vector3& p = *xmem::host<Vector3>(in);
        fast_path::transform_point4<Float4Unchecked>(m, p.x, p.y, p.z, xmem::host<float>(out));
        in += in_stride;
        out += out_stride;
    } while (--count != 0);
}

}  // namespace game::matrix
