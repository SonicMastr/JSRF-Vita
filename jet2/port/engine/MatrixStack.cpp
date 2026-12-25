// MUSASHI/MatrixStack.asm (0x001BA8A0-0x001BB670) in C++: Smilebit's matrix stack. A matrix is sixteen floats,
// four rows of four (row 3 is the translation), and *g_lplpCurrentMatrix is the top of the stack. Each comment gives
// the assembly's order of operations where it matters; the C++ keeps it.
#include <cstddef>

#include "engine.h"
#include "matrix_ops.h"
#include "view_volume.h"
#if !defined(__i386__) && !defined(__x86_64__)
#include "view_volume_neon.h"
#endif

#include "MUSASHI/MMatrix.hpp"
#include "MUSASHI/MMath.hpp"

// MMatrix.cpp's globals that no header declares.
extern float * * g_lplpCurrentMatrix;
extern float * g_lpMatrixStackBase;
extern float g_MMatrixScratchVectors[2][4];
extern float const g_fThrees[];   // { 3.3333f, 0.3f }

// The view volume (MGameGL.cpp's globals), for the port's sphere tests below.
extern float g_someMin;
extern float g_someMax;
extern float g_viewVolume[4][2];

JET2_ENGINE_BEGIN

namespace {

using namespace engine::matrix;   // the rows, their sums and the explicit-matrix forms (matrix_ops.h)

inline float * current_matrix() { return *g_lplpCurrentMatrix; }

// FLD dword then FSTP dword: a copy, except that a signalling NaN comes out quiet.
inline float through_x87(float value) {
    uint32_t bits;
    memcpy(&bits, &value, 4);
    if ((bits & 0x7FFFFFFFu) > 0x7F800000u) bits |= 0x00400000u;
    memcpy(&value, &bits, 4);
    return value;
}

// The table entry of a 16-bit angle: the assembly's byte offset (angle >> 1) & 7FF8h, in 8-byte entries.
inline const MGLSINCOS & sin_cos(int angle) {
    return s_lpSinCosTable[(angle >> 4) & 0xFFF];
}

// Rows 0 to 2 of an identity matrix.
inline void write_identity_rows(float * m) {
    m[0] = 1.0f;  m[1] = 0.0f;  m[2] = 0.0f;   m[3] = 0.0f;
    m[4] = 0.0f;  m[5] = 1.0f;  m[6] = 0.0f;   m[7] = 0.0f;
    m[8] = 0.0f;  m[9] = 0.0f;  m[10] = 1.0f;  m[11] = 0.0f;
}

inline void write_identity(float * m) {
    write_identity_rows(m);
    m[12] = 0.0f;  m[13] = 0.0f;  m[14] = 0.0f;  m[15] = 1.0f;
}

// A turn by `entry`'s angle in the plane of two rows: a = cos * a + sin * b, b = cos * b - sin * a. RotateZ turns rows
// 0 and 1, RotateX rows 1 and 2, RotateY rows 2 and 0.
inline void turn(Row & a, Row & b, const MGLSINCOS & entry) {
    static_assert(offsetof(MGLSINCOS, sin) == 0 && offsetof(MGLSINCOS, cos) == 4, "a pair: the sine, then the cosine");
    const Row sine_cosine = load_pair(&entry.sin);
    const Row first = a;
    a = add(mul_lane<1>(sine_cosine, first), mul_lane<0>(sine_cosine, b));
    b = sub(mul_lane<1>(sine_cosine, b), mul_lane<0>(sine_cosine, first));
}

// Rows 0 to 2 times lanes 0 to 2 of `scale`.
inline void scale_rows(Row scale) {
    float * m = current_matrix();
    const Row row0 = mul_lane<0>(scale, load_row(m));
    const Row row1 = mul_lane<1>(scale, load_row(m + 4));
    const Row row2 = mul_lane<2>(scale, load_row(m + 8));
    store_row(m, row0);
    store_row(m + 4, row1);
    store_row(m + 8, row2);
}

// row3 = a * row[axis] + row3.
inline void translate_along(int axis, float a) {
    float * m = current_matrix();
    store_row(m + 12, add(mul(splat(a), load_row(m + 4 * axis)), load_row(m + 12)));
}

// One Gauss-Jordan step of InverseMatrix on column N, with row N as the pivot row. The lanes are swapped so that
// column N is in lane 0, where the scalar instructions (RCPSS, MOVSS) work.
template <int N> inline void eliminate_column(float * m) {
    Row pivot = swap_with_lane0<N>(load_row(m + 4 * N));
    const float inverse = engine::reciprocal_estimate(lane0(pivot));
    pivot = with_lane0(mul(pivot, splat(inverse)), inverse);
    for (int i = 0; i < 4; i++) {
        if (i == N) continue;
        const Row row = swap_with_lane0<N>(load_row(m + 4 * i));
        const Row reduced = sub(with_lane0(row, 0.0f), mul_lane<0>(row, pivot));
        store_row(m + 4 * i, swap_with_lane0<N>(reduced));
    }
    store_row(m + 4 * N, swap_with_lane0<N>(pivot));
}

// LookAt's turn about the y axis, written over the first three columns of rows 0 to 2 of the look-at matrix.
inline float * write_look_at_yaw(float cosine, float sine, float negated_sine) {
    float * m = g_lpMMatrixLookAt;
    m[0] = cosine;        m[1] = 0.0f;  m[2] = sine;
    m[4] = 0.0f;          m[5] = 1.0f;  m[6] = 0.0f;
    m[8] = negated_sine;  m[9] = 0.0f;  m[10] = cosine;
    return m;
}

// The same about the x axis.
inline float * write_look_at_pitch(float cosine, float sine, float negated_sine) {
    float * m = g_lpMMatrixLookAt;
    m[0] = 1.0f;  m[1] = 0.0f;          m[2] = 0.0f;
    m[4] = 0.0f;  m[5] = cosine;        m[6] = sine;
    m[8] = 0.0f;  m[9] = negated_sine;  m[10] = cosine;
    return m;
}

// rsqrt estimate of the squared length of LookAt's direction, from the squares it left in the scratch cells.
inline float inverse_look_length() {
    const float xx = g_MMatrixScratchVectors[1][3];
    const float yy = g_MMatrixScratchVectors[0][2];
    const float zz = g_MMatrixScratchVectors[1][1];
    return engine::reciprocal_sqrt_estimate(xx + yy + zz);
}

// RotateCoord's turns on rows held in registers: about z, then y, then x, all three angles read first.
inline void turn_coord(Row & row0, Row & row1, Row & row2, const int * angles) {
    const int x = angles[0];
    const int y = angles[1];
    const int z = angles[2];
    if (z != 0) turn(row0, row1, sin_cos(z));
    if (y != 0) turn(row2, row0, sin_cos(y));
    if (x != 0) turn(row1, row2, sin_cos(x));
}

// Rotate's three rows of factors, from axis[i] * ((1 - cos) * axis) in `rows` and s = sin * axis: they get
//      cos  s[2] -s[1]
//    -s[2]   cos  s[0]
//     s[1] -s[0]   cos
// added, a minus being a subtraction. Lane 3 is not used.
#if defined(__i386__) || defined(__x86_64__)
inline void add_sine_and_cosine(Row (&rows)[3], Row sine_axis, float cosine) {
    float s[4], r[3][4];
    store_row(s, sine_axis);
    for (int i = 0; i < 3; i++) store_row(r[i], rows[i]);
    rows[0] = xyz_row(r[0][0] + cosine, r[0][1] + s[2], r[0][2] - s[1]);
    rows[1] = xyz_row(r[1][0] - s[2], r[1][1] + cosine, r[1][2] + s[0]);
    rows[2] = xyz_row(r[2][0] + s[1], r[2][1] - s[0], r[2][2] + cosine);
}
#else
// In vector registers: read back as floats, the rows that NEON has just stored would stall the core. a + (-b) is a - b
// bit for bit.
inline void add_sine_and_cosine(Row (&rows)[3], Row sine_axis, float cosine) {
    const float32x2_t c = vdup_n_f32(cosine);
    const float32x2_t s01 = vget_low_f32(sine_axis);
    const float32x2_t s23 = vget_high_f32(sine_axis);
    const float32x2_t minus_s01 = vneg_f32(s01);
    const float32x2_t minus_s23 = vneg_f32(s23);
    rows[0] = add(rows[0], vcombine_f32(vzip_f32(c, s23).val[0], vrev64_f32(minus_s01)));
    rows[1] = add(rows[1], vcombine_f32(vzip_f32(minus_s23, c).val[0], s01));
    rows[2] = add(rows[2], vcombine_f32(vzip_f32(vrev64_f32(s01), minus_s01).val[0], c));
}
#endif

// engine::sphere_visibility for a sphere held in a register.
inline unsigned view_visibility(Row sphere) {
#if defined(__i386__) || defined(__x86_64__)
    struct {
        float x, y, z, w;
    } lanes;
    store_row(&lanes.x, sphere);
    return engine::sphere_visibility(lanes, g_viewVolume, g_someMin, g_someMax);
#else
    return engine::sphere_visibility_neon(sphere, g_viewVolume, &g_someMin, &g_someMax);
#endif
}

}  // namespace

