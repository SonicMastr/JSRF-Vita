// The sums of the matrix stack (MatrixStack.cpp) on matrices that are named: a matrix is sixteen floats, four rows of
// four (row 3 is the translation). The stack's functions are these on the top of the stack, and the stage's list job
// (game/stage_list.h) runs the same functions on matrices of its own, on another thread, so its results are the
// stack's bit for bit. Every operation is lane by lane, one rounded float operation per lane (MULPS, ADDPS, SUBPS;
// VMUL, VADD, VSUB). NEON's VMLA and VFMA are never used.
#pragma once

#include "engine.h"

namespace engine::matrix {

#if defined(__i386__) || defined(__x86_64__)
typedef __m128 Row;
inline Row load_row(const float * p) { return _mm_loadu_ps(p); }
inline void store_row(float * p, Row row) { _mm_storeu_ps(p, row); }
inline Row splat(float value) { return _mm_set1_ps(value); }
inline Row mul(Row a, Row b) { return _mm_mul_ps(a, b); }
inline Row add(Row a, Row b) { return _mm_add_ps(a, b); }
inline Row sub(Row a, Row b) { return _mm_sub_ps(a, b); }
inline float lane0(Row row) { return _mm_cvtss_f32(row); }
inline Row with_lane0(Row row, float value) { return _mm_move_ss(row, _mm_set_ss(value)); }
inline Row with_lane3(Row row, float value) {
    float lanes[4];
    _mm_storeu_ps(lanes, row);
    lanes[3] = value;
    return _mm_loadu_ps(lanes);
}
inline void store_lane2(float * out, Row row) { _mm_store_ss(out, _mm_shuffle_ps(row, row, _MM_SHUFFLE(2, 2, 2, 2))); }
// SHUFPS 0E4h, 0E1h or 0C6h: lanes 0 and N change places.
template <int N> inline Row swap_with_lane0(Row row) {
    return _mm_shuffle_ps(row, row, _MM_SHUFFLE(3, N == 2 ? 0 : 2, N == 1 ? 0 : 1, N));
}
#else
typedef float32x4_t Row;
inline Row load_row(const float * p) { return vld1q_f32(p); }
inline void store_row(float * p, Row row) { vst1q_f32(p, row); }
inline Row splat(float value) { return vdupq_n_f32(value); }
inline Row mul(Row a, Row b) { return vmulq_f32(a, b); }
inline Row add(Row a, Row b) { return vaddq_f32(a, b); }
inline Row sub(Row a, Row b) { return vsubq_f32(a, b); }
inline float lane0(Row row) { return vgetq_lane_f32(row, 0); }
inline Row with_lane0(Row row, float value) { return vsetq_lane_f32(value, row, 0); }
inline Row with_lane3(Row row, float value) { return vsetq_lane_f32(value, row, 3); }
inline void store_lane2(float * out, Row row) { vst1q_lane_f32(out, row, 2); }
template <int N> inline Row swap_with_lane0(Row row) {
    const float first = vgetq_lane_f32(row, 0);
    const float other = vgetq_lane_f32(row, N);
    return vsetq_lane_f32(first, vsetq_lane_f32(other, row, 0), N);
}
#endif

// x * row0 + y * row1 + z * row2, summed left to right: the linear part of a matrix applied to (x, y, z).
inline Row combine3(float x, Row row0, float y, Row row1, float z, Row row2) {
    return add(add(mul(splat(x), row0), mul(splat(y), row1)), mul(splat(z), row2));
}

// (x * row0 + row3) + (y * row1 + z * row2): a point through a matrix, as the assembly pairs the sums. x, y and z are
// each in all four lanes.
inline Row point_through(Row x, Row y, Row z, Row row0, Row row1, Row row2, Row row3) {
    return add(add(mul(x, row0), row3), add(mul(y, row1), mul(z, row2)));
}

inline Row transform_point(const float * matrix, float x, float y, float z) {
    return point_through(splat(x), splat(y), splat(z), load_row(matrix), load_row(matrix + 4), load_row(matrix + 8),
                         load_row(matrix + 12));
}

// The MOVSS stores of a row's first three lanes. On ARM they go from the vector register to memory: through a stack
// copy, a Cortex-A9 stalls when the integer side reads what NEON has just written (TransformVertex runs thousands of
// times a frame).
inline void store_xyz(float * out, Row row) {
#if defined(__i386__) || defined(__x86_64__)
    float lanes[4];
    store_row(lanes, row);
    out[0] = lanes[0];
    out[1] = lanes[1];
    out[2] = lanes[2];
#else
    vst1_f32(out, vget_low_f32(row));
    vst1q_lane_f32(out + 2, row, 2);
#endif
}

// All four rows are read before the first is written, so the two may overlap.
inline void copy_matrix(float * out, const float * m) {
    const Row row0 = load_row(m);
    const Row row1 = load_row(m + 4);
    const Row row2 = load_row(m + 8);
    const Row row3 = load_row(m + 12);
    store_row(out, row0);
    store_row(out + 4, row1);
    store_row(out + 8, row2);
    store_row(out + 12, row3);
}

// MultiMatrix (0x001BADB0): out = m * top. Rows 0 to 2 of the result take the first three elements of m's row; row 3
// takes all four, summed in pairs. top is read first, so out may be top; each row of m is read after the rows before
// it are written, which matters when m overlaps out.
inline void multiply(float * out, const float * m, const float * top) {
    const Row row0 = load_row(top);
    const Row row1 = load_row(top + 4);
    const Row row2 = load_row(top + 8);
    const Row row3 = load_row(top + 12);
    store_row(out, combine3(m[0], row0, m[1], row1, m[2], row2));
    store_row(out + 4, combine3(m[4], row0, m[5], row1, m[6], row2));
    store_row(out + 8, combine3(m[8], row0, m[9], row1, m[10], row2));
    const Row first = add(mul(splat(m[12]), row0), mul(splat(m[13]), row1));
    const Row second = add(mul(splat(m[14]), row2), mul(splat(m[15]), row3));
    store_row(out + 12, add(first, second));
}

// SetTranslateTransformedCoord (0x001BAAA0): the row 3 that matrix's translation becomes, written to out's.
inline void translate_transformed_row(float * out, const float * matrix, const float * v) {
    store_row(out + 12, transform_point(matrix, v[0], v[1], v[2]));
}

// TransformVertex (0x001BAB20) with a vector: out = the point v through matrix, three floats.
inline void transform_vertex(float * out, const float * matrix, const float * v) {
    store_xyz(out, transform_point(matrix, v[0], v[1], v[2]));
}

// TransformNormal (0x001BAC00): out = v through the linear part only, three floats.
inline void transform_normal(float * out, const float * matrix, const float * v) {
    store_xyz(out, combine3(v[0], load_row(matrix), v[1], load_row(matrix + 4), v[2], load_row(matrix + 8)));
}

}  // namespace engine::matrix
