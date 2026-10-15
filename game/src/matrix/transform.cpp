// MMATRIX's translations, scales and point transforms (spec M9 §4). The original multiplies whole rows with MULPS and
// adds them with ADDPS; every function keeps its grouping of the additions, so each lane rounds exactly as the
// original's does (spec M9-D5, D6). A scalar s broadcast to a row (MOVSS then SHUFPS 0) is Float4::splat.
#include <cstring>

#include "game/global.h"
#include "matrix/matrix.h"
#include "matrix/rows.h"

namespace game::matrix {
namespace {

// The point (x, y, z) through the current matrix's four rows, as the original groups it:
// (x * row0 + row3) + (y * row1 + z * row2).
Float4 transformed_point(const Matrix& m, float x, float y, float z) {
    return (Float4::splat(x) * row(m, 0) + row(m, 3)) + (Float4::splat(y) * row(m, 1) + Float4::splat(z) * row(m, 2));
}

void store3(float* out, const Float4& v) {
    out[0] = v.lane<0>();
    out[1] = v.lane<1>();
    out[2] = v.lane<2>();
}

}  // namespace

// 0x001BAA60 (cdecl, x, y and z on the stack) and 0x001BAAA0 (fastcall, the vector in ECX): row 3 becomes the
// translated origin, (x * row0 + row3) + (y * row1 + z * row2).
void translate(float x, float y, float z) {
    Matrix& m = current();
    set_row(m, 3, transformed_point(m, x, y, z));
}

void translate_by(const Vector3* v) {
    translate(v->x, v->y, v->z);
}

// 0x001BAAE0 (fastcall, ECX): the opposite translation, subtracted in the original's order:
// (row3 - x * row0) - (y * row1 + z * row2).
void translate_back_by(const Vector3* v) {
    Matrix& m = current();
    const Float4 first = row(m, 3) - Float4::splat(v->x) * row(m, 0);
    const Float4 rest = Float4::splat(v->y) * row(m, 1) + Float4::splat(v->z) * row(m, 2);
    set_row(m, 3, first - rest);
}

// 0x001BB630, 0x001BB650, 0x001BB670 (cdecl, one float): a translation along one axis, s * row_axis + row3.
void translate_x(float s) {
    Matrix& m = current();
    set_row(m, 3, Float4::splat(s) * row(m, 0) + row(m, 3));
}
void translate_y(float s) {
    Matrix& m = current();
    set_row(m, 3, Float4::splat(s) * row(m, 1) + row(m, 3));
}
void translate_z(float s) {
    Matrix& m = current();
    set_row(m, 3, Float4::splat(s) * row(m, 2) + row(m, 3));
}

// 0x001BB230 (cdecl, x, y and z) and 0x001BB270 (fastcall, the vector in ECX): rows 0, 1 and 2 scaled by x, y, z.
void scale(float x, float y, float z) {
    Matrix& m = current();
    set_row(m, 0, Float4::splat(x) * row(m, 0));
    set_row(m, 1, Float4::splat(y) * row(m, 1));
    set_row(m, 2, Float4::splat(z) * row(m, 2));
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
    Matrix& m = current();
    set_row(m, 0, Float4::splat(s) * row(m, 0));
}
void scale_y(float s) {
    Matrix& m = current();
    set_row(m, 1, Float4::splat(s) * row(m, 1));
}
void scale_z(float s) {
    Matrix& m = current();
    set_row(m, 2, Float4::splat(s) * row(m, 2));
}

// 0x001BAB20 (fastcall, `out` in ECX, `in` in EDX): the point `in` through the current matrix, or row 3's x, y and z
// (copied as bits) when `in` is null. All of `in` (or of row 3) is read before `out` is written, so they may overlap.
void transform_point(Vector3* out, const Vector3* in) {
    const Matrix& m = current();
    if (!in) {
        std::memmove(out, m.m[3], sizeof(Vector3));
        return;
    }
    store3(&out->x, transformed_point(m, in->x, in->y, in->z));
}

// 0x001BAC00 (fastcall, `out` in ECX, `in` in EDX): the direction `in` through rows 0 to 2 only, as the original
// groups it: (x * row0 + y * row1) + z * row2.
void transform_vector(Vector3* out, const Vector3* in) {
    const Matrix& m = current();
    const Float4 xy = Float4::splat(in->x) * row(m, 0) + Float4::splat(in->y) * row(m, 1);
    store3(&out->x, xy + Float4::splat(in->z) * row(m, 2));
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
        const Vector3& p = *xmem::host<Vector3>(in);
#if !defined(JSRF_FLOAT4_SSE) && !defined(JSRF_FLOAT4_NEON)
        // 0x001BABA0, M9-D6: each scalar operation rounds separately; no FMA or
        // reassociation. Read every input/row before writing an aliased output.
        const float x = p.x, y = p.y, z = p.z;
        float values[4];
        for (unsigned lane = 0; lane < 4; ++lane) {
            const float xr = x * m.m[0][lane];
            const float yr = y * m.m[1][lane];
            const float zr = z * m.m[2][lane];
            values[lane] = (xr + m.m[3][lane]) + (yr + zr);
        }
        uint32_t result_bits[4];
        std::memcpy(result_bits, values, sizeof values);
        bool has_nan = false;
        for (uint32_t bits : result_bits)
            has_nan |= (bits & 0x7FFFFFFFu) > 0x7F800000u;
        // M15-D13: NaNs cannot become finite through this add/multiply tree.
        // Repair all lanes with the unchanged strict helper before the store.
        // Integer classification adds no FP comparison/status side effects.
        if (has_nan)
            transformed_point(m, x, y, z).store(xmem::host<float>(out));
        else
            std::memcpy(xmem::host<float>(out), values, sizeof values);
#else
        transformed_point(m, p.x, p.y, p.z).store(xmem::host<float>(out));
#endif
        in += in_stride;
        out += out_stride;
    } while (--count != 0);
}

}  // namespace game::matrix