// 0x001BA8A0. The top of the stack becomes the identity.
void IdentityMatrix() {
    write_identity(current_matrix());
}

// 0x001BA8F0. The top of the stack becomes m.
void __fastcall LoadMatrix(float * m) {
    copy_matrix(current_matrix(), m);
}

// 0x001BA950. out = the top of the stack.
void __fastcall StoreMatrix(float * out) {
    copy_matrix(out, current_matrix());
}

// 0x001BA9B0.
float * GetCurrentMatrixPointer() {
    return current_matrix();
}

// 0x001BA9C0. A copy of the top goes on top.
void __fastcall PushMatrix() {
    float * old_top = current_matrix();
    float * new_top = old_top + 16;
    *g_lplpCurrentMatrix = new_top;
    copy_matrix(new_top, old_top);
}

// 0x001BAA00. An identity matrix goes on top.
void PushIdentityMatrix() {
    float * new_top = current_matrix() + 16;
    *g_lplpCurrentMatrix = new_top;
    write_identity(new_top);
}

// 0x001BAA50.
void __fastcall PopMatrix() {
    *g_lplpCurrentMatrix -= 16;
}

// 0x001BAA60. row3 = (x * row0 + row3) + (y * row1 + z * row2), all four lanes.
void SetTranslateTransformed(float x, float y, float z) {
    float * m = current_matrix();
    store_row(m + 12, transform_point(m, xyz_row(x, y, z)));
}

