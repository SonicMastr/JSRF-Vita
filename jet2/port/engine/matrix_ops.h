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
// Lane N of `numbers` times every lane of row.
template <int N> inline Row mul_lane(Row numbers, Row row) {
    return _mm_mul_ps(_mm_shuffle_ps(numbers, numbers, _MM_SHUFFLE(N, N, N, N)), row);
}
inline Row xyz_row(float x, float y, float z) { return _mm_setr_ps(x, y, z, 0.0f); }
inline Row load_xyz(const float * v) { return xyz_row(v[0], v[1], v[2]); }
inline Row load_pair(const float * p) { return _mm_setr_ps(p[0], p[1], 0.0f, 0.0f); }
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
// Lane N of `numbers` times every lane of row: VMUL by a lane. The numbers go from memory to the product in vector
// registers. A splat of a float in memory is an LDR and a VDUP from the integer side, and that LDR waits when NEON has
// just written the float, as it has a matrix's.
template <int N> inline Row mul_lane(Row numbers, Row row) {
    return vmulq_lane_f32(row, N < 2 ? vget_low_f32(numbers) : vget_high_f32(numbers), N & 1);
}
// Three numbers in lanes 0 to 2; lane 3 is not used.
inline Row xyz_row(float x, float y, float z) {
    return vsetq_lane_f32(x, vsetq_lane_f32(y, vdupq_n_f32(z), 1), 0);
}
// The same from memory, by two reads of two floats, (x, y) and (y, z): nothing past z is read.
inline Row load_xyz(const float * v) { return vcombine_f32(vld1_f32(v), vrev64_f32(vld1_f32(v + 1))); }
// Two floats in lanes 0 and 1; lanes 2 and 3 are not used.
inline Row load_pair(const float * p) {
    const float32x2_t pair = vld1_f32(p);
    return vcombine_f32(pair, pair);
}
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

// x * row0 + y * row1 + z * row2, summed left to right: the linear part of a matrix applied to v = (x, y, z), which is
// in lanes 0 to 2.
inline Row combine3(Row v, Row row0, Row row1, Row row2) {
    return add(add(mul_lane<0>(v, row0), mul_lane<1>(v, row1)), mul_lane<2>(v, row2));
}

// (x * row0 + row3) + (y * row1 + z * row2): the point v = (x, y, z) through a matrix, as the assembly pairs the sums.
inline Row point_through(Row v, Row row0, Row row1, Row row2, Row row3) {
    return add(add(mul_lane<0>(v, row0), row3), add(mul_lane<1>(v, row1), mul_lane<2>(v, row2)));
}

// (x * row0 + y * row1) + (z * row2 + w * row3): MultiMatrix's row 3.
inline Row combine4(Row v, Row row0, Row row1, Row row2, Row row3) {
    return add(add(mul_lane<0>(v, row0), mul_lane<1>(v, row1)), add(mul_lane<2>(v, row2), mul_lane<3>(v, row3)));
}

inline Row transform_point(const float * matrix, Row v) {
    return point_through(v, load_row(matrix), load_row(matrix + 4), load_row(matrix + 8), load_row(matrix + 12));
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
    store_row(out, combine3(load_row(m), row0, row1, row2));
    store_row(out + 4, combine3(load_row(m + 4), row0, row1, row2));
    store_row(out + 8, combine3(load_row(m + 8), row0, row1, row2));
    store_row(out + 12, combine4(load_row(m + 12), row0, row1, row2, row3));
}

// SetTranslateTransformedCoord (0x001BAAA0): the row 3 that matrix's translation becomes, written to out's.
inline void translate_transformed_row(float * out, const float * matrix, const float * v) {
    store_row(out + 12, transform_point(matrix, load_xyz(v)));
}

// TransformVertex (0x001BAB20) with a vector: out = the point v through matrix, three floats.
inline void transform_vertex(float * out, const float * matrix, const float * v) {
    store_xyz(out, transform_point(matrix, load_xyz(v)));
}

// TransformNormal (0x001BAC00): out = v through the linear part only, three floats.
inline void transform_normal(float * out, const float * matrix, const float * v) {
    store_xyz(out, combine3(load_xyz(v), load_row(matrix), load_row(matrix + 4), load_row(matrix + 8)));
}

}  // namespace engine::matrix