// 0x001BAAA0. The same, from a vector.
void __fastcall SetTranslateTransformedCoord(float * v) {
    float * m = current_matrix();
    translate_transformed_row(m, m, v);
}

// 0x001BAAE0. row3 = (row3 - x * row0) - (y * row1 + z * row2).
void __fastcall TranslateTransformed(float * v) {
    float * m = current_matrix();
    const Row xyz = load_xyz(v);
    const Row xr = mul_lane<0>(xyz, load_row(m));
    const Row yr = mul_lane<1>(xyz, load_row(m + 4));
    const Row zr = mul_lane<2>(xyz, load_row(m + 8));
    store_row(m + 12, sub(sub(load_row(m + 12), xr), add(yr, zr)));
}

// 0x001BAB20. out = the point v through the current matrix, three floats; a null v is the zero vector.
void __fastcall TransformVertex(float * out, float * v) {
    const float * m = current_matrix();
    if (v == 0) {
        store_xyz(out, load_row(m + 12));
        return;
    }
    transform_vertex(out, m, v);
}

// 0x001BABA0. n points from src to dst, each pointer advancing by its stride in bytes. All four lanes are written
// (dst is 16-byte aligned for MOVAPS). The count is tested after the body: n = 0 runs 2^32 times, as the original.
void __fastcall TransformVertices(MGLTRANSFORMVERTICES * srcDst, DWORD n) {
    char * dst = (char *)srcDst->m_lpfDst;
    const char * src = (const char *)srcDst->m_lpfSrc;
    const uintptr_t dst_stride = (uintptr_t)srcDst->m_lpfDstStrideBytes;
    const uintptr_t src_stride = (uintptr_t)srcDst->m_lpfSrcStrideBytes;
    const float * m = current_matrix();
    do {
        __builtin_prefetch(src + 96);   // the source points come in order: three lines ahead
        store_row((float *)dst, transform_point(m, load_xyz((const float *)src)));
        src += src_stride;
        dst += dst_stride;
    } while (--n != 0);
}

// 0x001BAC00. out = v through the linear part only: (x * row0 + y * row1) + z * row2, three floats.
void __fastcall TransformNormal(float * out, float * v) {
    const float * m = current_matrix();
    transform_normal(out, m, v);
}

// 0x001BB2E0. Turns rows 1 and 2 (see turn). At angle 0 nothing is written.
void __fastcall RotateX(int angle) {
    if (angle == 0) return;
    float * m = current_matrix();
    Row row1 = load_row(m + 4);
    Row row2 = load_row(m + 8);
    turn(row1, row2, sin_cos(angle));
    store_row(m + 4, row1);
    store_row(m + 8, row2);
}

// 0x001BB330. Turns rows 2 and 0, in this order: the sine is subtracted in row 0.
void __fastcall RotateY(int angle) {
    if (angle == 0) return;
    float * m = current_matrix();
    Row row0 = load_row(m);
    Row row2 = load_row(m + 8);
    turn(row2, row0, sin_cos(angle));
    store_row(m, row0);
    store_row(m + 8, row2);
}

// 0x001BB380. Turns rows 0 and 1.
void __fastcall RotateZ(int angle) {
    if (angle == 0) return;
    float * m = current_matrix();
    Row row0 = load_row(m);
    Row row1 = load_row(m + 4);
    turn(row0, row1, sin_cos(angle));
    store_row(m, row0);
    store_row(m + 4, row1);
}

// 0x001BAC50. About z by angles[2], then y by angles[1], then x by angles[0]; all three are read first. The second
// argument (EDX) is not used.
void __fastcall RotateCoord(int * angles, int order_MAYBE) {
    (void)order_MAYBE;
    const int x = angles[0];
    const int y = angles[1];
    const int z = angles[2];
    RotateZ(z);
    RotateY(y);
    RotateX(x);
}

// 0x001BAC70. Rodrigues' formula about rotation->axis. The matrix at the bottom of the stack is scratch: its row 3
// takes sin * axis and rows 0 to 2 take axis[i] * ((1 - cos) * axis). All four lanes are computed, and the fourth
// lane of the axis is the integer angle read as a float.
void __fastcall Rotate(MGLROTATE * rotation) {
    const D3DVECTOR4 * one = g_lpMMatrix1Vector;
    const MGLSINCOS & entry = sin_cos(rotation->angle);
    const float c = entry.cos;
    const float s = entry.sin;
    float * base = g_lpMatrixStackBase;
    g_MMatrixScratchVectors[0][0] = c;

    const Row one_row = load_row(&one->x);
    const Row axis = load_row(rotation->axis);
    const Row sine_axis = mul(splat(s), axis);
    const Row versine_axis = mul(sub(one_row, splat(c)), axis);
    Row rows[3] = {mul_lane<0>(axis, versine_axis), mul_lane<1>(axis, versine_axis), mul_lane<2>(axis, versine_axis)};
    store_row(base + 12, sine_axis);
    store_row(base, rows[0]);
    store_row(base + 4, rows[1]);
    store_row(base + 8, rows[2]);
    add_sine_and_cosine(rows, sine_axis, c);

    float * m = current_matrix();
    const Row row0 = load_row(m);
    const Row row1 = load_row(m + 4);
    const Row row2 = load_row(m + 8);
    const Row out0 = combine3(rows[0], row0, row1, row2);
    const Row out1 = combine3(rows[1], row0, row1, row2);
    const Row out2 = combine3(rows[2], row0, row1, row2);
    store_row(m, out0);
    store_row(m + 4, out1);
    store_row(m + 8, out2);
}

// 0x001BADB0. current = m * current. Rows 0 to 2 of the result take the first three elements of m's row; row 3 takes
// all four, summed in pairs. Each row of m is read after the rows before it are written, which matters when m
// overlaps the current matrix.
void __fastcall MultiMatrix(float * m) {
    float * out = current_matrix();
    multiply(out, m, out);
}

// 0x001BAE90. current = current * m, the same sums with the roles swapped. All of m is read first; each row of the
// current matrix is read just before it is written.
void __fastcall MultiMatrixReverse(float * m) {
    float * out = current_matrix();
    const Row row0 = load_row(m);
    const Row row1 = load_row(m + 4);
    const Row row2 = load_row(m + 8);
    const Row row3 = load_row(m + 12);
    store_row(out, combine3(load_row(out), row0, row1, row2));
    store_row(out + 4, combine3(load_row(out + 4), row0, row1, row2));
    store_row(out + 8, combine3(load_row(out + 8), row0, row1, row2));
    store_row(out + 12, combine4(load_row(out + 12), row0, row1, row2, row3));
}

// 0x001BAF70. Takes "from" off the current translation, then turns the current matrix (on the right) toward "to"
// through the static look-at matrix: two turns, their order chosen by how short the horizontal distance is, and a
// roll when angle is not zero. The direction and its squares are kept in the scratch cells.
void __fastcall LookAt(float * from, float * to, int angle) {
    float * m = current_matrix();
    const float tx = m[12] - from[0];
    const float ty = m[13] - from[1];
    const float tz = m[14] - from[2];
    m[12] = tx;
    m[13] = ty;
    m[14] = tz;

    const float dx = to[0] - from[0];
    const float dy = to[1] - from[1];
    const float dz = to[2] - from[2];
    g_MMatrixScratchVectors[1][2] = dx;
    g_MMatrixScratchVectors[0][1] = dy;
    g_MMatrixScratchVectors[1][0] = dz;
    const float xx = dx * dx;
    const float yy = dy * dy;
    const float zz = dz * dz;
    g_MMatrixScratchVectors[1][3] = xx;
    g_MMatrixScratchVectors[0][2] = yy;
    g_MMatrixScratchVectors[1][1] = zz;

    const float inverse_horizontal = engine::reciprocal_sqrt_estimate(xx + zz);
    if (inverse_horizontal > g_fThrees[0]) {   // COMISS, JA: not taken when unordered
        const float inverse_yz = engine::reciprocal_sqrt_estimate(yy + zz);
        g_MMatrixScratchVectors[0][3] = engine::reciprocal_estimate(inverse_yz);
        const float pitch_sine = inverse_yz * g_MMatrixScratchVectors[0][1];
        const float pitch_cosine = inverse_yz * g_MMatrixScratchVectors[1][0];
        MultiMatrixReverse(write_look_at_pitch(pitch_cosine, pitch_sine, -pitch_sine));

        const float inverse = inverse_look_length();
        const float yaw_sine = inverse * g_MMatrixScratchVectors[1][2];
        const float yaw_cosine = inverse * g_MMatrixScratchVectors[0][3];
        MultiMatrixReverse(write_look_at_yaw(yaw_cosine, yaw_sine, -yaw_sine));
    } else {
        g_MMatrixScratchVectors[0][3] = engine::reciprocal_estimate(inverse_horizontal);
        const float yaw_sine = inverse_horizontal * g_MMatrixScratchVectors[1][2];
        const float yaw_cosine = inverse_horizontal * g_MMatrixScratchVectors[1][0];
        MultiMatrixReverse(write_look_at_yaw(yaw_cosine, yaw_sine, -yaw_sine));

        const float inverse = inverse_look_length();
        const float pitch_sine = inverse * g_MMatrixScratchVectors[0][1];
        const float pitch_cosine = inverse * g_MMatrixScratchVectors[0][3];
        MultiMatrixReverse(write_look_at_pitch(pitch_cosine, pitch_sine, -pitch_sine));
    }

    if (angle == 0) return;
    const float sine = sin_cos(angle).sin;
    const float cosine = sin_cos(angle).cos;
    float * roll = g_lpMMatrixLookAt;
    roll[2] = 0.0f;
    roll[6] = 0.0f;
    roll[8] = 0.0f;
    roll[9] = 0.0f;
    roll[10] = 1.0f;
    roll[0] = cosine;
    roll[5] = cosine;
    roll[4] = sine;
    roll[1] = -sine;
    MultiMatrixReverse(roll);
}

// 0x001BB230. Rows 0, 1 and 2 times x, y and z.
void Scale(float x, float y, float z) {
    scale_rows(xyz_row(x, y, z));
}

// 0x001BB270. The same, from a vector.
void __fastcall ScaleCoord(float * v) {
    scale_rows(load_xyz(v));
}

// 0x001BB2B0.
void ProportionalScale(float a) {
    scale_rows(splat(a));
}

// 0x001BB3D0. Rows 0 to 2 become the identity's; the translation stays.
void IdentityRotate() {
    write_identity_rows(current_matrix());
}

// 0x001BB410. out = the translation; x goes through the x87.
void __fastcall GetTranslate(float * out) {
    const float * m = current_matrix();
    const float x = through_x87(m[12]);
    const float y = m[13];
    const float z = m[14];
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

// 0x001BB430. The translation becomes v (zero for a null v); x goes through the x87.
void __fastcall SetTranslate(float * v) {
    float * m = current_matrix();
    if (v == 0) {
        m[12] = 0.0f;
        m[13] = 0.0f;
        m[14] = 0.0f;
        return;
    }
    const float x = through_x87(v[0]);
    const float y = v[1];
    const float z = v[2];
    m[12] = x;
    m[13] = y;
    m[14] = z;
}

// 0x001BB460. Gauss-Jordan in place over columns 0, 1 and 2 (the affine part), with RCPSS estimates of the pivots
// and no search for a better pivot. A zero pivot gives infinities and NaNs.
void InverseMatrix() {
    float * m = current_matrix();
    eliminate_column<0>(m);
    eliminate_column<1>(m);
    eliminate_column<2>(m);
}

// 0x001BB5E0.
void TransposeMatrix() {
    float * m = current_matrix();
    for (int row = 0; row < 3; row++) {
        for (int column = row + 1; column < 4; column++) {
            float upper, lower;
            memcpy(&upper, &m[row * 4 + column], 4);
            memcpy(&lower, &m[column * 4 + row], 4);
            memcpy(&m[column * 4 + row], &upper, 4);
            memcpy(&m[row * 4 + column], &lower, 4);
        }
    }
}

// 0x001BB630. row3 = a * row0 + row3.
void TranslateX(float a) {
    translate_along(0, a);
}

// 0x001BB650. row3 = a * row1 + row3.
void TranslateY(float a) {
    translate_along(1, a);
}

// 0x001BB670. row3 = a * row2 + row3.
void TranslateZ(float a) {
    translate_along(2, a);
}

// The port's own (jet2/port/game/place_walks.h): an object placed over the matrix on top of the stack, as the walks over
// stage objects and pickups do it. The same rows by the same operations in the same order as PushMatrix(),
// SetTranslateTransformedCoord(translation), TranslateY(*lift), RotateCoord(first, 0), RotateCoord(second, 0),
// RotateCoord(third, 0), ScaleCoord(scale) and StoreMatrix(store), leaving out the steps whose argument is null. The rows
// stay in registers from the parent's matrix to the stores (see jet2_push_bone). The new matrix is left on top.
void jet2_push_placed(const float * translation, const float * lift, const int * first, const int * second,
                      const int * third, const float * scale, float * store) {
    // the table is 32 KB: the lines of the turns to come are asked for before the matrix is read
    if (first) __builtin_prefetch(&sin_cos(first[1]));
    if (second) __builtin_prefetch(&sin_cos(second[1]));
    float * top = current_matrix();
    Row row0 = load_row(top);
    Row row1 = load_row(top + 4);
    Row row2 = load_row(top + 8);
    Row row3 = load_row(top + 12);
    top += 16;
    *g_lplpCurrentMatrix = top;

    row3 = point_through(load_xyz(translation), row0, row1, row2, row3);
    if (lift) row3 = add(mul(splat(*lift), row1), row3);
    if (first) turn_coord(row0, row1, row2, first);
    if (second) turn_coord(row0, row1, row2, second);
    if (third) turn_coord(row0, row1, row2, third);
    if (scale) {
        const Row factors = load_xyz(scale);
        row0 = mul_lane<0>(factors, row0);
        row1 = mul_lane<1>(factors, row1);
        row2 = mul_lane<2>(factors, row2);
    }
    store_row(top, row0);
    store_row(top + 4, row1);
    store_row(top + 8, row2);
    store_row(top + 12, row3);
    if (store) {
        store_row(store, row0);
        store_row(store + 4, row1);
        store_row(store + 8, row2);
        store_row(store + 12, row3);
    }
}

// What PushMatrix(), SetTranslateTransformedCoord(v), IdentityRotate(), TranslateTransformed(v), StoreMatrix(out) and
// PopMatrix() write to out. The stack is left as it was (above the top it keeps what was there, which no one reads).
void jet2_billboard_bone(float * out, const float * v) {
    const float * top = current_matrix();
    const Row xyz = load_xyz(v);
    Row row3 = transform_point(top, xyz);
    static const float kIdentity[12] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f};
    const Row row0 = load_row(kIdentity);
    const Row row1 = load_row(kIdentity + 4);
    const Row row2 = load_row(kIdentity + 8);
    row3 = sub(sub(row3, mul_lane<0>(xyz, row0)), add(mul_lane<1>(xyz, row1), mul_lane<2>(xyz, row2)));
    store_row(out, row0);
    store_row(out + 4, row1);
    store_row(out + 8, row2);
    store_row(out + 12, row3);
}

// IsMeshVisible's test (JSRF/Mission/ProgressMeshDraw.cpp) without the matrix stack's round trip: what
// PushMatrix(), SetTranslateTransformedCoord(translation), TransformVertex(&sphere, centre), with `scaled` the radius
// TransformNormal and vNorm make of (0, 0, radius), PopMatrix() and SphereVisibility(&sphere) answer. Nothing but
// vNorm's cell is written.
unsigned jet2_node_visible(const float * translation, const float * centre, float radius, int scaled) {
    const float * top = current_matrix();
    const Row row0 = load_row(top);
    const Row row1 = load_row(top + 4);
    const Row row2 = load_row(top + 8);
    const Row row3 = point_through(load_xyz(translation), row0, row1, row2, load_row(top + 12));
    const Row point = point_through(load_xyz(centre), row0, row1, row2, row3);
    if (scaled) {
        D3DVECTOR normal;
        store_xyz(&normal.x, combine3(xyz_row(0.0f, 0.0f, radius), row0, row1, row2));
        radius = vNorm(&normal);
    }
    return view_visibility(with_lane3(point, radius));
}

// TestModelVisible's first lines (JSRF/Stage/StageObjectHelpers.cpp) on the sphere (x, y, z, radius) at `sphere`: what
// TransformVertex(&sphere, &sphere), *z = sphere.z and SphereVisibility(&sphere) do, except that the transformed
// centre is not written back (TestModelVisible reads nothing of it but *z).
unsigned jet2_transformed_visible(const float * sphere, float * z) {
    const Row point = transform_point(current_matrix(), load_xyz(sphere));
    const float radius = sphere[3];
    store_lane2(z, point);
    return view_visibility(with_lane3(point, radius));
}

// The test that GetFadeInView would make behind SetTranslateTransformedCoord(translation), with its radius: the point
// is the translation's row, so a caller can ask before it places anything. *z is that row's z.
unsigned jet2_translated_visible(const float * translation, float radius, float * z) {
    const Row point = transform_point(current_matrix(), load_xyz(translation));
    store_lane2(z, point);
    return view_visibility(with_lane3(point, radius));
}

// The port's own (jet2/port/game/bone_walk.h): one bone of a skeleton, from the matrix on top of the stack, its
// parent's. The same rows, by the same operations in the same order, as PushMatrix(),
// SetTranslateTransformedCoord(offset), then each of SetTranslateTransformedCoord(translation), RotateCoord(angles, 0)
// and ScaleCoord(scale) whose argument is not null, TranslateTransformed(offset) and StoreMatrix(out). The rows stay in
// registers from the parent's matrix to the two stores: between the separate calls each step stores what the next one
// loads back, and a Cortex-A9 waits for that (the m31g crowd capture). The new matrix is left on top of the stack for
// the bone's children, and the caller's PopMatrix() removes it.
void jet2_push_bone(float * out, const float * offset, const float * translation, const int * angles,
                    const float * scale) {
    if (angles) {   // the table is 32 KB: its three lines are asked for before the translations
        for (int i = 0; i < 3; i++) __builtin_prefetch(&sin_cos(angles[i]));
    }
    float * top = current_matrix();
    Row row0 = load_row(top);
    Row row1 = load_row(top + 4);
    Row row2 = load_row(top + 8);
    Row row3 = load_row(top + 12);
    top += 16;
    *g_lplpCurrentMatrix = top;

    const Row xyz = load_xyz(offset);
    row3 = point_through(xyz, row0, row1, row2, row3);
    if (translation) row3 = point_through(load_xyz(translation), row0, row1, row2, row3);
    if (angles) {
        if (angles[2] != 0) turn(row0, row1, sin_cos(angles[2]));
        if (angles[1] != 0) turn(row2, row0, sin_cos(angles[1]));
        if (angles[0] != 0) turn(row1, row2, sin_cos(angles[0]));
    }
    if (scale) {
        const Row factors = load_xyz(scale);
        row0 = mul_lane<0>(factors, row0);
        row1 = mul_lane<1>(factors, row1);
        row2 = mul_lane<2>(factors, row2);
    }
    row3 = sub(sub(row3, mul_lane<0>(xyz, row0)), add(mul_lane<1>(xyz, row1), mul_lane<2>(xyz, row2)));

    store_row(top, row0);
    store_row(top + 4, row1);
    store_row(top + 8, row2);
    store_row(top + 12, row3);
    store_row(out, row0);
    store_row(out + 4, row1);
    store_row(out + 8, row2);
    store_row(out + 12, row3);
}

JET2_ENGINE_END
